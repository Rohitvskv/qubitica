#pragma once
#include "variational.h"

namespace qubitica::algorithms {

struct LinearCombinationTerm {
    std::complex<double> coefficient;
    std::vector<PauliTerm> operators;
};
struct PostselectedState {
    StateVector state;
    double weight;
};
// PREPARE/SELECT/unprepare simulation with postselection on index zero.
std::vector<StateVector::Amplitude> linearCombinationAction(const StateVector& input,
    const std::vector<LinearCombinationTerm>& terms);
PostselectedState postselectLinearCombination(const StateVector& input,
    const std::vector<LinearCombinationTerm>& terms);
PostselectedState taylorEvolution(const StateVector& input, const std::vector<HamiltonianTerm>& h,
    double time, std::size_t segments, std::size_t order, bool imaginary = false);
std::vector<double> qubitizationMoments(const StateVector& input,
    const std::vector<HamiltonianTerm>& h, std::size_t degree);
std::vector<StateVector::Amplitude> qsvtPolynomial(const StateVector& input,
    const std::vector<HamiltonianTerm>& h, const std::vector<double>& phases);
StateVector qubitizedEvolution(const StateVector& input, const std::vector<HamiltonianTerm>& h,
    double time, std::size_t degree);
Circuit interactionPicture(std::size_t qubits, const std::vector<HamiltonianTerm>& diagonal,
    const std::vector<HamiltonianTerm>& perturbation, double time, std::size_t slices);

double singleExcitationEquationOfMotion(const StateVector& reference,
    const std::vector<HamiltonianTerm>& h, Qubit occupied, Qubit virtualOrbital);

} // namespace qubitica::algorithms
