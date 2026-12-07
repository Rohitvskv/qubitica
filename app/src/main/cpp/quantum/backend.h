#pragma once

#include "circuit.h"

#include <string>

namespace qubitica {

enum class SimulationBackend { StateVector, Stabilizer, DensityMatrix, Mps };

// An empty rejection string means the operation is supported. Check with actual
// parameters and operands because compatibility can depend on both.
struct GateCompatibility {
    bool supported;
    std::string rejection;
};

std::size_t backendQubitLimit(SimulationBackend backend);
void validateBackendGate(SimulationBackend backend, const GateOperation& gate, std::size_t qubits);
GateCompatibility gateCompatibility(SimulationBackend backend, const GateOperation& gate,
                                    std::size_t qubits);

} // namespace qubitica
