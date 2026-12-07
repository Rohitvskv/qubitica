#pragma once
#include "state_vector.h"
#include <array>

namespace qubitica::algorithms {

// Real positive-definite 2x2 reference model. Matrix entries are {A00, A01, A11}.
Circuit hhlCircuit(const std::array<double, 3>& matrix, const std::array<double, 2>& rhs,
                   std::size_t precisionBits);
struct HhlResult {
    std::array<std::complex<double>, 2> solutionState;
    double successProbability;
};
HhlResult solveHhl(const std::array<double, 3>& matrix, const std::array<double, 2>& rhs,
                   std::size_t precisionBits);

using RealMatrix2 = std::array<double, 4>;
RealMatrix2 quantumMatrixMultiply(const RealMatrix2& first, const RealMatrix2& second);
RealMatrix2 quantumMatrixInverse(const std::array<double, 3>& matrix, std::size_t precision);
std::array<double, 2> quantumLeastSquares(const std::vector<std::array<double, 2>>& features,
    const std::vector<double>& labels, std::size_t precision);
double quantumRegressionPredict(const std::array<double, 2>& coefficients,
                                const std::array<double, 2>& features);

struct SpectralComponent {
    double value, probability;
    std::array<StateVector::Amplitude, 2> component;
};
std::vector<SpectralComponent> quantumPca(const std::array<double, 2>& diagonal,
    StateVector::Amplitude upperOffDiagonal, const std::array<StateVector::Amplitude, 2>& probe,
    std::size_t precision);
std::vector<SpectralComponent> quantumSingularValues(const RealMatrix2& matrix,
    const std::array<StateVector::Amplitude, 2>& probe, std::size_t precision);

} // namespace qubitica::algorithms
