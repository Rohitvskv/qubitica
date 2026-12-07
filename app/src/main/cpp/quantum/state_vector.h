#pragma once

#include "circuit.h"

#include <array>
#include <complex>
#include <utility>

namespace qubitica {
namespace detail { class StateVectorWorkers; }

enum class Damping { Amplitude, Phase };

// Qubit 0 is the least significant bit in an amplitude index.
class StateVector {
public:
    using Amplitude = std::complex<double>;

    static constexpr std::size_t maxQubits = 25;

    explicit StateVector(std::size_t qubits);
    static StateVector fromAmplitudes(std::size_t qubits, std::vector<Amplitude> amplitudes);

    class PreparedGate {
        friend class StateVector;
        friend class VulkanStateVector;
        friend class DensityMatrix;
        enum class Kernel { Identity, SwapPair, DiagonalPair, Pair, Swap, DiagonalQuad, Quad, Complex };
        explicit PreparedGate(std::size_t width) : qubits(width) {}
        std::size_t qubits;
        Kernel kernel = Kernel::Identity;
        std::size_t target = 0;
        std::size_t other = 0;
        std::size_t controls = 0;
        std::array<Amplitude, 16> matrix{};
        std::optional<GateOperation> complex;
    };

    static PreparedGate prepare(const GateOperation& operation, std::size_t qubits);
    static std::optional<PreparedGate> fusePair(const PreparedGate& first, const PreparedGate& second);
    void applyPrepared(const PreparedGate& gate, unsigned threads = 1);
    void applyWithWorkers(const PreparedGate& gate, detail::StateVectorWorkers* workers);
    void apply(const GateOperation& operation);
    void clear() noexcept;
    // Samples and collapses one wire using a caller-provided uniform draw in [0, 1).
    bool measure(Qubit qubit, double draw);
    // Applies one normalized Kraus trajectory using a uniform draw in [0, 1).
    void damp(Qubit qubit, Damping channel, double probability, double draw);
    const std::vector<Amplitude>& amplitudes() const noexcept { return amplitudes_; }
    std::size_t qubits() const noexcept { return qubits_; }
    double probability(std::size_t basisIndex) const;

    // Returns the branch probability. An impossible branch leaves the state unchanged.
    double postselect(const std::vector<std::pair<Qubit, bool>>& outcomes);

private:
    StateVector(std::size_t qubits, std::vector<Amplitude>&& amplitudes) noexcept
        : qubits_(qubits), amplitudes_(std::move(amplitudes)) {}
    friend class DensityMatrix;
    friend class MpsState;
    void applyComplex(const GateOperation& operation);
    void collapse(std::size_t mask, std::size_t selected, double weight);
    void applyRegisterGate(const GateOperation& operation, std::size_t targetMask);
    std::size_t qubits_;
    std::vector<Amplitude> amplitudes_;
};

void validateStateVectorGate(const GateOperation& operation, std::size_t qubits);

// Executes unconditional unitary circuits from the all-zero state.
StateVector simulateStateVector(const Circuit& circuit,
                                std::size_t qubitLimit = StateVector::maxQubits);

} // namespace qubitica
