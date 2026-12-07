#pragma once

#include "noise_model.h"
#include "state_vector.h"

namespace qubitica {

class EngineCompute;
class DensityMatrix {
public:
    using Element = std::complex<double>;

    // 11 qubits occupy 64 MiB of matrix entries.
    static constexpr std::size_t maxQubits = 11;

    explicit DensityMatrix(std::size_t qubits);
    static DensityMatrix fromPureState(const StateVector& state);
    static DensityMatrix reducedPureState(const StateVector& state, const std::vector<Qubit>& retained);

    void apply(const GateOperation& operation, const NoiseModel& noise = {}, EngineCompute* compute = nullptr);
    std::size_t applyUnitaryBatch(const Circuit& circuit, std::size_t first, std::size_t end,
                                  unsigned maxGates, EngineCompute& compute);
    void applyNoise(Qubit qubit, const NoiseModel& noise);
    void reset(Qubit qubit);
    void clear() noexcept;
    bool measure(Qubit qubit, double draw);
    // Returns probability of the selected branch and leaves impossible branches unchanged.
    double postselect(Qubit qubit, bool outcome);

    std::size_t qubits() const noexcept { return qubits_; }
    std::size_t dimension() const noexcept { return dimension_; }
    const std::vector<Element>& elements() const noexcept { return matrix_; }
    Element element(std::size_t row, std::size_t column) const;
    double probability(std::size_t basis) const;

    // The first retained wire becomes the least significant output wire.
    DensityMatrix reduced(const std::vector<Qubit>& retained) const;

private:
    bool applyAccelerated(const StateVector::PreparedGate& prepared, EngineCompute& compute);
    bool applyPreparedBatch(const StateVector::PreparedGate* gates, std::size_t size, EngineCompute& compute);
    void applyChannels(Qubit qubit, const NoiseModel& noise);
    void collapse(std::size_t mask, bool outcome, double weight);

    std::size_t qubits_;
    std::size_t dimension_;
    std::vector<Element> matrix_;
};

// Evolves an unconditional circuit from |0><0| through gates and resets.
// Readout is handled by runShots and does not change the density matrix.
DensityMatrix simulateDensityMatrix(const Circuit& circuit, const NoiseModel& noise = {},
                                    std::size_t qubitLimit = DensityMatrix::maxQubits);

} // namespace qubitica
