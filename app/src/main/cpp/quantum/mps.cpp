#include "engine_compute.h"
#include "mps.h"
#include "gate_decomposition.h"

#include "mps_svd.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace qubitica {
namespace {

using mps_detail::Matrix;
using mps_detail::decompose;

constexpr std::size_t maxGateWidth = 4;

struct RoutedGate {
    GateOperation local;
    std::vector<Qubit> wires;
};

RoutedGate routeGate(const GateOperation& gate, std::size_t qubits) {
    auto wires = gate.targets;
    wires.insert(wires.end(), gate.controls.begin(), gate.controls.end());
    const bool fourier = gate.gate == Gate::QFT || gate.gate == Gate::InverseQFT;
    const bool decomposable = fourier || gate.gate == Gate::LogicalCnot;
    if (wires.empty() || (!decomposable && wires.size() > maxGateWidth)) {
        throw std::invalid_argument("MPS direct gates require one to four wires");
    }
    std::sort(wires.begin(), wires.end());
    if (wires.back() >= qubits) {
        throw std::out_of_range("MPS gate wire is outside the register");
    }
    if (std::adjacent_find(wires.begin(), wires.end()) != wires.end()) {
        throw std::invalid_argument("MPS gate wires must be distinct");
    }

    auto local = gate;
    for (auto* group : {&local.targets, &local.controls}) {
        for (auto& wire : *group) {
            wire = static_cast<Qubit>(std::lower_bound(wires.begin(), wires.end(), wire) - wires.begin());
        }
    }
    if (fourier && wires.size() > maxGateWidth) {
        // Validate the operands beyond the full-state qubit limit using the one-wire form.
        auto signature = local;
        signature.targets = {0};
        validateStateVectorGate(signature, 1);
    } else {
        validateStateVectorGate(local, wires.size());
    }
    return {std::move(local), std::move(wires)};
}

void validateDraw(Qubit qubit, std::size_t qubits, double draw) {
    if (qubit >= qubits) {
        throw std::out_of_range("MPS measurement wire is outside the register");
    }
    if (!(draw >= 0 && draw < 1)) {
        throw std::invalid_argument("MPS sample draw must be in [0, 1)");
    }
}

} // namespace

MpsState::MpsState(std::size_t qubits, const MpsOptions& options) : options_(options) {
    if (qubits == 0 || qubits > maxQubits || options.maxBondDimension == 0 ||
        options.maxBondDimension > maxBondDimension ||
        !(options.truncationThreshold >= 0 && options.truncationThreshold < 1)) {
        throw std::invalid_argument("Invalid MPS qubit count, bond cap, or truncation threshold");
    }
    sites_.resize(qubits);
}

MpsState::Amplitude& MpsState::Tensor::at(std::size_t l, std::size_t bit, std::size_t r) {
    return entries[(l * 2 + bit) * right + r];
}

const MpsState::Amplitude& MpsState::Tensor::at(std::size_t l, std::size_t bit, std::size_t r) const {
    return entries[(l * 2 + bit) * right + r];
}

void MpsState::clear() {
    for (auto& site : sites_) {
        site.left = site.right = 1;
        site.entries.resize(2);
        site.entries[0] = 1;
        site.entries[1] = 0;
    }
    center_ = 0;
    statistics_ = {};
}

std::size_t MpsState::storageBytes() const noexcept {
    auto bytes = sites_.size() * sizeof(Tensor);
    for (const auto& site : sites_) {
        bytes += site.entries.size() * sizeof(Amplitude);
    }
    return bytes;
}

void validateMpsGate(const GateOperation& gate, std::size_t qubits) {
    if (qubits == 0 || qubits > MpsState::maxQubits) {
        throw std::invalid_argument("MPS qubit count is outside the supported range");
    }
    routeGate(gate, qubits);
}

std::vector<MpsState::Amplitude> MpsState::localMatrix(const GateOperation& gate,
                                                       std::size_t width) {
    StateVector local(width);
    const auto dimension = local.amplitudes_.size();
    std::vector<Amplitude> matrix(dimension * dimension);
    for (std::size_t col = 0; col < dimension; ++col) {
        std::fill(local.amplitudes_.begin(), local.amplitudes_.end(), Amplitude{});
        local.amplitudes_[col] = 1;
        local.apply(gate);
        for (std::size_t row = 0; row < dimension; ++row) {
            matrix[row * dimension + col] = local.amplitudes_[row];
        }
    }
    return matrix;
}

void MpsState::apply(const GateOperation& gate, EngineCompute* compute) {
    const auto [local, wires] = routeGate(gate, sites_.size());
    if (gate.gate == Gate::I) {
        return;
    }
    if (gate.gate == Gate::LogicalCnot) {
        for (std::size_t index = 0; index < 3; ++index) {
            apply({Gate::CX, {gate.targets[index + 3]}, {gate.targets[index]}}, compute);
        }
        return;
    }
    if (wires.size() > maxGateWidth) {
        detail::applyFourier(gate, [this, compute](const GateOperation& localGate) { apply(localGate, compute); });
        return;
    }
    const auto unitary = localMatrix(local, wires.size());
    if (wires.size() == 1) {
        applyLocal(wires.front(), unitary, compute);
        return;
    }

    static const std::vector<Amplitude> swap{
        1,0,0,0, 0,0,1,0, 0,1,0,0, 0,0,0,1
    };
    const auto first = wires.front();
    std::vector<Qubit> routing;
    for (std::size_t wire = 1; wire < wires.size(); ++wire) {
        for (auto at = wires[wire]; at > first + wire; --at) {
            routing.push_back(at - 1);
        }
    }
    for (const auto at : routing) {
        applyBlock(at, 2, swap, compute);
    }
    applyBlock(first, wires.size(), unitary, compute);
    for (auto at = routing.rbegin(); at != routing.rend(); ++at) {
        applyBlock(*at, 2, swap, compute);
    }
}

void MpsState::applyLocal(Qubit qubit, const std::vector<Amplitude>& unitary, EngineCompute* compute) {
    auto& site = sites_[qubit];
    if (compute && compute->transformTensor(site.entries, unitary, 2, site.right)) return;
    for (std::size_t l = 0; l < site.left; ++l) {
        for (std::size_t r = 0; r < site.right; ++r) {
            const auto zero = site.at(l, 0, r);
            const auto one = site.at(l, 1, r);
            site.at(l, 0, r) = unitary[0] * zero + unitary[1] * one;
            site.at(l, 1, r) = unitary[2] * zero + unitary[3] * one;
        }
    }
}

void MpsState::moveCenter(Qubit qubit) {
    while (center_ < qubit) {
        const auto& center = sites_[center_];
        const auto& next = sites_[center_ + 1];
        Matrix matrix(2 * center.left, center.right);
        matrix.entries = center.entries;
        auto factor = decompose(std::move(matrix));
        const auto rank = factor.singular.size();
        Tensor right(rank, next.right);
        for (std::size_t l = 0; l < rank; ++l) {
            for (std::size_t prior = 0; prior < next.left; ++prior) {
                const auto coefficient = factor.singular[l] * factor.right(l, prior);
                for (std::size_t bit = 0; bit < 2; ++bit) {
                    for (std::size_t r = 0; r < next.right; ++r) {
                        right.at(l, bit, r) += coefficient * next.at(prior, bit, r);
                    }
                }
            }
        }
        auto& left = sites_[center_];
        left.right = rank;
        left.entries = std::move(factor.left.entries);
        sites_[++center_] = std::move(right);
    }
    while (center_ > qubit) {
        const auto& center = sites_[center_];
        const auto& previous = sites_[center_ - 1];
        Matrix matrix(center.left, 2 * center.right);
        matrix.entries = center.entries;
        auto factor = decompose(std::move(matrix));
        const auto rank = factor.singular.size();
        Tensor left(previous.left, rank);
        for (std::size_t l = 0; l < previous.left; ++l) {
            for (std::size_t bit = 0; bit < 2; ++bit) {
                for (std::size_t prior = 0; prior < previous.right; ++prior) {
                    for (std::size_t r = 0; r < rank; ++r) {
                        left.at(l, bit, r) += previous.at(l, bit, prior) *
                                             factor.left(prior, r) * factor.singular[r];
                    }
                }
            }
        }
        auto& right = sites_[center_];
        right.left = rank;
        right.entries = std::move(factor.right.entries);
        sites_[--center_] = std::move(left);
    }
}

void MpsState::applyBlock(Qubit first, std::size_t width, const std::vector<Amplitude>& unitary, EngineCompute* compute) {
    moveCenter(first);
    auto left = sites_[first].left;
    auto right = sites_[first].right;
    auto dimension = std::size_t{2};
    auto block = sites_[first].entries;
    for (std::size_t site = 1; site < width; ++site) {
        const auto& next = sites_[first + site];
        std::vector<Amplitude> merged(left * 2 * dimension * next.right);
        for (std::size_t row = 0; row < left * dimension; ++row) {
            const auto l = row / dimension;
            const auto basis = row % dimension;
            for (std::size_t b = 0; b < 2; ++b) {
                const auto out = (l * 2 * dimension + basis + b * dimension) * next.right;
                for (std::size_t bond = 0; bond < right; ++bond) {
                    const auto coefficient = block[row * right + bond];
                    for (std::size_t r = 0; r < next.right; ++r) {
                        merged[out + r] += coefficient * next.at(bond, b, r);
                    }
                }
            }
        }
        block = std::move(merged);
        dimension *= 2;
        right = next.right;
    }

    std::vector<Amplitude> transformed;
    if (compute && compute->transformTensor(block, unitary, dimension, right)) {
        transformed = std::move(block);
    } else {
        transformed.resize(block.size());
        for (std::size_t l = 0; l < left; ++l) {
            for (std::size_t out = 0; out < dimension; ++out) {
                for (std::size_t in = 0; in < dimension; ++in) {
                    const auto coefficient = unitary[out * dimension + in];
                    for (std::size_t r = 0; r < right; ++r) {
                        transformed[(l * dimension + out) * right + r] +=
                            coefficient * block[(l * dimension + in) * right + r];
                    }
                }
            }
        }
    }

    std::vector<Tensor> updated;
    for (std::size_t site = 0; site + 1 < width; ++site) {
        const auto columns = (dimension / 2) * right;
        Matrix matrix(2 * left, columns);
        for (std::size_t l = 0; l < left; ++l) {
            for (std::size_t b = 0; b < 2; ++b) {
                for (std::size_t col = 0; col < columns; ++col) {
                    matrix(2 * l + b, col) = transformed[l * dimension * right + b * right +
                                                          (col / right) * 2 * right + col % right];
                }
            }
        }
        const auto factor = decompose(std::move(matrix));
        double weight = 0;
        for (const auto value : factor.singular) {
            weight += value * value;
        }
        auto rank = factor.singular.size();
        double discarded = 0;
        while (rank > 1) {
            const auto singular = factor.singular[rank - 1];
            const auto tail = discarded + singular * singular;
            if (rank <= options_.maxBondDimension && tail > options_.truncationThreshold * weight) {
                break;
            }
            discarded = tail;
            --rank;
        }
        double kept = 0;
        for (std::size_t index = 0; index < rank; ++index) {
            kept += factor.singular[index] * factor.singular[index];
        }
        const auto scale = std::sqrt(weight / kept);
        statistics_.discardedWeight += discarded / weight;
        statistics_.peakBondDimension = std::max(statistics_.peakBondDimension, rank);
        Tensor tensor(left, rank);
        for (std::size_t row = 0; row < factor.left.rows; ++row) {
            for (std::size_t col = 0; col < rank; ++col) {
                tensor.entries[row * rank + col] = factor.left(row, col);
            }
        }
        updated.push_back(std::move(tensor));
        transformed.resize(rank * columns);
        for (std::size_t row = 0; row < rank; ++row) {
            for (std::size_t col = 0; col < columns; ++col) {
                transformed[row * columns + col] = scale * factor.singular[row] * factor.right(row, col);
            }
        }
        left = rank;
        dimension /= 2;
    }
    Tensor last(left, right);
    last.entries = std::move(transformed);
    updated.push_back(std::move(last));
    for (std::size_t site = 0; site < width; ++site) {
        sites_[first + site] = std::move(updated[site]);
    }
    center_ = first + width - 1;
}

std::pair<double, double> MpsState::localWeights(Qubit qubit) const {
    const auto& site = sites_[qubit];
    double zero = 0;
    double one = 0;
    for (std::size_t l = 0; l < site.left; ++l) {
        for (std::size_t r = 0; r < site.right; ++r) {
            zero += std::norm(site.at(l, 0, r));
            one += std::norm(site.at(l, 1, r));
        }
    }
    return {zero, one};
}

bool MpsState::measure(Qubit qubit, double draw) {
    validateDraw(qubit, sites_.size(), draw);
    moveCenter(qubit);
    const auto [zero, one] = localWeights(qubit);
    const bool outcome = zero == 0 || (one > 0 && draw * (zero + one) >= zero);
    const auto scale = 1 / std::sqrt(outcome ? one : zero);
    applyLocal(qubit, outcome ? std::vector<Amplitude>{0, 0, 0, scale}
                              : std::vector<Amplitude>{scale, 0, 0, 0});
    return outcome;
}

void MpsState::damp(Qubit qubit, Damping channel, double probability, double draw) {
    validateDraw(qubit, sites_.size(), draw);
    if (!(probability >= 0 && probability <= 1) ||
        (channel != Damping::Amplitude && channel != Damping::Phase)) {
        throw std::invalid_argument("Invalid MPS damping channel or probability");
    }
    if (probability == 0) {
        return;
    }
    moveCenter(qubit);
    const auto [zero, one] = localWeights(qubit);
    const auto jump = probability * one;
    const auto stay = zero + (1 - probability) * one;
    if (stay == 0 || (jump > 0 && draw * (stay + jump) < jump)) {
        const auto scale = 1 / std::sqrt(one);
        applyLocal(qubit, channel == Damping::Amplitude ? std::vector<Amplitude>{0, scale, 0, 0}
                                                        : std::vector<Amplitude>{0, 0, 0, scale});
    } else {
        const auto scale = 1 / std::sqrt(stay);
        applyLocal(qubit, {scale, 0, 0, scale * std::sqrt(1 - probability)});
    }
}

MpsState::Amplitude MpsState::amplitude(std::string_view basis) const {
    if (basis.size() != sites_.size()) {
        throw std::invalid_argument("MPS basis label length differs from the qubit count");
    }
    std::vector<Amplitude> boundary{1};
    for (Qubit qubit = 0; qubit < sites_.size(); ++qubit) {
        const auto value = basis[basis.size() - 1 - qubit];
        if (value != '0' && value != '1') {
            throw std::invalid_argument("MPS basis labels must contain only zero and one");
        }
        const auto& tensor = sites_[qubit];
        std::vector<Amplitude> next(tensor.right);
        for (std::size_t l = 0; l < tensor.left; ++l) {
            for (std::size_t r = 0; r < tensor.right; ++r) {
                next[r] += boundary[l] * tensor.at(l, value == '1', r);
            }
        }
        boundary = std::move(next);
    }
    return boundary.front();
}

} // namespace qubitica
