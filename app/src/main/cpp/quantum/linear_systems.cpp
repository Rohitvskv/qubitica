#include "linear_systems.h"
#include "spectral.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace qubitica::algorithms {

Circuit hhlCircuit(const std::array<double, 3>& matrix, const std::array<double, 2>& rhs,
                   std::size_t precision) {
    if (precision < 2 || precision > 8 ||
        !std::all_of(matrix.begin(), matrix.end(), [](double x) { return std::isfinite(x); }) ||
        !std::isfinite(rhs[0]) || !std::isfinite(rhs[1]) || (rhs[0] == 0 && rhs[1] == 0)) {
        throw std::invalid_argument("HHL needs a finite, nonzero input with 2–8 phase bits");
    }
    const auto scale = std::max({std::abs(matrix[0]), std::abs(matrix[1]), std::abs(matrix[2])});
    if (scale == 0) {
        throw std::invalid_argument("HHL matrix must be positive definite");
    }
    const auto a = matrix[0] / scale, b = matrix[1] / scale, d = matrix[2] / scale;
    const auto mean = (a + d) / 2;
    const auto radius = std::hypot((a - d) / 2, b);
    const auto largest = mean + radius;
    const auto smallest = mean - radius;
    const auto bins = std::size_t{1} << precision;
    if (!(smallest > 0) || smallest / largest < 2.0 / bins) {
        throw std::invalid_argument("HHL phase register cannot resolve the positive spectrum");
    }

    const auto pi = std::acos(-1.0);
    const auto data = precision;
    const auto flag = data + 1;
    const auto basisAngle = std::atan2(2 * b, a - d);
    const auto dataAngle = std::remainder(2 * std::atan2(rhs[1], rhs[0]) - basisAngle, 4 * pi);
    const auto reciprocalScale = smallest / (2 * largest);
    std::vector<Qubit> clock(precision);
    std::iota(clock.begin(), clock.end(), Qubit{0});
    Circuit circuit{precision + 2, 0};
    const auto gate = [&](Gate kind, std::vector<Qubit> targets, std::vector<Qubit> controls = {},
                          std::vector<double> angles = {}) {
        circuit.instructions.push_back({GateOperation{kind, std::move(targets),
                                                       std::move(controls), std::move(angles)}});
    };
    const auto power = [&](Qubit control, bool inverse) {
        const auto phase0 = pi;
        const auto phase1 = pi * smallest / largest;
        const auto direction = inverse ? -1.0 : 1.0;
        const auto factor = static_cast<double>(std::size_t{1} << control);
        gate(Gate::P, {control}, {}, {direction * factor * phase0});
        gate(Gate::CP, {data}, {control}, {direction * factor * (phase1 - phase0)});
    };

    gate(Gate::Ry, {data}, {}, {dataAngle});
    for (const auto wire : clock) {
        gate(Gate::H, {wire});
        power(wire, false);
    }
    gate(Gate::InverseQFT, clock);
    for (std::size_t bin = 1; bin < bins; ++bin) {
        const auto reciprocal = reciprocalScale * bins / bin;
        if (reciprocal > 1 + 1e-12) {
            continue;
        }
        for (const auto wire : clock) {
            if (((bin >> wire) & 1) == 0) {
                gate(Gate::X, {wire});
            }
        }
        gate(Gate::MCU, {flag}, clock, {2 * std::asin(std::min(1.0, reciprocal)), 0, 0, 0});
        for (const auto wire : clock) {
            if (((bin >> wire) & 1) == 0) {
                gate(Gate::X, {wire});
            }
        }
    }
    gate(Gate::QFT, clock);
    for (auto wire = clock.rbegin(); wire != clock.rend(); ++wire) {
        power(*wire, true);
        gate(Gate::H, {*wire});
    }
    gate(Gate::Ry, {data}, {}, {basisAngle});
    return circuit;
}

HhlResult solveHhl(const std::array<double, 3>& matrix, const std::array<double, 2>& rhs,
                   std::size_t precision) {
    const auto state = simulateStateVector(hhlCircuit(matrix, rhs, precision));
    const auto flag = std::size_t{1} << (precision + 1);
    const std::array<std::complex<double>, 2> components{
        state.amplitudes()[flag], state.amplitudes()[flag | (flag >> 1)]
    };
    const auto weight = std::norm(components[0]) + std::norm(components[1]);
    if (weight <= 0) {
        throw std::runtime_error("HHL postselection had zero probability");
    }
    const auto norm = std::sqrt(weight);
    return {{components[0] / norm, components[1] / norm}, weight};
}

namespace {

std::vector<LinearCombinationTerm> pauliExpansion(const RealMatrix2& matrix) {
    for (const auto value : matrix) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("Matrix entries must be finite");
        }
    }
    const auto [a, b, c, d] = matrix;
    return {{a / 2 + d / 2, {}}, {b / 2 + c / 2, {{0, Pauli::X}}},
            {a / 2 - d / 2, {{0, Pauli::Z}}}, {{0, b / 2 - c / 2}, {{0, Pauli::Y}}}};
}

std::array<double, 2> rescaleHhl(const std::array<double, 3>& matrix,
    const std::array<double, 2>& rhs, std::size_t precision) {
    const auto solved = solveHhl(matrix, rhs, precision);
    const auto lower = matrix[0] / 2 + matrix[2] / 2 -
                       std::hypot(matrix[0] / 2 - matrix[2] / 2, matrix[1]);
    const auto scale = std::hypot(rhs[0], rhs[1]) * std::sqrt(solved.successProbability) / lower;
    return {scale * solved.solutionState[0].real(), scale * solved.solutionState[1].real()};
}

std::vector<SpectralComponent> phaseSpectrum(double a, double d, StateVector::Amplitude edge,
    const std::array<StateVector::Amplitude, 2>& probe, std::size_t precision, double scale) {
    if (precision < 2 || precision > 8 || !(scale > 0) || !std::isfinite(scale)) {
        throw std::invalid_argument("Spectral estimation needs positive finite scaling and 2–8 phase bits");
    }
    const auto lambda = a / 2 + d / 2;
    const auto radius = std::hypot((a - d) / 2, std::abs(edge));
    const auto theta = std::atan2(2 * std::abs(edge), a - d);
    const auto phi = -std::arg(edge);
    const auto pi = std::acos(-1.0);
    const auto bins = std::size_t{1} << precision;
    std::vector<StateVector::Amplitude> initial(2 * bins);
    initial[0] = probe[0];
    initial[bins] = probe[1];
    auto state = StateVector::fromAmplitudes(precision + 1, std::move(initial));
    state.apply({Gate::U, {precision}, {}, {-theta, 0, -phi}});
    std::vector<Qubit> clock(precision);
    std::iota(clock.begin(), clock.end(), Qubit{0});
    for (const auto wire : clock) {
        state.apply({Gate::H, {wire}});
        const auto evolution = std::ldexp(pi / scale, static_cast<int>(wire));
        state.apply({Gate::P, {wire}, {}, {evolution * (lambda + radius)}});
        state.apply({Gate::CP, {precision}, {wire}, {-2 * evolution * radius}});
    }
    state.apply({Gate::InverseQFT, clock});
    state.apply({Gate::U, {precision}, {}, {theta, phi, 0}});
    std::vector<SpectralComponent> output;
    for (std::size_t bin = 0; bin < bins; ++bin) {
        const auto weight = state.probability(bin) + state.probability(bin + bins);
        if (weight > 1e-14) {
            const auto norm = std::sqrt(weight);
            output.push_back({2 * scale * (static_cast<double>(bin) / bins), weight,
                              {state.amplitudes()[bin] / norm, state.amplitudes()[bin + bins] / norm}});
        }
    }
    std::stable_sort(output.begin(), output.end(),
                     [](const auto& left, const auto& right) { return left.value > right.value; });
    return output;
}
} // namespace

RealMatrix2 quantumMatrixMultiply(const RealMatrix2& first, const RealMatrix2& second) {
    const auto a = pauliExpansion(first);
    const auto b = pauliExpansion(second);
    RealMatrix2 output{};
    const auto allZero = [](const auto& terms) {
        return std::all_of(terms.begin(), terms.end(), [](const auto& term) {
            return term.coefficient == StateVector::Amplitude{};
        });
    };
    if (allZero(a) || allZero(b)) {
        return output;
    }
    for (std::size_t col = 0; col < 2; ++col) {
        StateVector basis(1);
        if (col != 0) {
            basis.apply({Gate::X, {0}});
        }
        auto intermediate = linearCombinationAction(basis, b);
        const auto norm = std::hypot(std::abs(intermediate[0]), std::abs(intermediate[1]));
        if (norm > 0) {
            for (auto& value : intermediate) {
                value /= norm;
            }
            const auto state = StateVector::fromAmplitudes(1, std::move(intermediate));
            const auto result = linearCombinationAction(state, a);
            output[col] = norm * result[0].real();
            output[2 + col] = norm * result[1].real();
        }
    }
    return output;
}

RealMatrix2 quantumMatrixInverse(const std::array<double, 3>& matrix, std::size_t precision) {
    const auto first = rescaleHhl(matrix, {1, 0}, precision);
    const auto second = rescaleHhl(matrix, {0, 1}, precision);
    return {first[0], second[0], first[1], second[1]};
}

std::array<double, 2> quantumLeastSquares(const std::vector<std::array<double, 2>>& features,
    const std::vector<double>& labels, std::size_t precision) {
    if (features.size() < 2 || features.size() != labels.size()) {
        throw std::invalid_argument("Least squares requires matching samples and targets");
    }
    std::array<double, 3> gram{};
    std::array<double, 2> rhs{};
    for (std::size_t i = 0; i < features.size(); ++i) {
        const auto [a, b] = features[i];
        if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(labels[i])) {
            throw std::invalid_argument("Least-squares samples must be finite");
        }
        gram[0] += a * a;
        gram[1] += a * b;
        gram[2] += b * b;
        rhs[0] += a * labels[i];
        rhs[1] += b * labels[i];
    }
    if (rhs[0] == 0 && rhs[1] == 0) {
        hhlCircuit(gram, {1, 0}, precision); // Validate rank and supported precision.
        return {};
    }
    return rescaleHhl(gram, rhs, precision);
}

double quantumRegressionPredict(const std::array<double, 2>& coefficients,
                                const std::array<double, 2>& features) {
    return std::inner_product(coefficients.begin(), coefficients.end(), features.begin(), 0.0);
}

std::vector<SpectralComponent> quantumPca(const std::array<double, 2>& diagonal,
    StateVector::Amplitude edge, const std::array<StateVector::Amplitude, 2>& probe,
    std::size_t precision) {
    if (!(diagonal[0] >= 0 && diagonal[1] >= 0) ||
        !(std::abs(diagonal[0] + diagonal[1] - 1) < 1e-12) ||
        !(std::norm(edge) <= diagonal[0] * diagonal[1] + 1e-14)) {
        throw std::invalid_argument("PCA requires a positive, trace-one qubit density matrix");
    }
    return phaseSpectrum(diagonal[0], diagonal[1], edge, probe, precision, 1);
}

std::vector<SpectralComponent> quantumSingularValues(const RealMatrix2& matrix,
    const std::array<StateVector::Amplitude, 2>& probe, std::size_t precision) {
    const auto [a,b,c,d] = matrix;
    const auto g0 = a * a + c * c, g1 = b * b + d * d, gEdge = a * b + c * d;
    const auto scale = g0 / 2 + g1 / 2 + std::hypot((g0 - g1) / 2, gEdge);
    if (!std::isfinite(g0) || !std::isfinite(g1) || !std::isfinite(gEdge) || !std::isfinite(scale)) {
        throw std::invalid_argument("Invalid 2×2 singular-value input");
    }
    auto result = phaseSpectrum(g0, g1, gEdge, probe, precision, scale == 0 ? 1 : scale);
    for (auto& item : result) {
        item.value = std::sqrt(item.value);
    }
    return result;
}

} // namespace qubitica::algorithms
