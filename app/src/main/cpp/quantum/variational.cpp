#include "variational.h"
#include "shot_engine.h"
#include "spectral.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

constexpr std::size_t maxVariationalQubits = 10;

void validateWidth(std::size_t qubits) {
    if (qubits == 0 || qubits > maxVariationalQubits) {
        throw std::invalid_argument("Variational circuits support one to ten qubits");
    }
}

void append(Circuit& circuit, Gate gate, std::vector<Qubit> targets,
            std::vector<Qubit> controls = {}, std::vector<double> angles = {}) {
    circuit.instructions.push_back({GateOperation{gate, std::move(targets),
                                                   std::move(controls), std::move(angles)}});
}

void requireFinite(const std::vector<double>& values) {
    if (!std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); })) {
        throw std::invalid_argument("Parameters must be finite");
    }
}

template<typename Evaluate>
std::pair<std::vector<double>, double> optimize(std::vector<double> parameters, std::size_t sweeps,
                                                const Evaluate& evaluate) {
    requireFinite(parameters);
    if (parameters.empty() || sweeps == 0 || sweeps > 1000) {
        throw std::invalid_argument("Invalid optimizer parameters or sweep count");
    }
    auto best = evaluate(parameters);
    double step = std::acos(-1.0) / 4;
    for (std::size_t sweep = 0; sweep < sweeps && step > 1e-7; ++sweep) {
        bool improved = false;
        for (auto& value : parameters) {
            const auto old = value;
            auto choice = old;
            for (const double direction : {-1.0, 1.0}) {
                value = old + direction * step;
                const auto result = evaluate(parameters);
                if (result < best) {
                    best = result;
                    choice = value;
                    improved = true;
                }
            }
            value = choice;
        }
        if (!improved) {
            step /= 2;
        }
    }
    return {std::move(parameters), best};
}

StateVector::Amplitude overlap(const StateVector& first, const StateVector& second) {
    if (first.qubits() != second.qubits()) {
        throw std::invalid_argument("Quantum states must use equal register widths");
    }
    StateVector::Amplitude inner{};
    for (std::size_t index = 0; index < first.amplitudes().size(); ++index) {
        inner += std::conj(first.amplitudes()[index]) * second.amplitudes()[index];
    }
    return inner;
}

void phaseBasis(Circuit& circuit, std::size_t basis, double angle) {
    if (angle == 0) {
        return;
    }
    std::vector<Qubit> zero;
    std::vector<Qubit> controls;
    for (Qubit wire = 0; wire < circuit.qubits; ++wire) {
        if (((basis >> wire) & 1) == 0) {
            zero.push_back(wire);
            append(circuit, Gate::X, {wire});
        }
        if (wire != 0) {
            controls.push_back(wire);
        }
    }
    const auto kind = controls.empty() ? Gate::P : Gate::MCP;
    append(circuit, kind, {0}, std::move(controls), {angle});
    for (const auto wire : zero) {
        append(circuit, Gate::X, {wire});
    }
}

Circuit qaoaCircuit(std::size_t qubits, const std::vector<double>& cost,
                    const std::vector<double>& parameters) {
    if (parameters.size() % 2 != 0) {
        throw std::invalid_argument("QAOA expects gamma and beta pairs");
    }
    Circuit circuit{qubits, 0};
    for (Qubit wire = 0; wire < qubits; ++wire) {
        append(circuit, Gate::H, {wire});
    }
    for (std::size_t layer = 0; layer < parameters.size(); layer += 2) {
        for (std::size_t basis = 0; basis < cost.size(); ++basis) {
            phaseBasis(circuit, basis, -parameters[layer] * (cost[basis] - cost.front()));
        }
        for (Qubit wire = 0; wire < qubits; ++wire) {
            append(circuit, Gate::Rx, {wire}, {}, {2 * parameters[layer + 1]});
        }
    }
    return circuit;
}

} // namespace

Circuit rotationAnsatz(std::size_t qubits, const std::vector<double>& parameters) {
    validateWidth(qubits);
    requireFinite(parameters);
    if (parameters.empty() || parameters.size() % (2 * qubits) != 0) {
        throw std::invalid_argument("Each variational layer requires Ry and Rz angles for each wire");
    }
    Circuit circuit{qubits, 0};
    for (std::size_t start = 0; start < parameters.size(); start += 2 * qubits) {
        for (Qubit wire = 0; wire < qubits; ++wire) {
            append(circuit, Gate::Ry, {wire}, {}, {parameters[start + 2 * wire]});
            append(circuit, Gate::Rz, {wire}, {}, {parameters[start + 2 * wire + 1]});
        }
        for (Qubit wire = 1; wire < qubits; ++wire) {
            append(circuit, Gate::CX, {wire}, {wire - 1});
        }
    }
    return circuit;
}

double pauliEnergy(const StateVector& state, const std::vector<HamiltonianTerm>& terms) {
    double energy = 0;
    for (const auto& term : terms) {
        if (!std::isfinite(term.coefficient)) {
            throw std::invalid_argument("Invalid Hamiltonian coefficient");
        }
        if (term.operators.empty()) {
            energy += term.coefficient;
        } else {
            auto evolved = state;
            applyStabilizer(evolved, term.operators);
            energy += term.coefficient * overlap(state, evolved).real();
        }
    }
    return energy;
}

VariationalResult vqe(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                      const std::vector<double>& initial, std::size_t sweeps) {
    const auto evaluate = [&](const auto& parameters) {
        return pauliEnergy(simulateStateVector(rotationAnsatz(qubits, parameters)), terms);
    };
    auto [parameters, energy] = optimize(initial, sweeps, evaluate);
    auto circuit = rotationAnsatz(qubits, parameters);
    return {std::move(circuit), std::move(parameters), energy};
}

VariationalResult singleExcitationVqe(const std::vector<HamiltonianTerm>& terms,
                                      double initial, std::size_t sweeps) {
    const auto ansatz = [](const auto& parameters) {
        Circuit circuit{2, 0};
        append(circuit, Gate::X, {0});
        append(circuit, Gate::Givens, {0, 1}, {}, {parameters.front()});
        return circuit;
    };
    auto [parameters, energy] = optimize({initial}, sweeps, [&](const auto& angles) {
        return pauliEnergy(simulateStateVector(ansatz(angles)), terms);
    });
    auto circuit = ansatz(parameters);
    return {std::move(circuit), std::move(parameters), energy};
}

VariationalResult deflatedVqe(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                              const Circuit& previous, double penalty,
                              const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    if (previous.qubits != qubits || !std::isfinite(penalty) || penalty <= 0) {
        throw std::invalid_argument("Deflation requires an equal-width state and positive penalty");
    }
    const auto known = simulateStateVector(previous);
    auto [parameters, ignored] = optimize(initial, sweeps, [&](const auto& angles) {
        const auto state = simulateStateVector(rotationAnsatz(qubits, angles));
        return pauliEnergy(state, terms) + penalty * std::norm(overlap(known, state));
    });
    auto circuit = rotationAnsatz(qubits, parameters);
    const auto energy = pauliEnergy(simulateStateVector(circuit), terms);
    return {std::move(circuit), std::move(parameters), energy};
}

AdaptiveVqeResult adaptiveVqe(const Circuit& reference, const std::vector<HamiltonianTerm>& terms,
    const std::vector<std::vector<PauliTerm>>& pool, std::size_t layers, double tolerance) {
    validateWidth(reference.qubits);
    if (pool.empty() || layers == 0 || layers > 32 || !(tolerance > 0) || !std::isfinite(tolerance)) {
        throw std::invalid_argument("Invalid ADAPT-VQE pool, layer count, or tolerance");
    }
    auto energy = pauliEnergy(simulateStateVector(reference), terms);
    const auto pi = std::acos(-1.0);
    std::vector<std::size_t> chosen;
    std::vector<double> parameters;
    const auto evolve = [&](Circuit& circuit, std::size_t index, double angle) {
        const auto next = hamiltonianEvolution(circuit.qubits, {{1, pool[index]}}, angle / 2, 1,
                                               ProductFormula::First);
        circuit.instructions.insert(circuit.instructions.end(), next.instructions.begin(),
                                    next.instructions.end());
    };
    const auto ansatz = [&](const std::vector<double>& values) {
        auto circuit = reference;
        for (std::size_t i = 0; i < values.size(); ++i) {
            evolve(circuit, chosen[i], values[i]);
        }
        return circuit;
    };
    for (std::size_t layer = 0; layer < layers; ++layer) {
        auto previous = ansatz(parameters);
        double norm = 0;
        double largest = 0;
        std::size_t best = 0;
        for (std::size_t index = 0; index < pool.size(); ++index) {
            auto forward = previous, backward = previous;
            evolve(forward, index, pi / 2);
            evolve(backward, index, -pi / 2);
            const auto slope = (pauliEnergy(simulateStateVector(forward), terms) -
                                pauliEnergy(simulateStateVector(backward), terms)) / 2;
            norm = std::hypot(norm, slope);
            if (std::abs(slope) > largest) {
                largest = std::abs(slope);
                best = index;
            }
        }
        if (norm < tolerance) {
            break;
        }
        chosen.push_back(best);
        parameters.push_back(0);
        auto updated = optimize(parameters, 48, [&](const auto& values) {
            return pauliEnergy(simulateStateVector(ansatz(values)), terms);
        });
        parameters = std::move(updated.first);
        energy = updated.second;
    }
    auto circuit = ansatz(parameters);
    return {{std::move(circuit), std::move(parameters), energy}, std::move(chosen)};
}

std::pair<double, double> quantumSubspace(const StateVector& reference,
    const std::vector<HamiltonianTerm>& hamiltonian, const std::vector<PauliTerm>& excitation) {
    validateWidth(reference.qubits());
    auto alternative = reference;
    applyStabilizer(alternative, excitation);
    auto orthogonal = alternative.amplitudes();
    const auto projection = overlap(reference, alternative);
    double weight = 0;
    for (std::size_t i = 0; i < orthogonal.size(); ++i) {
        orthogonal[i] -= projection * reference.amplitudes()[i];
        weight += std::norm(orthogonal[i]);
    }
    if (weight < 1e-20) {
        throw std::invalid_argument("Subspace excitation is linearly dependent on the reference");
    }
    const auto norm = std::sqrt(weight);
    for (auto& value : orthogonal) {
        value /= norm;
    }
    const auto second = StateVector::fromAmplitudes(reference.qubits(), std::move(orthogonal));
    const auto a = pauliEnergy(reference, hamiltonian);
    const auto d = pauliEnergy(second, hamiltonian);
    StateVector::Amplitude b{};
    for (const auto& term : hamiltonian) {
        if (!term.operators.empty()) {
            auto applied = second;
            applyStabilizer(applied, term.operators);
            b += term.coefficient * overlap(reference, applied);
        }
    }
    const auto midpoint = a / 2 + d / 2;
    const auto radius = std::hypot(a / 2 - d / 2, std::abs(b));
    return {midpoint - radius, midpoint + radius};
}

VariationalResult qaoa(std::size_t qubits, const std::vector<double>& cost,
                       const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    requireFinite(cost);
    if (cost.size() != (std::size_t{1} << qubits)) {
        throw std::invalid_argument("QAOA needs one cost per basis assignment");
    }
    auto [parameters, objective] = optimize(initial, sweeps, [&](const auto& angles) {
        const auto state = simulateStateVector(qaoaCircuit(qubits, cost, angles));
        double expected = 0;
        for (std::size_t basis = 0; basis < cost.size(); ++basis) {
            expected += cost[basis] * state.probability(basis);
        }
        return -expected;
    });
    auto circuit = qaoaCircuit(qubits, cost, parameters);
    return {std::move(circuit), std::move(parameters), -objective};
}

VariationalResult maxCut(std::size_t qubits, const std::vector<WeightedEdge>& edges,
                         const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    for (const auto& edge : edges) {
        if (edge.first >= qubits || edge.second >= qubits || edge.first == edge.second ||
            !std::isfinite(edge.weight)) {
            throw std::invalid_argument("Invalid weighted edge");
        }
    }
    std::vector<double> cost(std::size_t{1} << qubits);
    for (std::size_t basis = 0; basis < cost.size(); ++basis) {
        for (const auto& edge : edges) {
            if (((basis >> edge.first) ^ (basis >> edge.second)) & 1) {
                cost[basis] += edge.weight;
            }
        }
    }
    return qaoa(qubits, cost, initial, sweeps);
}

VariationalResult maxSat(std::size_t qubits, const std::vector<Clause>& clauses,
                         const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    for (const auto& clause : clauses) {
        for (const auto& literal : clause) {
            if (literal.wire >= qubits) {
                throw std::invalid_argument("SAT variable is outside the register");
            }
        }
    }
    std::vector<double> cost(std::size_t{1} << qubits);
    for (std::size_t basis = 0; basis < cost.size(); ++basis) {
        for (const auto& clause : clauses) {
            cost[basis] += std::any_of(clause.begin(), clause.end(), [&](const auto& lit) {
                return (((basis >> lit.wire) & 1) != 0) == lit.positive;
            });
        }
    }
    return qaoa(qubits, cost, initial, sweeps);
}

Circuit adiabaticOptimization(std::size_t qubits, const std::vector<HamiltonianTerm>& problem,
                              double duration, std::size_t slices) {
    validateWidth(qubits);
    if (!(duration >= 0) || !std::isfinite(duration) || slices == 0 || slices > 10000) {
        throw std::invalid_argument("Invalid adiabatic duration or slice count");
    }
    Circuit circuit{qubits, 0};
    for (Qubit wire = 0; wire < qubits; ++wire) {
        append(circuit, Gate::H, {wire});
    }
    for (std::size_t slice = 0; slice < slices; ++slice) {
        const auto fraction = (static_cast<double>(slice) + 0.5) / slices;
        std::vector<HamiltonianTerm> mixed;
        for (Qubit wire = 0; wire < qubits; ++wire) {
            mixed.push_back({fraction - 1, {{wire, Pauli::X}}});
        }
        for (const auto& term : problem) {
            mixed.push_back({fraction * term.coefficient, term.operators});
        }
        const auto step = hamiltonianEvolution(qubits, mixed, duration / slices, 1);
        circuit.instructions.insert(circuit.instructions.end(), step.instructions.begin(),
                                    step.instructions.end());
    }
    return circuit;
}

VariationalResult alternatingFixedWeight(std::size_t qubits, std::size_t weight,
    const std::vector<double>& cost, const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    requireFinite(cost);
    if (weight > qubits || cost.size() != (std::size_t{1} << qubits) || initial.size() % 2 != 0) {
        throw std::invalid_argument("Invalid alternating-operator constraints or input sizes");
    }
    const auto ansatz = [&](const std::vector<double>& angles) {
        Circuit circuit{qubits, 0};
        const auto first = (std::size_t{1} << weight) - 1;
        for (Qubit wire = 0; wire < weight; ++wire) {
            append(circuit, Gate::X, {wire});
        }
        for (std::size_t layer = 0; layer < angles.size(); layer += 2) {
            for (std::size_t basis = 0; basis < cost.size(); ++basis) {
                auto word = basis;
                std::size_t ones = 0;
                while (word != 0) {
                    word &= word - 1;
                    ++ones;
                }
                if (ones == weight) {
                    phaseBasis(circuit, basis, -angles[layer] * (cost[basis] - cost[first]));
                }
            }
            for (Qubit wire = 1; wire < qubits; ++wire) {
                append(circuit, Gate::RXX, {wire - 1, wire}, {}, {angles[layer + 1]});
                append(circuit, Gate::RYY, {wire - 1, wire}, {}, {angles[layer + 1]});
            }
        }
        return circuit;
    };
    auto [params, result] = optimize(initial, sweeps, [&](const auto& angles) {
        const auto state = simulateStateVector(ansatz(angles));
        double objective = 0;
        for (std::size_t basis = 0; basis < cost.size(); ++basis) {
            objective -= state.probability(basis) * cost[basis];
        }
        return objective;
    });
    auto circuit = ansatz(params);
    return {std::move(circuit), std::move(params), -result};
}

Circuit featureMap(const Features& features) {
    validateWidth(features.size());
    requireFinite(features);
    Circuit circuit{features.size(), 0};
    for (Qubit wire = 0; wire < features.size(); ++wire) {
        append(circuit, Gate::Ry, {wire}, {}, {features[wire]});
        if (wire > 0) {
            append(circuit, Gate::CP, {wire}, {wire - 1}, {features[wire] - features[wire - 1]});
        }
    }
    return circuit;
}

double fidelityKernel(const Features& left, const Features& right) {
    return std::norm(overlap(simulateStateVector(featureMap(left)),
                             simulateStateVector(featureMap(right))));
}

std::vector<std::vector<double>> kernelMatrix(const std::vector<Features>& examples) {
    std::vector<StateVector> states;
    for (const auto& features : examples) {
        states.push_back(simulateStateVector(featureMap(features)));
    }
    std::vector<std::vector<double>> matrix(examples.size(), std::vector<double>(examples.size()));
    for (std::size_t row = 0; row < examples.size(); ++row) {
        for (std::size_t col = 0; col <= row; ++col) {
            matrix[row][col] = matrix[col][row] = std::norm(overlap(states[row], states[col]));
        }
    }
    return matrix;
}

std::size_t quantumNearestNeighbor(const std::vector<Features>& examples, const Features& query) {
    if (examples.empty()) {
        throw std::invalid_argument("Nearest neighbor requires training examples");
    }
    const auto reference = simulateStateVector(featureMap(query));
    std::size_t best = 0;
    double similarity = -1;
    for (std::size_t i = 0; i < examples.size(); ++i) {
        const auto score = std::norm(overlap(reference, simulateStateVector(featureMap(examples[i]))));
        if (score > similarity) {
            similarity = score;
            best = i;
        }
    }
    return best;
}

std::vector<std::size_t> kernelKMeans(const std::vector<Features>& examples, std::size_t clusters,
                                     std::size_t iterations) {
    if (clusters == 0 || clusters > examples.size() || iterations == 0) {
        throw std::invalid_argument("Invalid quantum kernel k-means dimensions or iteration count");
    }
    const auto matrix = kernelMatrix(examples);
    std::vector<std::vector<std::size_t>> groups(clusters);
    groups[0].push_back(0);
    for (std::size_t group = 1; group < clusters; ++group) {
        std::size_t best = 0;
        double nearest = std::numeric_limits<double>::infinity();
        for (std::size_t index = 0; index < examples.size(); ++index) {
            double largest = -1;
            for (std::size_t old = 0; old < group; ++old) {
                largest = std::max(largest, matrix[index][groups[old].front()]);
            }
            if (largest < nearest) {
                nearest = largest;
                best = index;
            }
        }
        groups[group].push_back(best);
    }
    std::vector<std::size_t> assigned(examples.size(), clusters);
    for (std::size_t step = 0; step < iterations; ++step) {
        std::vector<double> centroidNorm(clusters);
        for (std::size_t group = 0; group < clusters; ++group) {
            for (const auto a : groups[group]) {
                for (const auto b : groups[group]) {
                    centroidNorm[group] += matrix[a][b];
                }
            }
            if (!groups[group].empty()) {
                const auto size = static_cast<double>(groups[group].size());
                centroidNorm[group] /= size * size;
            }
        }
        auto next = assigned;
        for (std::size_t index = 0; index < examples.size(); ++index) {
            double closest = std::numeric_limits<double>::infinity();
            for (std::size_t group = 0; group < clusters; ++group) {
                if (groups[group].empty()) {
                    continue;
                }
                double sum = 0;
                for (const auto member : groups[group]) {
                    sum += matrix[index][member];
                }
                const auto distance = centroidNorm[group] - 2 * sum / groups[group].size();
                if (distance < closest) {
                    closest = distance;
                    next[index] = group;
                }
            }
        }
        if (next == assigned) {
            break;
        }
        assigned = std::move(next);
        groups.assign(clusters, {});
        for (std::size_t index = 0; index < assigned.size(); ++index) {
            groups[assigned[index]].push_back(index);
        }
    }
    return assigned;
}

Circuit quantumNeuralNetwork(const Features& inputs, const std::vector<double>& weights) {
    auto circuit = featureMap(inputs);
    const auto ansatz = rotationAnsatz(inputs.size(), weights);
    circuit.instructions.insert(circuit.instructions.end(), ansatz.instructions.begin(),
                                ansatz.instructions.end());
    return circuit;
}

VariationalResult trainBinaryClassifier(const std::vector<Features>& inputs,
                                       const std::vector<bool>& labels,
                                       const std::vector<double>& initial, std::size_t sweeps) {
    if (inputs.empty() || inputs.size() != labels.size()) {
        throw std::invalid_argument("Classifier requires matching training inputs and labels");
    }
    const std::vector<HamiltonianTerm> z{{1, {{0, Pauli::Z}}}};
    auto [weights, loss] = optimize(initial, sweeps, [&](const auto& parameters) {
        double error = 0;
        for (std::size_t index = 0; index < inputs.size(); ++index) {
            if (inputs[index].size() != inputs.front().size()) {
                throw std::invalid_argument("Classifier input vectors must use the same width");
            }
            const auto state = simulateStateVector(quantumNeuralNetwork(inputs[index], parameters));
            const auto mismatch = (1 - pauliEnergy(state, z)) / 2 - static_cast<double>(labels[index]);
            error += mismatch * mismatch;
        }
        return error / inputs.size();
    });
    auto circuit = quantumNeuralNetwork(inputs.front(), weights);
    return {std::move(circuit), std::move(weights), loss};
}

double QuantumSvm::decision(const Features& query) const {
    if (support.size() != weights.size()) {
        throw std::invalid_argument("Invalid quantum SVM model");
    }
    const auto state = simulateStateVector(featureMap(query));
    auto score = bias;
    for (std::size_t index = 0; index < support.size(); ++index) {
        score += weights[index] * std::norm(overlap(state, simulateStateVector(featureMap(support[index]))));
    }
    return score;
}

QuantumSvm trainQuantumSvm(const std::vector<Features>& examples,
                           const std::vector<bool>& labels, double penalty, std::size_t iterations) {
    const auto size = examples.size();
    const auto positive = static_cast<std::size_t>(std::count(labels.begin(), labels.end(), true));
    if (size < 2 || size > 64 || labels.size() != size || positive == 0 || positive == size ||
        !(penalty > 0) || !std::isfinite(penalty) || iterations == 0 || iterations > 10000) {
        throw std::invalid_argument("Invalid quantum SVM training settings");
    }
    const auto kernel = kernelMatrix(examples);
    std::vector<double> sign, alpha(size), gradient(size, 1);
    for (const auto label : labels) {
        sign.push_back(label ? 1 : -1);
    }

    // Optimize the dual with paired updates preserving sum(y_i * alpha_i) = 0.
    for (std::size_t step = 0; step < iterations; ++step) {
        double gain = 0;
        double move = 0;
        std::size_t first = 0, second = 0;
        for (std::size_t i = 0; i < size; ++i) {
            for (std::size_t j = i + 1; j < size; ++j) {
                const auto same = labels[i] == labels[j];
                const auto low = std::max(-alpha[i], same ? alpha[j] - penalty : -alpha[j]);
                const auto high = std::min(penalty - alpha[i], same ? alpha[j] : penalty - alpha[j]);
                if (high <= low) {
                    continue;
                }
                const auto slope = gradient[i] - sign[i] * sign[j] * gradient[j];
                const auto curve = std::max(0.0, kernel[i][i] + kernel[j][j] - 2 * kernel[i][j]);
                const auto delta = curve > 1e-15 ? std::clamp(slope / curve, low, high)
                                                 : (slope >= 0 ? high : low);
                const auto improvement = slope * delta - curve * delta * delta / 2;
                if (improvement > gain) {
                    gain = improvement;
                    move = delta;
                    first = i;
                    second = j;
                }
            }
        }
        if (gain <= 1e-14) {
            break;
        }
        alpha[first] = std::clamp(alpha[first] + move, 0.0, penalty);
        alpha[second] = std::clamp(alpha[second] - sign[first] * sign[second] * move, 0.0, penalty);
        for (std::size_t k = 0; k < size; ++k) {
            gradient[k] -= sign[k] * sign[first] * move * (kernel[k][first] - kernel[k][second]);
        }
    }

    QuantumSvm model{{}, {}, 0};
    auto lower = -std::numeric_limits<double>::infinity();
    auto upper = std::numeric_limits<double>::infinity();
    std::size_t interior = 0;
    const auto tolerance = std::min(1e-8, penalty / 16);
    for (std::size_t index = 0; index < size; ++index) {
        const auto bound = sign[index] * gradient[index];
        const bool atZero = alpha[index] <= tolerance;
        const bool atCap = alpha[index] >= penalty - tolerance;
        if (!atZero) {
            model.support.push_back(examples[index]);
            model.weights.push_back(sign[index] * alpha[index]);
        }
        if (!atZero && !atCap) {
            model.bias += bound;
            ++interior;
        } else if (labels[index] == atZero) {
            lower = std::max(lower, bound);
        } else {
            upper = std::min(upper, bound);
        }
    }
    if (interior != 0) {
        model.bias /= interior;
    } else if (std::isfinite(lower) && std::isfinite(upper)) {
        model.bias = (lower + upper) / 2;
    } else if (std::isfinite(lower) || std::isfinite(upper)) {
        model.bias = std::isfinite(lower) ? lower : upper;
    }
    return model;
}

VariationalResult trainBornMachine(std::size_t qubits, const std::vector<double>& target,
    const std::vector<double>& initial, std::size_t sweeps) {
    validateWidth(qubits);
    if (target.size() != (std::size_t{1} << qubits) ||
        std::any_of(target.begin(), target.end(), [](double p) { return !(p >= 0 && p <= 1); }) ||
        !(std::abs(std::accumulate(target.begin(), target.end(), 0.0) - 1) < 1e-12)) {
        throw std::invalid_argument("Born model requires a normalized target distribution");
    }
    auto [weights, error] = optimize(initial, sweeps, [&](const auto& parameters) {
        const auto predicted = simulateStateVector(rotationAnsatz(qubits, parameters));
        double loss = 0;
        for (std::size_t basis = 0; basis < target.size(); ++basis) {
            const auto difference = predicted.probability(basis) - target[basis];
            loss += difference * difference;
        }
        return loss;
    });
    auto circuit = rotationAnsatz(qubits, weights);
    return {std::move(circuit), std::move(weights), error};
}

VariationalResult trainAutoencoder(const std::vector<StateVector>& training, std::size_t retained,
    const std::vector<double>& initial, std::size_t sweeps) {
    if (training.empty() || retained == 0 || retained >= training.front().qubits()) {
        throw std::invalid_argument("Autoencoder needs sample states and a smaller retained register");
    }
    const auto width = training.front().qubits();
    validateWidth(width);
    for (const auto& sample : training) {
        if (sample.qubits() != width) {
            throw std::invalid_argument("Autoencoder samples must share one width");
        }
    }
    auto [weights, error] = optimize(initial, sweeps, [&](const auto& parameters) {
        const auto encoder = rotationAnsatz(width, parameters);
        double discarded = 0;
        for (auto sample : training) {
            for (const auto& instruction : encoder.instructions) {
                sample.apply(std::get<GateOperation>(instruction.operation));
            }
            for (std::size_t basis = std::size_t{1} << retained; basis < sample.amplitudes().size(); ++basis) {
                discarded += sample.probability(basis);
            }
        }
        return discarded / training.size();
    });
    auto encoder = rotationAnsatz(width, weights);
    return {std::move(encoder), std::move(weights), error};
}

DensityMatrix reconstructAutoencoder(const StateVector& input, std::size_t retained,
                                    const std::vector<double>& weights) {
    if (retained == 0 || retained >= input.qubits()) {
        throw std::invalid_argument("Autoencoder needs a smaller retained register");
    }
    const auto encoder = rotationAnsatz(input.qubits(), weights);
    auto encoded = input;
    for (const auto& instruction : encoder.instructions) {
        encoded.apply(std::get<GateOperation>(instruction.operation));
    }
    auto state = DensityMatrix::fromPureState(encoded);
    for (Qubit wire = retained; wire < input.qubits(); ++wire) {
        state.reset(wire);
    }
    for (auto instruction = encoder.instructions.rbegin(); instruction != encoder.instructions.rend();
         ++instruction) {
        auto operation = std::get<GateOperation>(instruction->operation);
        for (auto& angle : operation.parameters) {
            angle = -angle;
        }
        state.apply(operation);
    }
    return state;
}

Circuit convolutionalNetwork(const Features& inputs, const std::vector<double>& weights) {
    auto circuit = featureMap(inputs);
    requireFinite(weights);
    const auto width = inputs.size();
    if (width < 2 || (width & (width - 1)) != 0) {
        throw std::invalid_argument("QCNN requires a power-of-two input width");
    }
    std::size_t layers = 0;
    for (std::size_t spacing = 1; spacing < width; spacing *= 2) {
        ++layers;
    }
    if (weights.size() != 3 * layers + 1) {
        throw std::invalid_argument("QCNN requires three shared angles per layer and one for readout");
    }
    for (std::size_t step = 0, spacing = 1; spacing < width; ++step, spacing *= 2) {
        const auto start = 3 * step;
        for (Qubit wire = 0; wire + spacing < width; wire += spacing) {
            append(circuit, Gate::RXX, {wire, wire + spacing}, {}, {weights[start]});
            append(circuit, Gate::RZZ, {wire, wire + spacing}, {}, {weights[start + 1]});
        }
        for (Qubit wire = 0; wire + spacing < width; wire += 2 * spacing) {
            append(circuit, Gate::CRy, {wire}, {wire + spacing}, {weights[start + 2]});
        }
    }
    append(circuit, Gate::Ry, {0}, {}, {weights.back()});
    return circuit;
}

VariationalResult trainConvolutionalClassifier(const std::vector<Features>& inputs,
    const std::vector<bool>& labels, const std::vector<double>& initial, std::size_t sweeps) {
    if (inputs.empty() || inputs.size() != labels.size()) {
        throw std::invalid_argument("QCNN training requires matched labeled inputs");
    }
    const std::vector<HamiltonianTerm> readout{{1, {{0, Pauli::Z}}}};
    auto [weights, loss] = optimize(initial, sweeps, [&](const auto& parameters) {
        double total = 0;
        for (std::size_t index = 0; index < inputs.size(); ++index) {
            if (inputs[index].size() != inputs.front().size()) {
                throw std::invalid_argument("QCNN training samples must share one width");
            }
            const auto state = simulateStateVector(convolutionalNetwork(inputs[index], parameters));
            const auto difference = (1 - pauliEnergy(state, readout)) / 2 - labels[index];
            total += difference * difference;
        }
        return total / inputs.size();
    });
    auto circuit = convolutionalNetwork(inputs.front(), weights);
    return {std::move(circuit), std::move(weights), loss};
}

AnnealingResult annealIsing(const std::vector<double>& fields, const std::vector<WeightedEdge>& couplings,
    double duration, std::size_t slices, std::size_t shots, std::uint64_t seed) {
    validateWidth(fields.size());
    requireFinite(fields);
    std::vector<HamiltonianTerm> terms;
    for (Qubit wire = 0; wire < fields.size(); ++wire) {
        terms.push_back({fields[wire], {{wire, Pauli::Z}}});
    }
    for (const auto& edge : couplings) {
        terms.push_back({edge.weight, {{edge.first, Pauli::Z}, {edge.second, Pauli::Z}}});
    }
    const auto observed = runShots(adiabaticOptimization(fields.size(), terms, duration, slices),
                                   {shots, seed});
    AnnealingResult result{{}, std::numeric_limits<double>::infinity()};
    for (const auto& entry : observed.counts) {
        double energy = 0;
        for (const auto& term : terms) {
            double sign = 1;
            for (const auto& op : term.operators) {
                sign *= entry.first[fields.size() - 1 - op.qubit] == '1' ? -1 : 1;
            }
            energy += sign * term.coefficient;
        }
        if (energy < result.energy) {
            result = {entry.first, energy};
        }
    }
    return result;
}

BoltzmannResult trainQuantumBoltzmann(std::size_t qubits, const std::vector<double>& target,
    const std::vector<std::vector<PauliTerm>>& operators, const std::vector<double>& initial,
    double beta, std::size_t sweeps) {
    if (qubits == 0 || qubits > 4 || operators.size() != initial.size() || !(beta > 0) ||
        !std::isfinite(beta) || target.size() != (std::size_t{1} << qubits) ||
        std::any_of(target.begin(), target.end(), [](double p) { return !(p >= 0 && p <= 1); }) ||
        std::abs(std::accumulate(target.begin(), target.end(), 0.0) - 1) > 1e-12) {
        throw std::invalid_argument("Invalid quantum Boltzmann reference parameters");
    }
    const auto size = target.size();
    StateVector purification(2 * qubits);
    for (Qubit wire = 0; wire < qubits; ++wire) {
        purification.apply({Gate::H, {wire}});
        purification.apply({Gate::CX, {qubits + wire}, {wire}});
    }
    for (const auto& term : operators) {
        for (const auto op : term) {
            if (op.qubit >= qubits) {
                throw std::invalid_argument("Hamiltonian term is outside the visible register");
            }
        }
    }
    const auto distribution = [&](const auto& weights) {
        std::vector<HamiltonianTerm> terms;
        double action = 0;
        for (std::size_t index = 0; index < operators.size(); ++index) {
            terms.push_back({weights[index], operators[index]});
            action += beta * std::abs(weights[index]) / 2;
        }
        if (!(action <= 32)) {
            return std::vector<double>{};
        }
        const auto segments = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(action)));
        const auto cooled = taylorEvolution(purification, terms, beta / 2, segments, 14, true);
        std::vector<double> probabilities(size);
        for (std::size_t i = 0; i < cooled.state.amplitudes().size(); ++i) {
            probabilities[i % size] += cooled.state.probability(i);
        }
        return probabilities;
    };
    auto [weights, loss] = optimize(initial, sweeps, [&](const auto& parameters) {
        const auto probabilities = distribution(parameters);
        if (probabilities.empty()) {
            return std::numeric_limits<double>::infinity();
        }
        double value = 0;
        for (std::size_t i = 0; i < size; ++i) {
            if (target[i] > 0) {
                value -= target[i] * std::log(std::max(1e-15, probabilities[i]));
            }
        }
        return value;
    });
    auto probabilities = distribution(weights);
    if (probabilities.empty()) {
        throw std::invalid_argument("Boltzmann weights exceed the supported imaginary-time action");
    }
    return {std::move(weights), std::move(probabilities), loss};
}

BanditPolicy trainQuantumBandit(const std::vector<std::pair<double,double>>& rewards,
    std::size_t episodes, double rate, std::uint64_t seed) {
    if (rewards.empty() || episodes == 0 || !(rate > 0 && rate <= 0.25)) {
        throw std::invalid_argument("Invalid quantum bandit training settings");
    }
    for (const auto& reward : rewards) {
        if (!(std::abs(reward.first) <= 1 && std::abs(reward.second) <= 1)) {
            throw std::invalid_argument("Bandit rewards must be in [-1, 1]");
        }
    }
    const auto pi = std::acos(-1.0);
    std::mt19937_64 rng(seed);
    BanditPolicy result{std::vector<double>(rewards.size(), pi / 2), 0};
    std::vector<double> baselines(rewards.size());
    std::vector<std::size_t> visits(rewards.size());
    for (std::size_t episode = 0; episode < episodes; ++episode) {
        const auto context = rng() % rewards.size();
        auto& angle = result.angles[context];
        StateVector policy(1);
        policy.apply({Gate::Ry, {0}, {}, {angle}});
        const auto action = policy.measure(0, static_cast<double>(rng() >> 11) * 0x1p-53);
        const auto& [reward0, reward1] = rewards[context];
        const auto score = action ? 1 / std::tan(angle / 2) : -std::tan(angle / 2);
        const auto reward = action ? reward1 : reward0;
        const auto baseline = baselines[context];
        baselines[context] += (reward - baseline) / ++visits[context];
        angle = std::clamp(angle + rate * (reward - baseline) * score, 0.04, pi - 0.04);
    }
    for (std::size_t index = 0; index < rewards.size(); ++index) {
        const auto sine = std::sin(result.angles[index] / 2);
        const auto probability = sine * sine;
        result.expectedReward += ((1 - probability) * rewards[index].first + probability *
                                  rewards[index].second) / rewards.size();
    }
    return result;
}

SdpFeasibility quantumSdpFeasibility(std::size_t qubits,
    const std::vector<SdpConstraint>& constraints, std::size_t updates,
    double learningRate, double tolerance) {
    if (qubits == 0 || qubits > 3 || constraints.empty() || updates > 128 ||
        !(learningRate > 0 && learningRate <= 1) || !(tolerance >= 0 && tolerance <= 1)) {
        throw std::invalid_argument("Invalid bounded SDP settings");
    }
    for (const auto& constraint : constraints) {
        double scale = 0;
        for (const auto& term : constraint.terms) {
            scale += std::abs(term.coefficient);
            for (const auto& op : term.operators) {
                if (op.qubit >= qubits) {
                    throw std::invalid_argument("SDP observable outside the decision register");
                }
            }
        }
        if (!(scale <= 1) || !std::isfinite(constraint.upper)) {
            throw std::invalid_argument("SDP constraints require finite bounds and normalized observables");
        }
    }
    StateVector purification(2 * qubits);
    std::vector<Qubit> retained;
    for (Qubit wire = 0; wire < qubits; ++wire) {
        purification.apply({Gate::H, {wire}});
        purification.apply({Gate::CX, {qubits + wire}, {wire}});
        retained.push_back(wire);
    }
    auto trial = purification;
    auto best = trial;
    auto bestViolation = std::numeric_limits<double>::infinity();
    std::vector<HamiltonianTerm> generator;
    for (std::size_t step = 0; step <= updates; ++step) {
        std::size_t worst = 0;
        auto violation = -std::numeric_limits<double>::infinity();
        for (std::size_t index = 0; index < constraints.size(); ++index) {
            const auto& c = constraints[index];
            const auto excess = pauliEnergy(trial, c.terms) - c.upper;
            if (excess > violation) {
                worst = index;
                violation = excess;
            }
        }
        if (violation < bestViolation) {
            bestViolation = violation;
            best = trial;
        }
        if (violation <= tolerance || step == updates) {
            break;
        }
        const auto& terms = constraints[worst].terms;
        generator.insert(generator.end(), terms.begin(), terms.end());
        const auto time = learningRate / 2;
        const auto segments = static_cast<std::size_t>(std::ceil((step + 1) * time));
        trial = taylorEvolution(purification, generator, time, segments, 14, true).state;
    }
    return {DensityMatrix::fromPureState(best).reduced(retained), std::max(0.0, bestViolation),
            bestViolation <= tolerance};
}

} // namespace qubitica::algorithms
