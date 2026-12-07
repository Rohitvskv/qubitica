#pragma once

#include "state_vector.h"

#include <string_view>

namespace qubitica {

struct MpsOptions {
    std::size_t maxBondDimension = 64;
    // Discard a tail of squared Schmidt values up to this fraction per split.
    // The bond cap may require additional truncation.
    double truncationThreshold = 0;
};

struct MpsStatistics {
    std::size_t peakBondDimension = 1;
    // Sum of local discarded fractions; this is not a global error bound.
    double discardedWeight = 0;
};

class EngineCompute;
class MpsState {
public:
    using Amplitude = StateVector::Amplitude;

    static constexpr std::size_t maxQubits = 256;
    static constexpr std::size_t maxBondDimension = 128;

    explicit MpsState(std::size_t qubits, const MpsOptions& options = {});

    void apply(const GateOperation& operation, EngineCompute* compute = nullptr);
    void clear();
    bool measure(Qubit qubit, double draw);
    void damp(Qubit qubit, Damping channel, double probability, double draw);

    // Basis labels use the same most-significant-bit-first order as shot counts.
    Amplitude amplitude(std::string_view basis) const;
    std::size_t storageBytes() const noexcept;
    const MpsStatistics& statistics() const noexcept { return statistics_; }

private:
    struct Tensor {
        std::size_t left = 1;
        std::size_t right = 1;
        std::vector<Amplitude> entries{1, 0};

        Tensor() = default;
        Tensor(std::size_t left, std::size_t right)
            : left(left), right(right), entries(2 * left * right) {}

        Amplitude& at(std::size_t l, std::size_t bit, std::size_t r);
        const Amplitude& at(std::size_t l, std::size_t bit, std::size_t r) const;
    };

    static std::vector<Amplitude> localMatrix(const GateOperation& gate, std::size_t width);
    void moveCenter(Qubit qubit);
    void applyBlock(Qubit first, std::size_t width, const std::vector<Amplitude>& unitary, EngineCompute* compute = nullptr);
    void applyLocal(Qubit qubit, const std::vector<Amplitude>& unitary, EngineCompute* compute = nullptr);
    std::pair<double, double> localWeights(Qubit qubit) const;

    MpsOptions options_;
    MpsStatistics statistics_;
    std::vector<Tensor> sites_;
    Qubit center_ = 0;
};

void validateMpsGate(const GateOperation& gate, std::size_t qubits);

} // namespace qubitica
