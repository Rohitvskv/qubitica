#pragma once

#include <cstddef>
#include <cstdint>

namespace qubitica::algorithms {

// Estimate log(x + y sqrt(d)) for the fundamental positive Pell solution.
// A missing Fourier peak is reported as a runtime error.
double hallgrenRegulator(std::uint64_t radicand, std::size_t inputBits,
                         std::size_t shots, std::uint64_t seed);

} // namespace qubitica::algorithms