#include "fock_state.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace qubitica {
namespace {

using Complex = FockState::Amplitude;
constexpr Complex imaginary{0, 1};

struct Entry {
    std::size_t row;
    std::size_t column;
    Complex coefficient;
};

struct Ladder {
    std::size_t mode;
    int change;
};

void addTerm(std::vector<Entry>& entries, std::size_t dimension, std::size_t cutoff,
             Complex coefficient, std::initializer_list<Ladder> factors) {
    const std::array<std::size_t, 2> stride{1, cutoff};
    for (std::size_t column = 0; column < dimension; ++column) {
        auto row = column;
        auto value = coefficient;
        for (const auto [mode, change] : factors) {
            const auto step = stride[mode];
            const auto n = row / step % cutoff;
            if ((change == 1 && n + 1 == cutoff) || (change == -1 && n == 0)) {
                value = 0;
                break;
            }
            value *= std::sqrt(static_cast<double>(change == 1 ? n + 1 : n));
            row = change == 1 ? row + step : row - step;
        }
        if (value != Complex{}) {
            entries.push_back({row, column, value});
        }
    }
}

// Generators use x = a + a† and p = i(a† - a), with hbar = 2.
std::vector<Entry> generator(const FockOperation& operation, std::size_t dimension,
                             std::size_t cutoff) {
    std::vector<Entry> entries;
    const auto strength = operation.strength;
    const auto z = strength * std::polar(1.0, operation.phase);
    const auto term = [&](Complex coefficient, std::initializer_list<Ladder> factors) {
        addTerm(entries, dimension, cutoff, coefficient, factors);
    };
    switch (operation.gate) {
        case FockGate::Displacement:
            term(z, {{0, 1}});
            term(-std::conj(z), {{0, -1}});
            break;
        case FockGate::Squeezing:
            term(-0.5 * z, {{0, 1}, {0, 1}});
            term(0.5 * std::conj(z), {{0, -1}, {0, -1}});
            break;
        case FockGate::TwoModeSqueezing:
            term(z, {{0, 1}, {1, 1}});
            term(-std::conj(z), {{0, -1}, {1, -1}});
            break;
        case FockGate::BeamSplitter:
            term(z, {{0, -1}, {1, 1}});
            term(-std::conj(z), {{0, 1}, {1, -1}});
            break;
        case FockGate::ControlledZ: case FockGate::Sum:
            for (const auto first : {-1, 1}) {
                for (const auto second : {-1, 1}) {
                    const auto coefficient = operation.gate == FockGate::ControlledZ
                        ? imaginary * (strength / 2) : Complex{second * strength / 2, 0};
                    term(coefficient, {{0, first}, {1, second}});
                }
            }
            break;
        case FockGate::CubicPhase:
            for (const auto first : {-1, 1}) {
                for (const auto second : {-1, 1}) {
                    for (const auto third : {-1, 1}) {
                        term(imaginary * (strength / 6), {{0, first}, {0, second}, {0, third}});
                    }
                }
            }
            break;
        default:
            throw std::invalid_argument("Unknown Fock generator");
    }
    return entries;
}

} // namespace

FockState::FockState(std::size_t modes, std::size_t cutoff) : cutoff_(cutoff) {
    constexpr std::size_t maxDimension = 65536;
    if (modes == 0 || cutoff < 2 || cutoff > 64) {
        throw std::invalid_argument("Invalid Fock cutoff or mode count");
    }
    std::size_t dimension = 1;
    for (std::size_t mode = 0; mode < modes; ++mode) {
        if (dimension > maxDimension / cutoff) {
            throw std::invalid_argument("Fock state exceeds supported dimension");
        }
        strides_.push_back(dimension);
        dimension *= cutoff;
    }
    amplitudes_.resize(dimension);
    amplitudes_[0] = 1;
}

void FockState::prepareNumberState(const std::vector<std::size_t>& occupations) {
    if (occupations.size() != strides_.size()) {
        throw std::invalid_argument("Incorrect number of mode occupations");
    }
    std::size_t index = 0;
    for (std::size_t mode = 0; mode < occupations.size(); ++mode) {
        if (occupations[mode] >= cutoff_) {
            throw std::out_of_range("Occupation exceeds Fock cutoff");
        }
        index += occupations[mode] * strides_[mode];
    }
    std::fill(amplitudes_.begin(), amplitudes_.end(), Complex{});
    amplitudes_[index] = 1;
}

double FockState::apply(const FockOperation& operation) {
    const auto gate = operation.gate;
    const bool twoModes = gate == FockGate::BeamSplitter || gate == FockGate::TwoModeSqueezing ||
                          gate == FockGate::ControlledZ || gate == FockGate::Sum;
    const auto& modes = operation.modes;
    if (modes.size() != (twoModes ? 2 : 1) || modes[0] >= strides_.size() ||
        (twoModes && (modes[1] >= strides_.size() || modes[0] == modes[1])) ||
        !std::isfinite(operation.strength) || !std::isfinite(operation.phase)) {
        throw std::invalid_argument("Invalid Fock operation parameters or modes");
    }
    const auto stride = strides_[modes[0]];
    if (gate == FockGate::Rotation || gate == FockGate::Kerr || gate == FockGate::Parity) {
        const auto strength = gate == FockGate::Parity ? std::acos(-1.0) : operation.strength;
        const auto angle = std::remainder(strength, 2 * std::acos(-1.0));
        for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
            const auto n = index / stride % cutoff_;
            amplitudes_[index] *= std::polar(1.0, angle * (gate == FockGate::Kerr ? n * n : n));
        }
        return 1;
    }
    if (gate == FockGate::PhotonAddition || gate == FockGate::PhotonSubtraction) {
        std::vector<Complex> result(amplitudes_.size());
        double weight = 0;
        const bool add = gate == FockGate::PhotonAddition;
        for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
            const auto n = index / stride % cutoff_;
            if ((add && n + 1 == cutoff_) || (!add && n == 0)) {
                continue;
            }
            const auto output = add ? index + stride : index - stride;
            result[output] = std::sqrt(static_cast<double>(add ? n + 1 : n)) * amplitudes_[index];
            weight += std::norm(result[output]);
        }
        if (weight > 0) {
            const auto scale = 1 / std::sqrt(weight);
            for (auto& amplitude : result) {
                amplitude *= scale;
            }
            amplitudes_.swap(result);
        }
        return weight;
    }

    const auto other = twoModes ? strides_[modes[1]] : 0;
    const auto dimension = twoModes ? cutoff_ * cutoff_ : cutoff_;
    const auto entries = generator(operation, dimension, cutoff_);
    std::vector<double> columnNorms(dimension);
    for (const auto& entry : entries) {
        columnNorms[entry.column] += std::abs(entry.coefficient);
    }
    const auto norm = *std::max_element(columnNorms.begin(), columnNorms.end());
    if (!std::isfinite(norm) || norm > 128) {
        throw std::invalid_argument("Fock generator exceeds supported numerical range");
    }
    if (norm == 0) {
        return 1;
    }

    // Repeated Taylor steps, each with generator one-norm at most 1/2.
    const auto steps = static_cast<unsigned>(std::ceil(2 * norm));
    std::vector<std::size_t> offsets(dimension);
    for (std::size_t index = 0; index < dimension; ++index) {
        offsets[index] = (index % cutoff_) * stride + (index / cutoff_) * other;
    }
    std::vector<Complex> state(dimension), term(dimension), next(dimension);
    for (std::size_t base = 0; base < amplitudes_.size(); ++base) {
        if (base / stride % cutoff_ != 0 || (twoModes && base / other % cutoff_ != 0)) {
            continue;
        }
        bool populated = false;
        for (std::size_t index = 0; index < dimension; ++index) {
            state[index] = amplitudes_[base + offsets[index]];
            populated |= state[index] != Complex{};
        }
        if (!populated) {
            continue;
        }
        for (unsigned step = 0; step < steps; ++step) {
            term = state;
            for (unsigned degree = 1; degree <= 15; ++degree) {
                std::fill(next.begin(), next.end(), Complex{});
                const auto divisor = static_cast<double>(steps * degree);
                for (const auto& entry : entries) {
                    next[entry.row] += entry.coefficient * term[entry.column] / divisor;
                }
                for (std::size_t index = 0; index < dimension; ++index) {
                    state[index] += next[index];
                }
                term.swap(next);
            }
        }
        for (std::size_t index = 0; index < dimension; ++index) {
            amplitudes_[base + offsets[index]] = state[index];
        }
    }
    return 1;
}

} // namespace qubitica
