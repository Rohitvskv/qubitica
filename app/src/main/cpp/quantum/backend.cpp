#include "backend.h"

#include "density_matrix.h"
#include "mps.h"
#include "stabilizer.h"

#include <stdexcept>

namespace qubitica {

std::size_t backendQubitLimit(SimulationBackend backend) {
    switch (backend) {
        case SimulationBackend::StateVector: return StateVector::maxQubits;
        case SimulationBackend::Stabilizer: return StabilizerState::maxQubits;
        case SimulationBackend::DensityMatrix: return DensityMatrix::maxQubits;
        case SimulationBackend::Mps: return MpsState::maxQubits;
    }
    throw std::invalid_argument("Unknown simulation backend");
}

void validateBackendGate(SimulationBackend backend, const GateOperation& gate, std::size_t qubits) {
    if (qubits == 0 || qubits > backendQubitLimit(backend)) {
        throw std::invalid_argument("Circuit exceeds the selected backend's qubit range");
    }
    switch (backend) {
        case SimulationBackend::StateVector: case SimulationBackend::DensityMatrix:
            validateStateVectorGate(gate, qubits);
            return;
        case SimulationBackend::Stabilizer:
            validateStabilizerGate(gate, qubits);
            return;
        case SimulationBackend::Mps:
            validateMpsGate(gate, qubits);
            return;
    }
}

GateCompatibility gateCompatibility(SimulationBackend backend, const GateOperation& gate,
                                    std::size_t qubits) {
    try {
        validateBackendGate(backend, gate, qubits);
        return {true, {}};
    } catch (const std::invalid_argument& error) {
        return {false, error.what()};
    } catch (const std::out_of_range& error) {
        return {false, error.what()};
    }
}

} // namespace qubitica
