#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace qubitica {

enum class FockGate {
    BeamSplitter, Displacement, Rotation, Squeezing, TwoModeSqueezing,
    ControlledZ, Sum, CubicPhase, Kerr, Parity, PhotonAddition, PhotonSubtraction
};

struct FockOperation {
    FockGate gate;
    std::vector<std::size_t> modes;
    double strength = 0;
    double phase = 0;
};

// Finite Fock basis, with mode 0 as the least significant digit.
// The cutoff is the number of retained number states per mode.
class FockState {
public:
    using Amplitude = std::complex<double>;

    FockState(std::size_t modes, std::size_t cutoff);
    void prepareNumberState(const std::vector<std::size_t>& occupations);

    // Returns 1 for unitary gates. For ladder operations returns the squared
    // norm before renormalization, or 0 when the conditional state is impossible.
    double apply(const FockOperation& operation);
    const std::vector<Amplitude>& amplitudes() const noexcept { return amplitudes_; }

private:
    std::size_t cutoff_;
    std::vector<std::size_t> strides_;
    std::vector<Amplitude> amplitudes_;
};

} // namespace qubitica
