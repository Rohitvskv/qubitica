#include "encoded_gates.h"

#include <stdexcept>

namespace qubitica {
namespace {

Gate pauliGate(Pauli pauli, bool controlled) {
    switch (pauli) {
        case Pauli::X: return controlled ? Gate::CX : Gate::X;
        case Pauli::Y: return controlled ? Gate::CY : Gate::Y;
        case Pauli::Z: return controlled ? Gate::CZ : Gate::Z;
    }
    throw std::invalid_argument("Unknown Pauli operator");
}

void validateTerms(const StateVector& state, const std::vector<PauliTerm>& terms,
                   std::optional<Qubit> ancilla) {
    if (terms.empty() || (ancilla && *ancilla >= state.qubits())) {
        throw std::invalid_argument("Invalid stabilizer terms or ancilla");
    }
    std::size_t seen = ancilla ? std::size_t{1} << *ancilla : 0;
    for (const auto term : terms) {
        if (term.qubit >= state.qubits() || (seen & (std::size_t{1} << term.qubit)) != 0) {
            throw std::invalid_argument("Pauli terms require distinct, valid wires");
        }
        pauliGate(term.pauli, false);
        seen |= std::size_t{1} << term.qubit;
    }
}

void validatePair(const StateVector& state, Qubit first, Qubit second) {
    if (first == second || first >= state.qubits() || second >= state.qubits()) {
        throw std::invalid_argument("Operation requires two distinct, valid wires");
    }
}

} // namespace

void applyStabilizer(StateVector& state, const std::vector<PauliTerm>& terms) {
    validateTerms(state, terms, std::nullopt);
    for (const auto term : terms) {
        state.apply({pauliGate(term.pauli, false), {term.qubit}});
    }
}

void extractSyndrome(StateVector& state, const std::vector<PauliTerm>& terms, Qubit ancilla) {
    validateTerms(state, terms, ancilla);
    state.apply({Gate::H, {ancilla}});
    for (const auto term : terms) {
        state.apply({pauliGate(term.pauli, true), {term.qubit}, {ancilla}});
    }
    state.apply({Gate::H, {ancilla}});
}

double fuseBell(StateVector& state, Qubit first, Qubit second, bool xxMinus, bool zzMinus) {
    validatePair(state, first, second);
    auto branch = state;
    branch.apply({Gate::CX, {second}, {first}});
    branch.apply({Gate::H, {first}});
    const auto probability = branch.postselect({{first, xxMinus}, {second, zzMinus}});
    if (probability > 0) {
        state = std::move(branch);
    }
    return probability;
}

double injectMagicT(StateVector& state, Qubit data, Qubit resource, bool outcome) {
    validatePair(state, data, resource);
    auto branch = state;
    branch.apply({Gate::CX, {resource}, {data}});
    const auto probability = branch.postselect({{resource, outcome}});
    if (probability > 0) {
        if (outcome) {
            branch.apply({Gate::S, {data}});
        }
        state = std::move(branch);
    }
    return probability;
}

} // namespace qubitica
