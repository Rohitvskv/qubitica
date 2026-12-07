#pragma once

#include "state_vector.h"

namespace qubitica {

enum class Pauli { X, Y, Z };

struct PauliTerm {
    Qubit qubit;
    Pauli pauli;
};

void applyStabilizer(StateVector& state, const std::vector<PauliTerm>& terms);
// Ancilla must start in |0>. Its computational value stores the syndrome.
void extractSyndrome(StateVector& state, const std::vector<PauliTerm>& terms, Qubit ancilla);

// Ideal type-II fusion: select eigenvalues of XX and ZZ (false means +1).
// The two measured wires retain decoded Bell outcomes; other wires hold the conditional state.
double fuseBell(StateVector& state, Qubit first, Qubit second, bool xxMinus, bool zzMinus);

// Resource is supplied in |A> = T|+>. Select the measured resource bit and apply correction.
double injectMagicT(StateVector& state, Qubit data, Qubit resource, bool outcome);

} // namespace qubitica
