#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace qubitica::mps_detail {

using Complex = std::complex<double>;

struct Matrix {
    std::size_t rows;
    std::size_t cols;
    std::vector<Complex> entries;

    Matrix(std::size_t rows, std::size_t cols)
        : rows(rows), cols(cols), entries(rows * cols) {}

    Complex& operator()(std::size_t row, std::size_t col) { return entries[row * cols + col]; }
    const Complex& operator()(std::size_t row, std::size_t col) const {
        return entries[row * cols + col];
    }
};

struct Svd {
    Matrix left;
    std::vector<double> singular;
    Matrix right; // V†
};

Svd decompose(Matrix matrix);

} // namespace qubitica::mps_detail
