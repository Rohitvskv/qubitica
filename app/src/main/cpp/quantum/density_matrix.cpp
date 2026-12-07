#include "engine_compute.h"
#include "density_matrix.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace qubitica {
namespace {

std::size_t matrixDimension(std::size_t qubits) {
    if (qubits > DensityMatrix::maxQubits) {
        throw std::invalid_argument("Density-matrix qubit count is outside the supported range");
    }
    return std::size_t{1} << qubits;
}

} // namespace

DensityMatrix::DensityMatrix(std::size_t qubits)
    : qubits_(qubits), dimension_(matrixDimension(qubits)), matrix_(dimension_ * dimension_) {
    matrix_.front() = 1;
}

DensityMatrix DensityMatrix::fromPureState(const StateVector& state) {
    DensityMatrix density(state.qubits());
    for (std::size_t row = 0; row < density.dimension_; ++row) {
        for (std::size_t col = 0; col < density.dimension_; ++col) {
            density.matrix_[row * density.dimension_ + col] =
                state.amplitudes()[row] * std::conj(state.amplitudes()[col]);
        }
    }
    return density;
}

void DensityMatrix::clear() noexcept {
    std::fill(matrix_.begin(), matrix_.end(), Element{});
    matrix_.front() = 1;
}

DensityMatrix::Element DensityMatrix::element(std::size_t row, std::size_t column) const {
    if (row >= dimension_ || column >= dimension_) {
        throw std::out_of_range("Density-matrix element is outside the register");
    }
    return matrix_[row * dimension_ + column];
}

double DensityMatrix::probability(std::size_t basis) const {
    // Ignore small negative values caused by floating-point cancellation.
    return std::max(0.0, element(basis, basis).real());
}

void DensityMatrix::apply(const GateOperation& operation, const NoiseModel& noise, EngineCompute* compute) {
    noise.validate();
    const auto prepared = StateVector::prepare(operation, qubits_);
    if (operation.gate != Gate::I && !(compute && applyAccelerated(prepared, *compute))) {
        StateVector work(qubits_);
        // Apply U to each column, then apply U to conjugated rows to obtain U rho U†.
        for (std::size_t col = 0; col < dimension_; ++col) {
            for (std::size_t row = 0; row < dimension_; ++row) {
                work.amplitudes_[row] = matrix_[row * dimension_ + col];
            }
            work.applyPrepared(prepared);
            for (std::size_t row = 0; row < dimension_; ++row) {
                matrix_[row * dimension_ + col] = work.amplitudes_[row];
            }
        }
        for (std::size_t row = 0; row < dimension_; ++row) {
            const auto start = row * dimension_;
            for (std::size_t col = 0; col < dimension_; ++col) {
                work.amplitudes_[col] = std::conj(matrix_[start + col]);
            }
            work.applyPrepared(prepared);
            for (std::size_t col = 0; col < dimension_; ++col) {
                matrix_[start + col] = std::conj(work.amplitudes_[col]);
            }
        }
    }
    if (noise.hasGateNoise()) {
        for (const auto qubit : operation.targets) {
            applyChannels(qubit, noise);
        }
        for (const auto qubit : operation.controls) {
            applyChannels(qubit, noise);
        }
    }
}

bool DensityMatrix::applyAccelerated(const StateVector::PreparedGate& prepared, EngineCompute& compute) {
    using Kernel = StateVector::PreparedGate::Kernel;
    if (!compute.enabled() || prepared.kernel == Kernel::Complex || qubits_ > 10) return false;
    return applyPreparedBatch(&prepared, 1, compute);
}

std::size_t DensityMatrix::applyUnitaryBatch(const Circuit& circuit, std::size_t first, std::size_t end,
                                           unsigned maxGates, EngineCompute& compute) {
    if (!compute.enabled() || qubits_ > 10) return first;
    using Kernel = StateVector::PreparedGate::Kernel;
    std::vector<StateVector::PreparedGate> prepared;
    prepared.reserve(maxGates);
    auto next = first;
    while (next < end && next - first < maxGates) {
        const auto* gate = std::get_if<GateOperation>(&circuit.instructions[next].operation);
        if (!gate || circuit.instructions[next].condition) break;
        auto operation = StateVector::prepare(*gate, qubits_);
        if (operation.kernel == Kernel::Complex) break;
        if (operation.kernel != Kernel::Identity) {
            auto fused = prepared.empty() ? std::nullopt : StateVector::fusePair(prepared.back(), operation);
            if (fused) prepared.back() = std::move(*fused);
            else prepared.push_back(std::move(operation));
        }
        ++next;
    }
    if (prepared.empty()) return next;
    return applyPreparedBatch(prepared.data(), prepared.size(), compute) ? next : first;
}

bool DensityMatrix::applyPreparedBatch(const StateVector::PreparedGate* gates, std::size_t size,
                                      EngineCompute& compute) {
    const auto count = static_cast<std::uint32_t>(matrix_.size());
    auto& words = compute.packingBuffer();
    words.reserve(2 * count + 32 * size);
    for (const auto value : matrix_) EngineCompute::appendComplex(words, value);
    std::vector<EngineDispatch> commands;
    commands.reserve(size * 2);
    for (std::size_t index = 0; index < size; ++index) {
        const auto& prepared = gates[index];
        const auto offset = static_cast<std::uint32_t>(words.size() / 2);
        const auto gateWidth = prepared.other ? 4u : 2u;
        for (std::size_t i = 0; i < gateWidth * gateWidth; ++i)
            EngineCompute::appendComplex(words, prepared.matrix[i]);
        const auto target = static_cast<std::uint32_t>(prepared.target);
        const auto other = static_cast<std::uint32_t>(prepared.other);
        const auto controls = static_cast<std::uint32_t>(prepared.controls);
        const auto blocks = count / gateWidth;
        commands.push_back({1, target << qubits_, other << qubits_, controls << qubits_, blocks, offset});
        commands.push_back({3, target, other, controls, blocks, offset});
    }
    if (!compute.dispatch(words, commands)) return false;
    double trace = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto value = EngineCompute::readComplex(words, i);
        if (!std::isfinite(value.real()) || !std::isfinite(value.imag()))
            return compute.rejectBatch("The GPU density matrix contained a non-finite value.");
        if (i % (dimension_ + 1) == 0) trace += value.real();
    }
    if (!(std::abs(trace - 1) < 2e-5))
        return compute.rejectBatch("The GPU density matrix did not preserve its trace.");
    for (std::size_t i = 0; i < count; ++i) matrix_[i] = EngineCompute::readComplex(words, i);
    compute.recordSuccess();
    return true;
}

void DensityMatrix::applyNoise(Qubit qubit, const NoiseModel& noise) {
    noise.validate();
    if (qubit >= qubits_) {
        throw std::out_of_range("Noise qubit is outside the density-matrix register");
    }
    if (noise.hasGateNoise()) {
        applyChannels(qubit, noise);
    }
}

void DensityMatrix::reset(Qubit qubit) {
    NoiseModel resetChannel;
    resetChannel.amplitudeDamping = 1;
    applyNoise(qubit, resetChannel);
}

void DensityMatrix::applyChannels(Qubit qubit, const NoiseModel& noise) {
    const auto mask = std::size_t{1} << qubit;
    const auto bitFlip = noise.bitFlip;
    const auto depolarizing = noise.depolarizing;
    const auto amplitude = noise.amplitudeDamping;
    const auto coherence = (1 - 2 * noise.phaseFlip) * (1 - depolarizing) *
                           std::sqrt(1 - amplitude) * std::sqrt(1 - noise.phaseDamping);

    // Apply the single-wire map to each local 2x2 block, including blocks
    // between distinct configurations of the other wires.
    for (std::size_t row = 0; row < dimension_; ++row) {
        if ((row & mask) != 0) {
            continue;
        }
        for (std::size_t col = 0; col < dimension_; ++col) {
            if ((col & mask) != 0) {
                continue;
            }
            auto& a = matrix_[row * dimension_ + col];
            auto& b = matrix_[row * dimension_ + (col | mask)];
            auto& c = matrix_[(row | mask) * dimension_ + col];
            auto& d = matrix_[(row | mask) * dimension_ + (col | mask)];
            const auto mix = (depolarizing / 2) * (a + d);
            const auto ground = (1 - depolarizing) * ((1 - bitFlip) * a + bitFlip * d) + mix;
            const auto excited = (1 - depolarizing) * ((1 - bitFlip) * d + bitFlip * a) + mix;
            const auto upper = coherence * ((1 - bitFlip) * b + bitFlip * c);
            c = coherence * ((1 - bitFlip) * c + bitFlip * b);
            b = upper;
            a = ground + amplitude * excited;
            d = (1 - amplitude) * excited;
        }
    }
}

DensityMatrix DensityMatrix::reducedPureState(const StateVector& state,
                                              const std::vector<Qubit>& retained) {
    DensityMatrix result(retained.size());
    std::size_t mask = 0;
    for (const auto wire : retained) {
        if (wire >= state.qubits() || (mask & (std::size_t{1} << wire))) {
            throw std::invalid_argument("Invalid retained qubits");
        }
        mask |= std::size_t{1} << wire;
    }
    std::vector<std::size_t> offsets(result.dimension());
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        for (std::size_t position = 0; position < retained.size(); ++position) {
            offsets[i] |= ((i >> position) & 1) << retained[position];
        }
    }
    result.matrix_.front() = 0;
    const auto& amplitudes = state.amplitudes();
    // Visit one base per environment basis. Retained bits are always zero in the base.
    const auto environmentMask = (amplitudes.size() - 1) ^ mask;
    for (std::size_t base = 0;; base = ((base | mask) + 1) & environmentMask) {
        for (std::size_t row = 0; row < offsets.size(); ++row) {
            const auto amplitude = amplitudes[base | offsets[row]];
            if (amplitude == StateVector::Amplitude{}) continue;
            for (std::size_t column = 0; column < offsets.size(); ++column) {
                result.matrix_[row * offsets.size() + column] +=
                    amplitude * std::conj(amplitudes[base | offsets[column]]);
            }
        }
        if (base == environmentMask) break;
    }
    return result;
}

bool DensityMatrix::measure(Qubit qubit, double draw) {
    if (qubit >= qubits_) {
        throw std::out_of_range("Measurement qubit is outside the density-matrix register");
    }
    if (!(draw >= 0 && draw < 1)) {
        throw std::invalid_argument("Measurement draw must be in [0, 1)");
    }
    const auto mask = std::size_t{1} << qubit;
    std::array<double, 2> weights{};
    for (std::size_t basis = 0; basis < dimension_; ++basis) {
        weights[(basis & mask) != 0] += probability(basis);
    }
    const bool outcome = weights[0] == 0 ||
                         (weights[1] > 0 && draw * (weights[0] + weights[1]) >= weights[0]);
    collapse(mask, outcome, weights[outcome]);
    return outcome;
}

double DensityMatrix::postselect(Qubit qubit, bool outcome) {
    if (qubit >= qubits_) throw std::out_of_range("Measurement qubit is outside the density-matrix register");
    const auto mask = std::size_t{1} << qubit;
    double weight = 0;
    double total = 0;
    for (std::size_t basis = 0; basis < dimension_; ++basis) {
        const auto population = probability(basis);
        total += population;
        if (((basis & mask) != 0) == outcome) weight += population;
    }
    if (weight <= 0) return 0;
    collapse(mask, outcome, weight);
    return std::clamp(weight / total, 0.0, 1.0);
}

void DensityMatrix::collapse(std::size_t mask, bool outcome, double weight) {
    const auto selected = outcome ? mask : 0;
    for (std::size_t row = 0; row < dimension_; ++row) {
        for (std::size_t col = 0; col < dimension_; ++col) {
            auto& value = matrix_[row * dimension_ + col];
            value = (row & mask) == selected && (col & mask) == selected ? value / weight : Element{};
        }
    }
}

DensityMatrix DensityMatrix::reduced(const std::vector<Qubit>& retained) const {
    std::size_t mask = 0;
    for (const auto qubit : retained) {
        if (qubit >= qubits_ || (mask & (std::size_t{1} << qubit)) != 0) {
            throw std::invalid_argument("Reduced state requires distinct, valid qubits");
        }
        mask |= std::size_t{1} << qubit;
    }

    DensityMatrix result(retained.size());
    std::vector<std::size_t> offsets(result.dimension_);
    for (std::size_t bit = 0; bit < retained.size(); ++bit) {
        const auto span = std::size_t{1} << bit;
        for (std::size_t local = 0; local < span; ++local) {
            offsets[local + span] = offsets[local] | (std::size_t{1} << retained[bit]);
        }
    }
    result.matrix_.front() = 0;
    // Sum entries whose traced-out row and column coordinates are equal.
    for (std::size_t base = 0; base < dimension_; ++base) {
        if ((base & mask) != 0) {
            continue;
        }
        for (std::size_t row = 0; row < result.dimension_; ++row) {
            for (std::size_t col = 0; col < result.dimension_; ++col) {
                result.matrix_[row * result.dimension_ + col] +=
                    matrix_[(base | offsets[row]) * dimension_ + (base | offsets[col])];
            }
        }
    }
    return result;
}

DensityMatrix simulateDensityMatrix(const Circuit& circuit, const NoiseModel& noise,
                                    std::size_t qubitLimit) {
    if (circuit.qubits == 0 || circuit.qubits > std::min(qubitLimit, DensityMatrix::maxQubits)) {
        throw std::invalid_argument("Circuit exceeds the configured density-matrix qubit range");
    }
    noise.validate();
    for (const auto& instruction : circuit.instructions) {
        if (instruction.condition || std::holds_alternative<Measurement>(instruction.operation)) {
            throw std::invalid_argument("Measurements and conditions require the shot engine");
        }
        if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
            validateStateVectorGate(*gate, circuit.qubits);
        } else if (std::get<Reset>(instruction.operation).qubit >= circuit.qubits) {
            throw std::out_of_range("Reset qubit is outside the density-matrix register");
        }
    }
    DensityMatrix state(circuit.qubits);
    for (const auto& instruction : circuit.instructions) {
        if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
            state.apply(*gate, noise);
        } else {
            state.reset(std::get<Reset>(instruction.operation).qubit);
        }
    }
    return state;
}

} // namespace qubitica
