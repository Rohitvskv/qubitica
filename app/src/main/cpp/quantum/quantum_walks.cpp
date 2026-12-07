#include "quantum_walks.h"

#include <cmath>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

const double pi = std::acos(-1.0);

void append(Circuit& circuit, Gate kind, Qubit target, std::vector<Qubit> controls = {},
            std::vector<double> angles = {}) {
    circuit.instructions.push_back({GateOperation{kind, {target}, std::move(controls),
                                                  std::move(angles)}});
}

void setBits(Circuit& circuit, std::size_t width, std::size_t value) {
    for (Qubit index = 0; index < width; ++index) {
        if ((value >> index) & 1) {
            append(circuit, Gate::X, index);
        }
    }
}

std::size_t bitsFor(std::size_t vertices) {
    std::size_t bits = 1;
    while ((std::size_t{1} << bits) < vertices) {
        ++bits;
    }
    return bits;
}

void increment(Circuit& circuit, Qubit coin, bool reverse) {
    for (std::size_t index = 0; index < coin; ++index) {
        const auto target = reverse ? index : coin - 1 - index;
        std::vector<Qubit> controls{coin};
        for (Qubit wire = 0; wire < target; ++wire) {
            controls.push_back(wire);
        }
        append(circuit, Gate::MCX, target, controls);
    }
}

void evolveEdge(Circuit& circuit, const WeightedEdge& edge, double dt) {
    const auto difference = edge.first ^ edge.second;
    Qubit pivot = 0;
    while (((difference >> pivot) & 1) == 0) {
        ++pivot;
    }
    setBits(circuit, circuit.qubits, edge.first);
    std::vector<Qubit> controls;
    for (Qubit wire = 0; wire < circuit.qubits; ++wire) {
        if (wire == pivot) {
            continue;
        }
        if ((difference >> wire) & 1) {
            append(circuit, Gate::CX, wire, {pivot});
        }
        append(circuit, Gate::X, wire);
        controls.push_back(wire);
    }
    const auto angle = 2 * (edge.weight * dt);
    if (controls.empty()) {
        append(circuit, Gate::Rx, pivot, {}, {angle});
    } else {
        append(circuit, Gate::MCU, pivot, controls, {angle, -pi / 2, pi / 2, 0});
    }
    for (const auto wire : controls) {
        append(circuit, Gate::X, wire);
        if ((difference >> wire) & 1) {
            append(circuit, Gate::CX, wire, {pivot});
        }
    }
    setBits(circuit, circuit.qubits, edge.first);
}

void markPhase(Circuit& circuit, std::size_t marked, double angle) {
    const auto last = circuit.qubits - 1;
    const auto invert = ((std::size_t{1} << circuit.qubits) - 1) ^ marked;
    std::vector<Qubit> controls;
    for (Qubit wire = 0; wire < last; ++wire) {
        controls.push_back(wire);
    }
    setBits(circuit, circuit.qubits, invert);
    append(circuit, controls.empty() ? Gate::P : Gate::MCP, last, controls, {angle});
    setBits(circuit, circuit.qubits, invert);
}

} // namespace

Circuit discreteCycleWalk(std::size_t bits, std::size_t start, std::size_t steps) {
    if (bits == 0 || bits >= StateVector::maxQubits || start >= (std::size_t{1} << bits) ||
        steps > 10000) {
        throw std::invalid_argument("Invalid cycle walk position width, start, or step count");
    }
    Circuit circuit{bits + 1, bits};
    setBits(circuit, bits, start);
    for (std::size_t step = 0; step < steps; ++step) {
        append(circuit, Gate::H, bits);
        increment(circuit, bits, false);
        append(circuit, Gate::X, bits);
        increment(circuit, bits, true);
        append(circuit, Gate::X, bits);
    }
    for (Qubit wire = 0; wire < bits; ++wire) {
        circuit.instructions.push_back({Measurement{wire, wire}});
    }
    return circuit;
}

Circuit continuousGraphWalk(std::size_t vertices, const std::vector<WeightedEdge>& edges,
                             std::size_t start, double time, std::size_t steps) {
    if (vertices < 2 || vertices > 64 || start >= vertices ||
        !std::isfinite(time) || steps == 0 || steps > 10000) {
        throw std::invalid_argument("Invalid graph walk vertices, start, time, or step count");
    }
    const auto interval = time / static_cast<double>(steps);
    for (const auto& edge : edges) {
        if (edge.first >= vertices || edge.second >= vertices || edge.first == edge.second ||
            !std::isfinite(edge.weight) || !std::isfinite(2 * (edge.weight * interval))) {
            throw std::invalid_argument("Invalid graph walk edge or coupling");
        }
    }
    Circuit circuit{bitsFor(vertices), 0};
    setBits(circuit, circuit.qubits, start);
    for (std::size_t step = 0; step < steps; ++step) {
        for (const auto& edge : edges) {
            evolveEdge(circuit, edge, interval);
        }
    }
    return circuit;
}

Circuit completeGraphWalkSearch(std::size_t bits, std::size_t marked, std::size_t steps) {
    if (bits == 0 || bits > 4 || marked >= (std::size_t{1} << bits) || steps == 0 || steps > 10000) {
        throw std::invalid_argument("Invalid complete graph search parameters");
    }
    const auto vertices = std::size_t{1} << bits;
    const auto time = pi * std::sqrt(static_cast<double>(vertices)) / 2;
    const auto fraction = time / static_cast<double>(steps);
    Circuit circuit{bits, 0};
    for (Qubit wire = 0; wire < bits; ++wire) {
        append(circuit, Gate::H, wire);
    }
    for (std::size_t step = 0; step < steps; ++step) {
        markPhase(circuit, marked, fraction / 2);
        for (std::size_t first = 0; first < vertices; ++first) {
            for (std::size_t second = first + 1; second < vertices; ++second) {
                evolveEdge(circuit, {first, second, -1.0 / vertices}, fraction);
            }
        }
        markPhase(circuit, marked, fraction / 2);
    }
    return circuit;
}

} // namespace qubitica::algorithms
