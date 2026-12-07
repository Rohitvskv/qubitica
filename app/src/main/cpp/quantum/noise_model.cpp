#include "noise_model.h"

#include <initializer_list>
#include <stdexcept>

namespace qubitica {

void NoiseModel::validate() const {
    for (const auto probability : {bitFlip, phaseFlip, depolarizing, amplitudeDamping,
                                   phaseDamping, readoutZeroToOne, readoutOneToZero}) {
        if (!(probability >= 0 && probability <= 1)) {
            throw std::invalid_argument("Noise probabilities must be finite and in [0, 1]");
        }
    }
}

bool NoiseModel::hasGateNoise() const noexcept {
    return bitFlip > 0 || phaseFlip > 0 || depolarizing > 0 ||
           amplitudeDamping > 0 || phaseDamping > 0;
}

bool NoiseModel::hasReadoutNoise() const noexcept {
    return readoutZeroToOne > 0 || readoutOneToZero > 0;
}

double NoiseModel::readoutFlipProbability(bool physicalOutcome) const noexcept {
    return physicalOutcome ? readoutOneToZero : readoutZeroToOne;
}

} // namespace qubitica
