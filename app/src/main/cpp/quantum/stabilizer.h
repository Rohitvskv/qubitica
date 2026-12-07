#pragma once

#include "circuit.h"

#include <cstdint>

namespace qubitica {

// Packed Aaronson–Gottesman tableau, representing the all-zero state initially.
class EngineCompute;
class StabilizerState {
public:
    static constexpr std::size_t maxQubits = 4096;

    explicit StabilizerState(std::size_t qubits);

    void apply(const GateOperation& operation);
    bool applyAccelerated(const Circuit& circuit, std::size_t end, EngineCompute& compute);
    bool measure(Qubit qubit, double draw);
    void clear() noexcept;
    std::size_t storageBytes() const noexcept;
    std::size_t randomMeasurements() const noexcept { return randomMeasurements_; }
    std::size_t deterministicMeasurements() const noexcept { return deterministicMeasurements_; }

private:
    struct Row {
        std::vector<std::uint64_t> x;
        std::vector<std::uint64_t> z;
        // Pauli convention: i^phase times all X factors followed by all Z factors.
        unsigned phase = 0;
    };

    static void multiply(Row& left, const Row& right) noexcept;
    static void resetRow(Row& row) noexcept;

    std::size_t qubits_;
    std::vector<Row> rows_;
    std::size_t randomMeasurements_ = 0;
    std::size_t deterministicMeasurements_ = 0;
};

void validateStabilizerGate(const GateOperation& operation, std::size_t qubits);

} // namespace qubitica
