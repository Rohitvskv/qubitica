#include "mps_svd.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace qubitica::mps_detail {
namespace {

Matrix adjoint(const Matrix& matrix) {
    Matrix result(matrix.cols, matrix.rows);
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        for (std::size_t col = 0; col < matrix.cols; ++col) {
            result(col, row) = std::conj(matrix(row, col));
        }
    }
    return result;
}

double columnNorm(const Matrix& matrix, std::size_t col) {
    double result = 0;
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        result += std::norm(matrix(row, col));
    }
    return result;
}

void rotate(Matrix& matrix, std::size_t p, std::size_t q, double cosine, Complex sine) {
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        const auto left = matrix(row, p);
        const auto right = matrix(row, q);
        matrix(row, p) = cosine * left - std::conj(sine) * right;
        matrix(row, q) = sine * left + cosine * right;
    }
}

} // namespace

Svd decompose(Matrix matrix) {
    if (matrix.rows < matrix.cols) {
        const auto reversed = decompose(adjoint(matrix));
        return {adjoint(reversed.right), reversed.singular, adjoint(reversed.left)};
    }
    Matrix rotations(matrix.cols, matrix.cols);
    for (std::size_t col = 0; col < matrix.cols; ++col) {
        rotations(col, col) = 1;
    }
    const double weight = std::accumulate(matrix.entries.begin(), matrix.entries.end(), 0.0,
        [](double sum, Complex entry) { return sum + std::norm(entry); });
    if (!(weight > 0) || !std::isfinite(weight)) {
        throw std::runtime_error("MPS decomposition requires a finite, nonzero tensor");
    }

    // One-sided complex Jacobi. Accumulate column rotations in V.
    constexpr double relativeTolerance = 1e-14;
    const auto numericalZero = weight * relativeTolerance * relativeTolerance;
    bool converged = false;
    for (unsigned sweep = 0; sweep < 64; ++sweep) {
        converged = true;
        for (std::size_t p = 0; p < matrix.cols; ++p) {
            auto a = columnNorm(matrix, p);
            for (std::size_t q = p + 1; q < matrix.cols; ++q) {
                const auto b = columnNorm(matrix, q);
                if (a <= numericalZero || b <= numericalZero) {
                    continue;
                }
                Complex inner{};
                for (std::size_t row = 0; row < matrix.rows; ++row) {
                    inner += std::conj(matrix(row, p)) * matrix(row, q);
                }
                const auto magnitude = std::abs(inner);
                if (magnitude <= relativeTolerance * std::sqrt(a * b)) {
                    continue;
                }
                const auto tau = (b - a) / (2 * magnitude);
                const auto tangent = std::copysign(1.0, tau) /
                                     (std::abs(tau) + std::hypot(1.0, tau));
                const auto cosine = 1 / std::sqrt(1 + tangent * tangent);
                const auto sine = (cosine * tangent / magnitude) * inner;
                rotate(matrix, p, q, cosine, sine);
                rotate(rotations, p, q, cosine, sine);
                a = columnNorm(matrix, p);
                converged = false;
            }
        }
        if (converged) {
            break;
        }
    }
    if (!converged) {
        throw std::runtime_error("MPS singular-value decomposition did not converge");
    }

    std::vector<double> norms(matrix.cols);
    std::vector<std::size_t> order(matrix.cols);
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t col = 0; col < matrix.cols; ++col) {
        norms[col] = columnNorm(matrix, col);
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](auto left, auto right) { return norms[left] > norms[right]; });
    const auto retained = static_cast<std::size_t>(std::count_if(order.begin(), order.end(),
        [&](auto col) { return norms[col] > numericalZero; }));
    Svd result{Matrix(matrix.rows, retained), {}, Matrix(retained, matrix.cols)};
    for (std::size_t col = 0; col < retained; ++col) {
        const auto source = order[col];
        const auto singular = std::sqrt(norms[source]);
        result.singular.push_back(singular);
        for (std::size_t row = 0; row < matrix.rows; ++row) {
            result.left(row, col) = matrix(row, source) / singular;
        }
        for (std::size_t row = 0; row < rotations.rows; ++row) {
            result.right(col, row) = std::conj(rotations(row, source));
        }
    }
    return result;
}

} // namespace qubitica::mps_detail
