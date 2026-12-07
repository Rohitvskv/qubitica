#pragma once

namespace qubitica {

// Independent single-qubit channels, applied in the listed order after a
// circuit gate on each of its target and control wires.
struct NoiseModel {
    double bitFlip = 0;
    double phaseFlip = 0;
    double depolarizing = 0;
    double amplitudeDamping = 0;
    double phaseDamping = 0;

    // Flip probabilities for the recorded bit, conditioned on the physical result.
    double readoutZeroToOne = 0;
    double readoutOneToZero = 0;

    void validate() const;
    bool hasGateNoise() const noexcept;
    bool hasReadoutNoise() const noexcept;
    double readoutFlipProbability(bool physicalOutcome) const noexcept;
};

} // namespace qubitica
