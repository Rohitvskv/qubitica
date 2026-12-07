#include "engine_compute.h"
#include "shot_engine.h"
#ifdef QUBITICA_ANDROID_VULKAN
#include "vulkan_state_vector.h"
#endif
#include "state_vector_workers.h"
#include <memory>
#ifdef QUBITICA_ANDROID_ACCELERATION
#include "gpu_state_vector.h"
#endif
#include "density_matrix.h"
#include "stabilizer.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <type_traits>

namespace qubitica {
namespace {

struct CircuitLayout {
    std::size_t deterministicPrefix;
    bool hasMeasurements = false;
    bool terminalOnly = true;
};

CircuitLayout validateCircuit(const Circuit& circuit, SimulationBackend backend) {
    const bool density = backend == SimulationBackend::DensityMatrix;
    CircuitLayout layout{circuit.instructions.size()};
    for (std::size_t index = 0; index < circuit.instructions.size(); ++index) {
        const auto& instruction = circuit.instructions[index];
        if (instruction.condition && instruction.condition->bit >= circuit.classicalBits) {
            throw std::out_of_range("Condition bit is outside the classical register");
        }
        if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
            validateBackendGate(backend, *gate, circuit.qubits);
            layout.terminalOnly &= !layout.hasMeasurements && !instruction.condition;
        } else if (const auto* measurement = std::get_if<Measurement>(&instruction.operation)) {
            if (measurement->qubit >= circuit.qubits || measurement->destination >= circuit.classicalBits) {
                throw std::out_of_range("Measurement is outside the quantum or classical register");
            }
            layout.hasMeasurements = true;
            layout.terminalOnly &= !instruction.condition;
        } else {
            const auto reset = std::get<Reset>(instruction.operation);
            if (reset.qubit >= circuit.qubits) {
                throw std::out_of_range("Reset qubit is outside the register");
            }
            layout.terminalOnly &= density && !layout.hasMeasurements && !instruction.condition;
        }
        if (instruction.condition || std::holds_alternative<Measurement>(instruction.operation) ||
            (!density && std::holds_alternative<Reset>(instruction.operation))) {
            layout.deterministicPrefix = std::min(layout.deterministicPrefix, index);
        }
    }
    return layout;
}

std::uint64_t randomSeed() {
    std::random_device device;
    return (static_cast<std::uint64_t>(device()) << 32) ^ device();
}

double uniformDraw(std::mt19937_64& random) {
    // Use 53 bits so seeded runs do not depend on a library distribution implementation.
    return static_cast<double>(random() >> 11) * 0x1p-53;
}

bool eventOccurs(double probability, std::mt19937_64& random) {
    return probability == 1 || (probability > 0 && uniformDraw(random) < probability);
}

bool recordedOutcome(bool physicalOutcome, const NoiseModel& noise, std::mt19937_64& random) {
    return physicalOutcome != eventOccurs(noise.readoutFlipProbability(physicalOutcome), random);
}

template<typename State>
void applyGateNoise(State& state, const GateOperation& gate, const NoiseModel& noise,
                    std::mt19937_64& random) {
    const auto applyToWire = [&](Qubit qubit) {
        if (eventOccurs(noise.bitFlip, random)) {
            state.apply({Gate::X, {qubit}});
        }
        if (eventOccurs(noise.phaseFlip, random)) {
            state.apply({Gate::Z, {qubit}});
        }
        if (noise.depolarizing > 0) {
            // (1-p) rho + p I/2 uses X, Y, Z with probability p/4 each.
            const auto draw = uniformDraw(random);
            const auto quarter = noise.depolarizing / 4;
            if (draw < quarter) {
                state.apply({Gate::X, {qubit}});
            } else if (draw < 2 * quarter) {
                state.apply({Gate::Y, {qubit}});
            } else if (draw < 3 * quarter) {
                state.apply({Gate::Z, {qubit}});
            }
        }
        if constexpr (std::is_same_v<State, StateVector> || std::is_same_v<State, MpsState>) {
            if (noise.amplitudeDamping > 0) {
                state.damp(qubit, Damping::Amplitude, noise.amplitudeDamping, uniformDraw(random));
            }
            if (noise.phaseDamping > 0) {
                state.damp(qubit, Damping::Phase, noise.phaseDamping, uniformDraw(random));
            }
        }
    };
    for (const auto qubit : gate.targets) {
        applyToWire(qubit);
    }
    for (const auto qubit : gate.controls) {
        applyToWire(qubit);
    }
}

// Map a classical destination to the last terminal measurement that writes it.
std::vector<std::optional<Qubit>> outputWires(const Circuit& circuit, const CircuitLayout& layout) {
    std::vector<std::optional<Qubit>> sources(layout.hasMeasurements ? circuit.classicalBits
                                                                    : circuit.qubits);
    if (layout.hasMeasurements) {
        for (std::size_t index = layout.deterministicPrefix; index < circuit.instructions.size(); ++index) {
            const auto measurement = std::get<Measurement>(circuit.instructions[index].operation);
            sources[measurement.destination] = measurement.qubit;
        }
    } else {
        for (Qubit qubit = 0; qubit < circuit.qubits; ++qubit) {
            sources[qubit] = qubit;
        }
    }
    return sources;
}

std::string bitString(std::size_t basis, const std::vector<std::optional<Qubit>>& sources) {
    std::string label(sources.size(), '0');
    for (std::size_t bit = 0; bit < sources.size(); ++bit) {
        if (sources[bit] && ((basis >> *sources[bit]) & 1) != 0) {
            label[sources.size() - 1 - bit] = '1';
        }
    }
    return label;
}

#ifdef QUBITICA_GPU_TEST_FAULTS
struct MappedGpuWeights {
    const float* data;
    std::size_t count;
    double scale;

    double probability(std::size_t i) const {
        return std::norm(StateVector::Amplitude(data[2 * i], data[2 * i + 1]) * scale);
    }
};

std::size_t basisCount(const MappedGpuWeights& state) { return state.count; }
#endif

std::size_t basisCount(const StateVector& state) { return state.amplitudes().size(); }
std::size_t basisCount(const DensityMatrix& state) { return state.dimension(); }

template<typename State>
double totalWeight(const State& state) {
    double total = 0;
    for (std::size_t basis = 0; basis < basisCount(state); ++basis) {
        total += state.probability(basis);
    }
    return total;
}

std::string applyReadout(std::string label, const std::vector<std::optional<Qubit>>& sources,
                         const NoiseModel& noise, std::mt19937_64& random) {
    for (std::size_t bit = 0; bit < sources.size(); ++bit) {
        if (sources[bit]) {
            auto& value = label[label.size() - 1 - bit];
            value = recordedOutcome(value == '1', noise, random) ? '1' : '0';
        }
    }
    return label;
}

bool accumulateReadout(std::map<std::string, double>& distribution, const std::string& label,
                       double weight, const std::vector<std::optional<Qubit>>& sources,
                       const ShotOptions& options) {
    if (!options.noise.hasReadoutNoise()) {
        distribution[label] += weight;
        return distribution.size() <= options.maxExactOutcomes;
    }
    std::vector<std::pair<std::string, double>> branches{{label, weight}};
    for (std::size_t bit = 0; bit < sources.size(); ++bit) {
        if (!sources[bit]) {
            continue;
        }
        const auto index = label.size() - 1 - bit;
        const auto flip = options.noise.readoutFlipProbability(label[index] == '1');
        if (flip == 0) {
            continue;
        }
        const auto other = label[index] == '1' ? '0' : '1';
        const auto count = branches.size();
        for (std::size_t branch = 0; branch < count; ++branch) {
            if (flip == 1) {
                branches[branch].first[index] = other;
            } else {
                auto flipped = branches[branch];
                flipped.first[index] = other;
                flipped.second *= flip;
                branches[branch].second *= 1 - flip;
                branches.push_back(std::move(flipped));
                if (branches.size() > options.maxExactOutcomes) {
                    return false;
                }
            }
        }
    }
    for (const auto& [recorded, probability] : branches) {
        distribution[recorded] += probability;
        if (distribution.size() > options.maxExactOutcomes) {
            return false;
        }
    }
    return true;
}

// Sample all terminal measurements together from a single basis index. Scanning
// sorted draws uses shot-sized storage, even for a large state vector.
template<typename State>
void sampleTerminal(const Circuit& circuit, const CircuitLayout& layout,
                    const State& state, const ShotOptions& options,
                    std::mt19937_64& random, ShotResult& result) {
    options.checkCancellation();
    ProfileClock clock(options.profile != nullptr);
    options.reportProgress(0);
    const auto sources = outputWires(circuit, layout);
    if (options.profile) clock.mark(options.profile->outputMapping);
    const auto total = totalWeight(state);
    if (!(total > 0) || !std::isfinite(total)) {
        throw std::runtime_error("Terminal sampling requires a finite, positive probability total");
    }
    if (options.profile) clock.mark(options.profile->probabilityTotal);
    std::vector<double> draws(options.shots);
    if (options.profile) clock.mark(options.profile->drawAllocation);
    for (auto& draw : draws) {
        draw = std::min(uniformDraw(random) * total, std::nextafter(total, 0.0));
    }
    if (options.profile) clock.mark(options.profile->rng);
    std::sort(draws.begin(), draws.end());
    if (options.profile) clock.mark(options.profile->sort);

    if (options.maxExactOutcomes > 0) {
        result.exactProbabilities.emplace();
    }
    double cumulative = 0;
    auto next = draws.begin();
    for (std::size_t basis = 0; basis < basisCount(state); ++basis) {
        if ((basis & 1023) == 0) options.checkCancellation();
        const auto weight = state.probability(basis);
        if (weight == 0) {
            continue;
        }
        cumulative += weight;
        auto end = next;
        while (end != draws.end() && *end < cumulative) {
            ++end;
        }
        if (next != end || result.exactProbabilities) {
            const auto label = bitString(basis, sources);
            if (next != end) {
                if (options.noise.hasReadoutNoise()) {
                    for (auto draw = next; draw != end; ++draw) {
                        if (((draw - draws.begin()) & 1023) == 0) options.checkCancellation();
                        ++result.counts[applyReadout(label, sources, options.noise, random)];
                    }
                } else {
                    result.counts[label] += static_cast<std::size_t>(end - next);
                }
            }
            if (result.exactProbabilities &&
                !accumulateReadout(*result.exactProbabilities, label, weight / total, sources, options)) {
                result.exactProbabilities.reset();
            }
        }
        next = end;
        if ((basis & 1023) == 0) options.reportProgress(static_cast<int>(next - draws.begin()));
        if (next == draws.end() && !result.exactProbabilities) {
            break;
        }
    }
    if (next != draws.end()) {
        throw std::runtime_error("Terminal sampling did not account for every shot");
    }
    if (options.profile) clock.mark(options.profile->scanHistogram);
}

template<typename State>
std::size_t sampleBasis(const State& state, std::mt19937_64& random) {
    const auto total = totalWeight(state);
    const auto draw = std::min(uniformDraw(random) * total, std::nextafter(total, 0.0));
    double cumulative = 0;
    for (std::size_t basis = 0; basis < basisCount(state); ++basis) {
        cumulative += state.probability(basis);
        if (draw < cumulative) {
            return basis;
        }
    }
    throw std::logic_error("Basis weights did not cover the sample");
}

std::size_t cacheBytes(const StateVector& state) {
    return state.amplitudes().size() * sizeof(StateVector::Amplitude);
}

std::size_t cacheBytes(const DensityMatrix& state) {
    return state.elements().size() * sizeof(DensityMatrix::Element);
}

std::size_t cacheBytes(const MpsState& state) {
    return state.storageBytes();
}

std::size_t cacheBytes(const StabilizerState& state) {
    return state.storageBytes();
}

template<typename State>
std::string implicitOutcome(State& state, const std::vector<std::optional<Qubit>>& sources,
                            std::mt19937_64& random) {
    return bitString(sampleBasis(state, random), sources);
}

template<typename State>
std::string sampleLocalBits(State& state, const std::vector<std::optional<Qubit>>& sources,
                            std::mt19937_64& random) {
    std::string label(sources.size(), '0');
    for (Qubit qubit = 0; qubit < sources.size(); ++qubit) {
        if (state.measure(qubit, uniformDraw(random))) {
            label[label.size() - 1 - qubit] = '1';
        }
    }
    return label;
}

std::string implicitOutcome(StabilizerState& state, const std::vector<std::optional<Qubit>>& sources,
                            std::mt19937_64& random) {
    return sampleLocalBits(state, sources, random);
}

std::string implicitOutcome(MpsState& state, const std::vector<std::optional<Qubit>>& sources,
                            std::mt19937_64& random) {
    return sampleLocalBits(state, sources, random);
}

struct PreparedCircuit {
    std::vector<std::optional<StateVector::PreparedGate>> gates;
    std::unique_ptr<detail::StateVectorWorkers> workers;
};

PreparedCircuit prepareCircuit(const Circuit& circuit, const CircuitLayout& layout,
                               const ShotOptions& options) {
    PreparedCircuit plan;
    auto& result = plan.gates;
    result.resize(circuit.instructions.size());
    for (std::size_t index = 0; index < result.size(); ++index) {
        options.checkCancellation();
        if (const auto* gate = std::get_if<GateOperation>(&circuit.instructions[index].operation)) {
            result[index] = StateVector::prepare(*gate, circuit.qubits);
        }
    }
    if (options.fuseIdealGatePairs && !options.noise.hasGateNoise()) {
        const auto skip = StateVector::prepare({Gate::I, {0}}, circuit.qubits);
        for (std::size_t index = 1; index < layout.deterministicPrefix; ++index) {
            options.checkCancellation();
            if (!result[index - 1] || !result[index]) continue;
            if (auto fused = StateVector::fusePair(*result[index - 1], *result[index])) {
                result[index - 1] = std::move(fused);
                result[index] = skip;
                ++index;
            }
        }
    }
    if (options.stateVectorThreads > 1 && circuit.qubits >= options.stateVectorParallelMinQubits)
        plan.workers = std::make_unique<detail::StateVectorWorkers>(options.stateVectorThreads);
    return plan;
}

template<typename State>
void applyPrefix(State& state, const Circuit& circuit, std::size_t end, const ShotOptions& options, const PreparedCircuit& prepared, EngineCompute& compute) {
    if constexpr (std::is_same_v<State, StabilizerState>) {
        if (state.applyAccelerated(circuit, end, compute)) return;
    }
    for (std::size_t index = 0; index < end; ++index) {
        options.checkCancellation();
        const auto& operation = circuit.instructions[index].operation;
        if constexpr (std::is_same_v<State, DensityMatrix>) {
            if (!options.noise.hasGateNoise()) {
                const auto next = state.applyUnitaryBatch(circuit, index, end, options.densityGpuBatchSize, compute);
                if (next != index) {
                    index = next - 1;
                    continue;
                }
            }
            if (const auto* gate = std::get_if<GateOperation>(&operation)) {
                state.apply(*gate, options.noise, &compute);
            } else {
                state.reset(std::get<Reset>(operation).qubit);
            }
        } else if constexpr (std::is_same_v<State, StateVector>) {
            state.applyWithWorkers(*prepared.gates[index], prepared.workers.get());
        } else if constexpr (std::is_same_v<State, MpsState>) {
            state.apply(std::get<GateOperation>(operation), &compute);
        } else {
            state.apply(std::get<GateOperation>(operation));
        }
    }
}

template<typename State>
void sampleTrajectories(const Circuit& circuit, const CircuitLayout& layout,
                        State& state, const ShotOptions& options,
                        std::mt19937_64& random, ShotResult& result, const PreparedCircuit& prepared, EngineCompute& compute) {
    // Reuse small prefixes without retaining a second large state vector.
    constexpr std::size_t prefixCacheBytes = 16 * 1024 * 1024;
    const bool cachePrefix = options.shots > 1 && layout.deterministicPrefix > 0 &&
        cacheBytes(state) <= prefixCacheBytes;
    const auto prefix = cachePrefix ? std::optional<State>{state} : std::nullopt;
    const auto basisWires = layout.hasMeasurements ? std::vector<std::optional<Qubit>>{}
                                                  : outputWires(circuit, layout);
    const bool gateNoise = options.noise.hasGateNoise();
    const bool readoutNoise = options.noise.hasReadoutNoise();
    std::string bits(circuit.classicalBits, '0');
    for (std::size_t shot = 0; shot < options.shots; ++shot) {
        if ((shot & 127) == 0) options.reportProgress(static_cast<int>(shot));
        options.checkCancellation();
        if (shot != 0) {
            if (prefix) {
                state = *prefix;
            } else {
                state.clear();
                applyPrefix(state, circuit, layout.deterministicPrefix, options, prepared, compute);
            }
            std::fill(bits.begin(), bits.end(), '0');
        }
        for (std::size_t index = layout.deterministicPrefix; index < circuit.instructions.size(); ++index) {
            options.checkCancellation();
            const auto& instruction = circuit.instructions[index];
            if (instruction.condition) {
                const bool bit = bits[bits.size() - 1 - instruction.condition->bit] == '1';
                if (bit != instruction.condition->equals) {
                    continue;
                }
            }
            if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
                if constexpr (std::is_same_v<State, DensityMatrix>) {
                    state.apply(*gate, options.noise, &compute);
                } else {
                    if constexpr (std::is_same_v<State, StateVector>)
                        state.applyWithWorkers(*prepared.gates[index], prepared.workers.get());
                    else if constexpr (std::is_same_v<State, MpsState>)
                        state.apply(*gate, &compute);
                    else
                        state.apply(*gate);
                    if (gateNoise) {
                        applyGateNoise(state, *gate, options.noise, random);
                    }
                }
            } else if (const auto* measurement = std::get_if<Measurement>(&instruction.operation)) {
                const auto physical = state.measure(measurement->qubit, uniformDraw(random));
                const auto outcome = recordedOutcome(physical, options.noise, random);
                bits[bits.size() - 1 - measurement->destination] = outcome ? '1' : '0';
            } else {
                const auto reset = std::get<Reset>(instruction.operation);
                if constexpr (std::is_same_v<State, DensityMatrix>) {
                    state.reset(reset.qubit);
                } else if (state.measure(reset.qubit, uniformDraw(random))) {
                    state.apply({Gate::X, {reset.qubit}});
                }
            }
        }
        if (layout.hasMeasurements) {
            ++result.counts[bits];
        } else {
            auto label = implicitOutcome(state, basisWires, random);
            if (readoutNoise) {
                label = applyReadout(std::move(label), basisWires, options.noise, random);
            }
            ++result.counts[label];
        }
        if constexpr (std::is_same_v<State, MpsState>) {
            auto& report = result.mpsStatistics.value();
            const auto& shotStatistics = state.statistics();
            report.peakBondDimension = std::max(report.peakBondDimension, shotStatistics.peakBondDimension);
            report.discardedWeight += shotStatistics.discardedWeight / options.shots;
            result.peakMpsBytes = std::max(result.peakMpsBytes, state.storageBytes());
        } else if constexpr (std::is_same_v<State, StabilizerState>) {
            auto& report = result.stabilizerStatistics.value();
            report.randomMeasurements += state.randomMeasurements();
            report.deterministicMeasurements += state.deterministicMeasurements();
        }
    }
}

} // namespace

static void validateShotOptions(const Circuit& circuit, const ShotOptions& options) {
    if (options.densityGpuBatchSize < 1 || options.densityGpuBatchSize > 32)
        throw std::invalid_argument("Density GPU batch size must be between 1 and 32.");
    if (options.shots == 0) {
        throw std::invalid_argument("Shot count must be positive");
    }
    const bool stabilizer = options.backend == SimulationBackend::Stabilizer;
    const bool density = options.backend == SimulationBackend::DensityMatrix;
    if (circuit.qubits == 0 ||
        circuit.qubits > std::min(options.qubitLimit, backendQubitLimit(options.backend))) {
        throw std::invalid_argument("Circuit exceeds the configured backend qubit range");
    }
    if (options.stateVectorThreads == 0 || options.stateVectorThreads > 4)
        throw std::invalid_argument("State-vector thread budget must be between one and four");
    options.noise.validate();
    if (stabilizer && (options.noise.amplitudeDamping > 0 || options.noise.phaseDamping > 0)) {
        throw std::invalid_argument("The stabilizer backend does not support damping");
    }
}

void validateShotConfiguration(const Circuit& circuit, const ShotOptions& options) {
    validateShotOptions(circuit, options);
    validateCircuit(circuit, options.backend);
}

ShotResult runShots(const Circuit& circuit, const ShotOptions& options) {
    options.checkCancellation();
    validateShotOptions(circuit, options);
    options.reportProgress(-2);
    const bool stabilizer = options.backend == SimulationBackend::Stabilizer;
    const bool density = options.backend == SimulationBackend::DensityMatrix;
    const bool mps = options.backend == SimulationBackend::Mps;
    auto layout = validateCircuit(circuit, options.backend);
    if (!density && options.noise.hasGateNoise()) {
        // Even a unitary prefix must be replayed when its gates add noise.
        layout.deterministicPrefix = 0;
        layout.terminalOnly = false;
    }
    const auto seed = options.seed ? *options.seed : randomSeed();
    std::mt19937_64 random(seed);
    ShotResult result{seed, {}, std::nullopt};
#ifdef QUBITICA_ANDROID_VULKAN
    if (options.preferVulkan && !mps && !density && !stabilizer && layout.terminalOnly) {
        if (auto gpu = tryVulkanStateVector(circuit, layout.deterministicPrefix, options)) {
            result.usedGpu = true;
            result.usedVulkan = true;
            sampleTerminal(circuit, layout, *gpu, options, random, result);
            if (options.captureTerminalState) result.terminalState = std::move(*gpu);
            return result;
        }
    }
#endif
#ifdef QUBITICA_ANDROID_ACCELERATION
    if (options.preferGpu && !mps && !density && !stabilizer && layout.terminalOnly) {
#ifdef QUBITICA_GPU_TEST_FAULTS
        if (options.gpuMappedSampling && !options.captureTerminalState) {
            auto candidateRandom = random;
            ShotResult candidate{seed, {}, std::nullopt};
            if (visitMappedGpuState(circuit, layout.deterministicPrefix, options,
                                   [&](const float* data, std::size_t count, double scale) {
                sampleTerminal(circuit, layout, MappedGpuWeights{data, count, scale},
                               options, candidateRandom, candidate);
            })) {
                candidate.usedGpu = true;
                return candidate;
            }
        } else
#endif
        if (auto gpu = tryGpuStateVector(circuit, layout.deterministicPrefix, options)) {
            result.usedGpu = true;
            sampleTerminal(circuit, layout, *gpu, options, random, result);
            if (options.captureTerminalState) result.terminalState = std::move(*gpu);
            return result;
        }
    }
#endif
    options.reportProgress(-2);
    EngineCompute compute(options, result);
    const auto prepared = !mps && !density && !stabilizer ? prepareCircuit(circuit, layout, options)
                                                         : PreparedCircuit{};

    if (mps) {
        MpsState state(circuit.qubits, options.mps);
        result.mpsStatistics.emplace();
        applyPrefix(state, circuit, layout.deterministicPrefix, options, prepared, compute);
        sampleTrajectories(circuit, layout, state, options, random, result, prepared, compute);
    } else if (stabilizer) {
        StabilizerState state(circuit.qubits);
        result.stabilizerStatistics = StabilizerStatistics{state.storageBytes()};
        applyPrefix(state, circuit, layout.deterministicPrefix, options, prepared, compute);
        sampleTrajectories(circuit, layout, state, options, random, result, prepared, compute);
    } else if (density) {
        DensityMatrix state(circuit.qubits);
        applyPrefix(state, circuit, layout.deterministicPrefix, options, prepared, compute);
        if (layout.terminalOnly) {
            sampleTerminal(circuit, layout, state, options, random, result);
            if (options.captureTerminalState) result.terminalState = std::move(state);
        } else {
            sampleTrajectories(circuit, layout, state, options, random, result, prepared, compute);
        }
    } else {
        StateVector state(circuit.qubits);
        applyPrefix(state, circuit, layout.deterministicPrefix, options, prepared, compute);
        if (layout.terminalOnly) {
            sampleTerminal(circuit, layout, state, options, random, result);
            if (options.captureTerminalState) result.terminalState = std::move(state);
        } else {
            sampleTrajectories(circuit, layout, state, options, random, result, prepared, compute);
        }
    }
    return result;
}

} // namespace qubitica
