#pragma once
#include "encoded_gates.h"

namespace qubitica::algorithms {

enum class QuantumCode { FiveQubit, Steane, ShorNine };
struct CorrectedState {
    StateVector state;
    std::size_t syndrome;
    std::optional<PauliTerm> correction;
};

StateVector encode(QuantumCode code, double theta, double phi);
CorrectedState correct(QuantumCode code, const StateVector& state, std::uint64_t seed);
void steaneTransversal(StateVector& state, Gate logicalGate, Qubit firstWire = 0);
void steaneTransversalCnot(StateVector& state, Qubit control, Qubit target);

// The low classical bit is the resource measurement and the high bit is the output check.
Circuit magicStateInjection(double theta, double phi);

} // namespace qubitica::algorithms
