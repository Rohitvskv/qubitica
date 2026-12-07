#include "error_correction.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <string_view>

namespace qubitica::algorithms {
namespace {

using PauliString = std::vector<PauliTerm>;

PauliString paulis(std::string_view labels) {
    PauliString terms;
    for (Qubit wire = 0; wire < labels.size(); ++wire) {
        switch (labels[wire]) {
            case 'X': terms.push_back({wire, Pauli::X}); break;
            case 'Y': terms.push_back({wire, Pauli::Y}); break;
            case 'Z': terms.push_back({wire, Pauli::Z}); break;
            case 'I': break;
            default: throw std::logic_error("Invalid code stabilizer descriptor");
        }
    }
    return terms;
}

struct Definition {
    std::size_t width;
    std::vector<PauliString> stabilizers;
    PauliString logicalX;
    PauliString logicalZ;
};

const Definition& definition(QuantumCode code) {
    static const Definition five{5, {paulis("XZZXI"), paulis("IXZZX"), paulis("XIXZZ"),
                                      paulis("ZXIXZ")}, paulis("XXXXX"), paulis("ZZZZZ")};
    static const Definition steane{7, {paulis("IIIXXXX"), paulis("IXXIIXX"), paulis("XIXIXIX"),
                                       paulis("IIIZZZZ"), paulis("IZZIIZZ"), paulis("ZIZIZIZ")},
                                   paulis("XXXXXXX"), paulis("ZZZZZZZ")};
    static const Definition shor{9, {paulis("ZZIIIIIII"), paulis("IZZIIIIII"),
                                     paulis("IIIZZIIII"), paulis("IIIIZZIII"),
                                     paulis("IIIIIIZZI"), paulis("IIIIIIIZZ"),
                                     paulis("XXXXXXIII"), paulis("IIIXXXXXX")},
                                 paulis("ZIIZIIZII"), paulis("XXXIIIIII")};
    switch (code) {
        case QuantumCode::FiveQubit: return five;
        case QuantumCode::Steane: return steane;
        case QuantumCode::ShorNine: return shor;
    }
    throw std::invalid_argument("Unsupported quantum code");
}

StateVector projectPositive(const StateVector& state, const PauliString& check) {
    auto projected = state;
    applyStabilizer(projected, check);
    auto result = state.amplitudes();
    double weight = 0;
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index] += projected.amplitudes()[index];
        weight += std::norm(result[index]);
    }
    if (!(weight > 0)) {
        throw std::logic_error("Stabilizer projection annihilated the reference state");
    }
    for (auto& value : result) {
        value /= std::sqrt(weight);
    }
    return StateVector::fromAmplitudes(state.qubits(), std::move(result));
}

std::size_t syndromeFor(const Definition& code, const PauliTerm& error) {
    std::size_t value = 0;
    for (std::size_t i = 0; i < code.stabilizers.size(); ++i) {
        for (const auto& term : code.stabilizers[i]) {
            if (term.qubit == error.qubit && term.pauli != error.pauli) {
                value |= std::size_t{1} << i;
            }
        }
    }
    return value;
}

std::optional<PauliTerm> lookupCorrection(const Definition& code, std::size_t syndrome) {
    if (syndrome == 0) {
        return {};
    }
    for (Qubit wire = 0; wire < code.width; ++wire) {
        for (const auto axis : {Pauli::X, Pauli::Y, Pauli::Z}) {
            if (syndromeFor(code, {wire, axis}) == syndrome) {
                return PauliTerm{wire, axis};
            }
        }
    }
    return {};
}

} // namespace

StateVector encode(QuantumCode type, double theta, double phi) {
    if (!std::isfinite(theta) || !std::isfinite(phi)) {
        throw std::invalid_argument("Logical state angles must be finite");
    }
    const auto& code = definition(type);
    StateVector zero(code.width);
    for (const auto& stabilizer : code.stabilizers) {
        zero = projectPositive(zero, stabilizer);
    }
    zero = projectPositive(zero, code.logicalZ);
    auto one = zero;
    applyStabilizer(one, code.logicalX);
    auto encoded = zero.amplitudes();
    const auto alpha = std::cos(theta / 2);
    const auto beta = std::polar(1.0, phi) * std::sin(theta / 2);
    for (std::size_t index = 0; index < encoded.size(); ++index) {
        encoded[index] = alpha * encoded[index] + beta * one.amplitudes()[index];
    }
    return StateVector::fromAmplitudes(code.width, std::move(encoded));
}

CorrectedState correct(QuantumCode type, const StateVector& state, std::uint64_t seed) {
    const auto& code = definition(type);
    if (state.qubits() != code.width) {
        throw std::invalid_argument("Input width does not match the selected code");
    }
    auto amplitudes = state.amplitudes();
    amplitudes.resize(2 * amplitudes.size());
    auto working = StateVector::fromAmplitudes(code.width + 1, std::move(amplitudes));
    std::mt19937_64 rng(seed);
    std::size_t syndrome = 0;
    for (std::size_t i = 0; i < code.stabilizers.size(); ++i) {
        extractSyndrome(working, code.stabilizers[i], code.width);
        if (working.measure(code.width, static_cast<double>(rng() >> 11) * 0x1p-53)) {
            syndrome |= std::size_t{1} << i;
            working.apply({Gate::X, {code.width}});
        }
    }
    const auto correction = lookupCorrection(code, syndrome);
    if (correction) {
        applyStabilizer(working, {*correction});
    }
    auto reduced = working.amplitudes();
    reduced.resize(state.amplitudes().size());
    return {StateVector::fromAmplitudes(code.width, std::move(reduced)), syndrome, correction};
}

void steaneTransversal(StateVector& state, Gate logicalGate, Qubit first) {
    if (first > state.qubits() || state.qubits() - first < 7) {
        throw std::invalid_argument("Steane transversal gate needs seven contiguous wires");
    }
    switch (logicalGate) {
        case Gate::H: case Gate::X: case Gate::Z: break;
        case Gate::S: logicalGate = Gate::Sdg; break;
        case Gate::Sdg: logicalGate = Gate::S; break;
        default: throw std::invalid_argument("Unsupported transversal Steane gate");
    }
    for (Qubit index = 0; index < 7; ++index) {
        state.apply({logicalGate, {first + index}});
    }
}

void steaneTransversalCnot(StateVector& state, Qubit control, Qubit target) {
    if (control > state.qubits() || target > state.qubits() ||
        state.qubits() - control < 7 || state.qubits() - target < 7 ||
        (control < target ? target - control : control - target) < 7) {
        throw std::invalid_argument("Transversal CNOT needs two disjoint Steane blocks");
    }
    for (Qubit index = 0; index < 7; ++index) {
        state.apply({Gate::CX, {target + index}, {control + index}});
    }
}

Circuit magicStateInjection(double theta, double phi) {
    if (!std::isfinite(theta) || !std::isfinite(phi)) {
        throw std::invalid_argument("Magic-state input angles must be finite");
    }
    const auto pi = std::acos(-1.0);
    return {2, 2, {{GateOperation{Gate::U, {0}, {}, {theta, phi, 0}}},
                   {GateOperation{Gate::H, {1}}},
                   {GateOperation{Gate::T, {1}}},
                   {GateOperation{Gate::CX, {1}, {0}}},
                   {Measurement{1, 0}},
                   {GateOperation{Gate::S, {0}}, Condition{0, true}},
                   {GateOperation{Gate::U, {0}, {}, {-theta, 0, -std::remainder(phi, 2 * pi) - pi / 4}}},
                   {Measurement{0, 1}}}};
}

} // namespace qubitica::algorithms
