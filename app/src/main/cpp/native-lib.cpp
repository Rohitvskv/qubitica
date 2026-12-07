#ifdef QUBITICA_ANDROID_VULKAN
#include "quantum/vulkan_state_vector.h"
#endif
#include <jni.h>
#include <sys/resource.h>

#include "quantum/shot_engine.h"
#include "quantum/density_matrix.h"
#include "quantum/algorithms.h"
#include "quantum/linear_systems.h"
#include "quantum/quantum_walks.h"
#include "quantum/protocols.h"
#include "quantum/error_correction.h"
#include "quantum/fault_tolerance.h"
#include "quantum/spectral.h"
#include "quantum/combinatorial.h"
#include "quantum/estimation.h"
#include "quantum/fock_state.h"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <iomanip>
#include <locale>
#include <mutex>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {
constexpr int workshopMaxSteps = 2000;
struct SimulationRunControl {
    std::atomic_bool cancelled{false};
    std::atomic_int progress{-1};
    qubitica::SimulationPause pause;
};
using namespace qubitica;

class SimulationMemoryReservation {
public:
    SimulationMemoryReservation(std::uint64_t bytes, std::uint64_t budget, const ShotOptions& options)
        : bytes_(bytes) {
        if (budget != 0 && bytes > budget) throw std::bad_alloc{};
        for (;;) {
            options.checkCancellation();
            std::unique_lock lock(mutex_);
            if (budget == 0 || reserved_ <= budget - bytes) {
                reserved_ += bytes;
                return;
            }
            // A cancelled request can leave the queue even when the current run is paused.
            changed_.wait_for(lock, std::chrono::milliseconds(25));
        }
    }

    ~SimulationMemoryReservation() {
        {
            std::lock_guard lock(mutex_);
            reserved_ -= bytes_;
        }
        changed_.notify_all();
    }

    SimulationMemoryReservation(const SimulationMemoryReservation&) = delete;
    SimulationMemoryReservation& operator=(const SimulationMemoryReservation&) = delete;

private:
    std::uint64_t bytes_;
    inline static std::mutex mutex_;
    inline static std::condition_variable changed_;
    inline static std::uint64_t reserved_ = 0;
};

std::string readString(JNIEnv* env, jstring value) {
    if (!value) {
        throw std::invalid_argument("Missing simulator argument");
    }
    const auto* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) {
        throw std::runtime_error("Could not read simulator argument");
    }
    struct Release {
        JNIEnv* env;
        jstring value;
        const char* chars;
        ~Release() { env->ReleaseStringUTFChars(value, chars); }
    } release{env, value, chars};
    return chars;
}

SimulationBackend readBackend(std::string_view name) {
    if (name == "state-vector") return SimulationBackend::StateVector;
    if (name == "stabilizer") return SimulationBackend::Stabilizer;
    if (name == "density-matrix") return SimulationBackend::DensityMatrix;
    if (name == "mps") return SimulationBackend::Mps;
    throw std::invalid_argument("Unknown simulator backend");
}

std::string quote(std::string_view value) {
    std::ostringstream output;
    output << '"';
    constexpr char hex[] = "0123456789abcdef";
    for (const unsigned char ch : value) {
        if (ch == '"' || ch == '\\') output << '\\';
        if (ch < 32) output << "\\u00" << hex[ch >> 4] << hex[ch & 15];
        else output << ch;
    }
    output << '"';
    return output.str();
}

struct SnapshotSelection {
    std::vector<Qubit> retained;
    std::string branch;
};

template<typename State>
double evolveBranch(State& state, const Circuit& circuit, const NoiseModel& noise,
                    const std::string& branch) {
    std::vector<bool> recorded(circuit.classicalBits);
    std::size_t index = 0;
    double likelihood = 1;
    for (const auto& instruction : circuit.instructions) {
        if (instruction.condition && recorded[instruction.condition->bit] != instruction.condition->equals)
            continue;
        if (const auto* measurement = std::get_if<Measurement>(&instruction.operation)) {
            const auto outcome = branch[index++] == '1';
            double probability;
            if constexpr (std::is_same_v<State, DensityMatrix>) {
                probability = state.postselect(measurement->qubit, outcome);
            } else {
                probability = state.postselect({{measurement->qubit, outcome}});
            }
            if (probability <= 0) return 0;
            likelihood *= std::min(1.0, probability);
            recorded[measurement->destination] = outcome;
        } else if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
            if constexpr (std::is_same_v<State, DensityMatrix>) state.apply(*gate, noise);
            else state.apply(*gate);
        } else {
            if constexpr (std::is_same_v<State, DensityMatrix>)
                state.reset(std::get<Reset>(instruction.operation).qubit);
        }
    }
    return likelihood;
}

void writeState(std::ostream& response, const Circuit& circuit, const ShotOptions& options,
                const SnapshotSelection& selection, const ShotResult& shots) {
    const auto unavailable = [&](std::string_view reason) {
        response << ",\"stateUnavailable\":" << quote(reason);
    };
    const bool density = options.backend == SimulationBackend::DensityMatrix;
    const bool branching = !selection.branch.empty();
    const bool reduced = !selection.retained.empty();
    if (!density && options.backend != SimulationBackend::StateVector) {
        unavailable("State snapshots use State vector or Density matrix. Backend diagnostics are shown with the counts.");
        return;
    }
    if (reduced && (selection.retained.size() > 4 ||
        std::any_of(selection.retained.begin(), selection.retained.end(),
                    [&](Qubit wire) { return wire >= circuit.qubits; }))) {
        unavailable("Choose up to four distinct retained qubits within the circuit.");
        return;
    }
    if (!reduced && circuit.qubits > (density ? 4 : 8)) {
        unavailable("Choose retained qubits. Full views support four density-matrix or eight state-vector qubits.");
        return;
    }
    if (!density && options.noise.hasGateNoise()) {
        unavailable("Select Density matrix to view the state with gate noise.");
        return;
    }
    if (branching && options.noise.hasReadoutNoise()) {
        unavailable("Selected branches require ideal readout so physical and recorded outcomes agree.");
        return;
    }

    const bool reusable = !std::holds_alternative<std::monostate>(shots.terminalState);
    Circuit prefix{circuit.qubits, 0};
    std::size_t measurements = 0;
    for (const auto& instruction : circuit.instructions) {
        if (!branching && instruction.condition) {
            unavailable("Classical conditions produce branch-dependent states. Enter a measurement branch.");
            return;
        }
        if (std::holds_alternative<Measurement>(instruction.operation)) {
            ++measurements;
            continue;
        }
        if (!branching && measurements != 0) {
            unavailable("State data requires measurements to be at the end of the circuit or a selected branch.");
            return;
        }
        if (!density && std::holds_alternative<Reset>(instruction.operation)) {
            unavailable("Select Density matrix to view the state after a reset.");
            return;
        }
        if (!branching && !reusable) prefix.instructions.push_back(instruction);
    }
    if (branching && (selection.branch.size() != measurements ||
        selection.branch.find_first_not_of("01") != std::string::npos)) {
        unavailable("Enter one 0 or 1 per explicit measurement, in execution order.");
        return;
    }

    const auto writeValues = [&](std::string_view type, const auto& values, double probability) {
        if (branching && probability <= 0) {
            unavailable("The selected branch has zero probability.");
            return;
        }
        response << ",\"state\":{\"type\":" << quote(type) << ",\"width\":"
                 << (reduced ? selection.retained.size() : circuit.qubits) << ",\"retained\":[";
        for (std::size_t i = 0; i < selection.retained.size(); ++i) {
            if (i) response << ',';
            response << selection.retained[i];
        }
        response << ']';
        if (branching) response << ",\"branch\":" << quote(selection.branch) << ",\"branchProbability\":" << probability;
        response << ",\"values\":[";
        bool first = true;
        for (const auto& value : values) {
            if (!first) response << ',';
            first = false;
            response << '[' << value.real() << ',' << value.imag() << ']';
        }
        response << "]}";
    };

    const auto writeDensity = [&](const DensityMatrix& state, double chance) {
        if (reduced) {
            const auto subset = state.reduced(selection.retained);
            writeValues("density", subset.elements(), chance);
        } else writeValues("density", state.elements(), chance);
    };
    const auto writeVector = [&](const StateVector& state, double chance) {
        if (reduced) {
            const auto subset = DensityMatrix::reducedPureState(state, selection.retained);
            writeValues("density", subset.elements(), chance);
        } else writeValues("vector", state.amplitudes(), chance);
    };

    options.checkCancellation();
    if (const auto* cachedDensity = std::get_if<DensityMatrix>(&shots.terminalState)) {
        writeDensity(*cachedDensity, 1);
    } else if (const auto* cachedVector = std::get_if<StateVector>(&shots.terminalState)) {
        writeVector(*cachedVector, 1);
    } else if (density) {
        auto state = branching ? DensityMatrix(circuit.qubits) : simulateDensityMatrix(prefix, options.noise);
        const auto chance = branching ? evolveBranch(state, circuit, options.noise, selection.branch) : 1;
        writeDensity(state, chance);
    } else {
        auto state = branching ? StateVector(circuit.qubits) : simulateStateVector(prefix);
        const auto chance = branching ? evolveBranch(state, circuit, options.noise, selection.branch) : 1;
        writeVector(state, chance);
    }
}
std::vector<double> algorithmValues(JNIEnv* env, jdoubleArray input, jsize maximum = 4) {
    if (!input || env->GetArrayLength(input) > maximum) throw std::invalid_argument("Invalid algorithm parameters");
    std::vector<double> values(env->GetArrayLength(input));
    if (!values.empty()) env->GetDoubleArrayRegion(input, 0, values.size(), values.data());
    if (env->ExceptionCheck()) throw std::runtime_error("Could not read algorithm parameters");
    return values;
}

Circuit algorithmExample(std::string_view name, const std::vector<double>& values) {
    using namespace qubitica::algorithms;
    const auto count = [&](std::size_t size) {
        if (size != values.size()) throw std::invalid_argument("Wrong number of algorithm parameters");
    };
    const auto range = [&](std::size_t index, double min, double max) {
        const auto value = values.at(index);
        if (!std::isfinite(value) || value < min || value > max)
            throw std::invalid_argument("Algorithm parameter is outside its supported range");
        return value;
    };
    const auto integer = [&](std::size_t index, int min, int max) {
        const auto value = range(index, min, max);
        if (value != std::trunc(value)) throw std::invalid_argument("Algorithm parameter must be a whole number");
        return static_cast<int>(value);
    };
    const auto state = [&](int bits) { return static_cast<std::size_t>(integer(1, 0, (1 << bits) - 1)); };
    const auto tau = 2 * std::acos(-1.0);
    if (name == "deutsch") {
        count(2);
        return deutsch(integer(0, 0, 1), integer(1, 0, 1));
    }
    if (name == "deutsch-jozsa") {
        count(2);
        const auto bits = integer(0, 1, 5);
        const auto oracle = integer(1, 0, 2);
        std::vector<std::size_t> marked;
        for (std::size_t i = 0; i < (std::size_t{1} << bits); ++i) {
            bool parity = false;
            for (auto value = i; value != 0; value >>= 1) parity ^= (value & 1) != 0;
            if (oracle == 1 || (oracle == 2 && parity)) marked.push_back(i);
        }
        return deutschJozsa(bits, marked);
    }
    if (name == "bernstein-vazirani") {
        count(2);
        const auto bits = integer(0, 1, 6);
        return bernsteinVazirani(bits, state(bits));
    }
    if (name == "grover") {
        count(3);
        const auto bits = integer(0, 1, 6);
        const auto iterations = integer(2, -1, 16);
        return grover(bits, {state(bits)}, iterations < 0 ? std::nullopt :
            std::optional<std::size_t>(iterations));
    }
    if (name == "fixed-point") {
        count(3);
        const auto bits = integer(0, 1, 4);
        return fixedPointGrover(bits, {state(bits)}, integer(2, 0, 2));
    }
    if (name == "fourier") {
        count(3);
        const auto bits = integer(0, 1, 6);
        return fourier(bits, state(bits), {}, integer(2, 0, 1));
    }
    if (name == "phase-estimation" || name == "amplitude-estimation") {
        count(2);
        const auto bits = integer(0, 1, 6);
        const auto value = range(1, 0, 1);
        return name == "phase-estimation" ? phaseEstimation(bits, value) : amplitudeEstimation(bits, value);
    }
    if (name == "teleportation") {
        count(2);
        return teleportation(range(0, -tau, tau), range(1, -tau, tau));
    }
    if (name == "superdense") {
        count(1);
        return superdenseCoding(integer(0, 0, 3));
    }
    if (name == "entanglement-swapping") {
        count(1);
        return entanglementSwapping(integer(0, 0, 1) == 0 ? Basis::Z : Basis::X);
    }
    if (name == "bit-flip-code" || name == "phase-flip-code") {
        count(3);
        const auto fault = integer(2, -1, 2);
        return repetitionCode(name == "phase-flip-code", range(0, -tau, tau), range(1, -tau, tau),
            fault < 0 ? std::nullopt : std::optional<Qubit>(fault));
    }
    if (name == "simon") {
        count(2);
        const auto bits = integer(0, 1, 4);
        const auto period = state(bits);
        if (period == 0) throw std::invalid_argument("Hidden period must be nonzero");
        std::vector<std::size_t> table(std::size_t{1} << bits);
        for (std::size_t x = 0; x < table.size(); ++x) table[x] = std::min(x, x ^ period);
        return simon(table);
    }
    if (name == "approximate-qft") {
        count(3);
        const auto bits = integer(0, 1, 6);
        return fourier(bits, state(bits), integer(2, 0, 5));
    }
    if (name == "amplification") {
        count(2);
        return amplitudeAmplification(range(0, 0, 1), integer(1, 0, 16));
    }
    if (name == "counting") {
        count(3);
        const auto bits = integer(0, 1, 3);
        std::vector<std::size_t> marked(integer(1, 0, 1 << bits));
        for (std::size_t index = 0; index < marked.size(); ++index) marked[index] = index;
        return quantumCounting(bits, marked, integer(2, 1, 4));
    }
    if (name == "order-finding") {
        count(2);
        return orderFinding(integer(0, 2, 11), 15, integer(1, 2, 6));
    }
    if (name == "shor-factor") {
        count(2);
        return orderFinding(integer(0, 2, 11), 15, integer(1, 2, 6));
    }
    if (name == "discrete-log") {
        count(1);
        return discreteLogCircuit(2, integer(0, 1, 4), 5, 4);
    }
    if (name == "hidden-subgroup") {
        count(1);
        const auto period = integer(0, 1, 8);
        if (8 % period != 0) throw std::invalid_argument("Period must divide 8");
        std::vector<std::size_t> labels(8);
        for (std::size_t x = 0; x < labels.size(); ++x) labels[x] = x % period;
        return cyclicHiddenSubgroup(labels);
    }
    if (name == "hhl") {
        count(2);
        const auto angle = range(0, -tau, tau);
        auto circuit = hhlCircuit({1, 0, 2}, {std::cos(angle), std::sin(angle)}, integer(1, 2, 6));
        circuit.classicalBits = 1;
        circuit.instructions.push_back({Measurement{circuit.qubits - 1, 0}});
        return circuit;
    }
    if (name == "trotter") {
        count(3);
        const auto order = integer(2, 1, 4);
        if (order == 3) throw std::invalid_argument("Trotter order must be 1, 2, or 4");
        return hamiltonianEvolution(1, {{1, {{0, Pauli::X}}}, {1, {{0, Pauli::Z}}}},
            range(0, -tau, tau), integer(1, 1, 12), order == 1 ? ProductFormula::First :
            order == 2 ? ProductFormula::Second : ProductFormula::Fourth);
    }
    if (name == "discrete-walk") {
        count(3);
        const auto bits = integer(0, 1, 4);
        return discreteCycleWalk(bits, state(bits), integer(2, 1, 12));
    }
    if (name == "continuous-walk") {
        count(3);
        return continuousGraphWalk(3, {{0, 1, 1}, {1, 2, 1}}, integer(0, 0, 2),
            range(1, 0, 4), integer(2, 1, 12));
    }
    if (name == "walk-search") {
        count(3);
        const auto bits = integer(0, 1, 2);
        return completeGraphWalkSearch(bits, state(bits), integer(2, 1, 48));
    }
    if (name == "vqe") {
        count(2);
        const auto initial = range(0, -tau, tau);
        return vqe(2, {{1, {{0, Pauli::Z}, {1, Pauli::Z}}}}, {initial, 0, initial, 0}, integer(1, 1, 32)).circuit;
    }
    if (name == "ucc-vqe") {
        count(2);
        return singleExcitationVqe({{1, {{0, Pauli::Z}}}}, range(0, -tau, tau), integer(1, 1, 32)).circuit;
    }
    if (name == "qaoa") {
        count(3);
        return maxCut(3, {{0, 1, 1}, {1, 2, 1}, {0, 2, 1}},
            {range(0, -tau, tau), range(1, -tau, tau)}, integer(2, 1, 32)).circuit;
    }
    if (name == "bb84") {
        count(4);
        const auto basis = [](int value) { return value == 0 ? Basis::Z : Basis::X; };
        const auto intercept = integer(3, -1, 1);
        return bb84Round(integer(0, 0, 1), basis(integer(1, 0, 1)), basis(integer(2, 0, 1)),
            intercept < 0 ? std::nullopt : std::optional<Basis>(basis(intercept)));
    }
    if (name == "secret-sharing") {
        count(1);
        return ghzSecretSharing(integer(0, 0, 1), {});
    }
    if (name == "repeater") {
        count(2);
        return quantumRepeater(integer(0, 1, 4), integer(1, 0, 1) == 0 ? Basis::Z : Basis::X);
    }
    if (name == "cluster-rotation") {
        count(3);
        return clusterRotation(range(0, -tau, tau), range(1, -tau, tau), range(2, -tau, tau));
    }
    if (name == "magic-injection") {
        count(2);
        return magicStateInjection(range(0, -tau, tau), range(1, -tau, tau));
    }
    if (name == "adapt-vqe") {
        count(1);
        return adaptiveVqe({1, 0}, {{1, {{0, Pauli::X}}}}, {{{0, Pauli::Y}}, {{0, Pauli::Z}}}, integer(0, 1, 3)).variational.circuit;
    }
    if (name == "deflation") {
        count(2);
        return deflatedVqe(1, {{1, {{0, Pauli::Z}}}}, {1, 0, {{GateOperation{Gate::X, {0}}}}}, 3, {range(0, -tau, tau), 0}, integer(1, 1, 32)).circuit;
    }
    if (name == "max-sat") {
        count(3);
        return maxSat(2, {{{0, true}}, {{1, false}}, {{0, true}, {1, true}}}, {range(0, -tau, tau), range(1, -tau, tau)}, integer(2, 1, 32)).circuit;
    }
    if (name == "alternating") {
        count(3);
        return alternatingFixedWeight(3, 1, {0, 1, 2, 0, 3, 0, 0, 0}, {range(0, -tau, tau), range(1, -tau, tau)}, integer(2, 1, 32)).circuit;
    }
    if (name == "adiabatic") {
        count(2);
        return adiabaticOptimization(2, {{1, {{0, Pauli::Z}, {1, Pauli::Z}}}}, range(0, 0.1, 8), integer(1, 1, 24));
    }
    if (name == "interaction") {
        count(2);
        return interactionPicture(1, {{1, {{0, Pauli::Z}}}}, {{1, {{0, Pauli::X}}}}, range(0, -tau, tau), integer(1, 1, 16));
    }
    if (name == "qnn") {
        count(3);
        return quantumNeuralNetwork({range(0, -tau, tau)}, {range(1, -tau, tau), range(2, -tau, tau)});
    }
    if (name == "qcnn") {
        count(2);
        return convolutionalNetwork({range(0, -tau, tau), range(1, -tau, tau)}, {0.35, 0.7, 0.5, 0.9});
    }
    if (name == "distributed") {
        count(4);
        return distributedCnot(range(0, -tau, tau), range(1, -tau, tau), range(2, -tau, tau), range(3, -tau, tau));
    }
    if (name == "surgery") {
        count(4);
        return latticeSurgeryCnot(range(0, -tau, tau), range(1, -tau, tau), range(2, -tau, tau), range(3, -tau, tau));
    }
    if (name == "cat-syndrome") {
        count(1);
        const auto fault = integer(0, -1, 1);
        return verifiedCatSyndrome({2, 0}, {{0, Pauli::Z}, {1, Pauli::Z}}, fault < 0 ? std::nullopt : std::optional<std::size_t>(fault));
    }
    throw std::invalid_argument("Unknown algorithm example");
}

template<typename Values>
void writeList(std::ostream& out, const Values& values) {
    out << '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first) out << ',';
        first = false;
        out << value;
    }
    out << ']';
}

std::string describeCircuit(const Circuit& circuit) {
    if (circuit.instructions.size() > workshopMaxSteps)
        throw std::invalid_argument("This configuration exceeds the editor's 2000-step limit");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << "{\"qubits\":" << circuit.qubits << ",\"classicalBits\":" << circuit.classicalBits
        << ",\"steps\":[";
    bool first = true;
    for (const auto& instruction : circuit.instructions) {
        if (!first) out << ',';
        first = false;
        if (const auto* gate = std::get_if<GateOperation>(&instruction.operation)) {
            out << "{\"gate\":" << quote(gateDefinition(gate->gate).name) << ",\"targets\":";
            writeList(out, gate->targets);
            out << ",\"controls\":";
            writeList(out, gate->controls);
            out << ",\"angles\":";
            writeList(out, gate->parameters);
            out << ",\"markedInputs\":";
            writeList(out, gate->markedInputs);
            if (!gate->reflectionAxis.empty()) {
                out << ",\"axis\":[";
                bool firstAxis = true;
                for (const auto value : gate->reflectionAxis) {
                    if (!firstAxis) out << ',';
                    firstAxis = false;
                    out << '[' << value.real() << ',' << value.imag() << ']';
                }
                out << ']';
            }
        } else if (const auto* measurement = std::get_if<Measurement>(&instruction.operation)) {
            out << "{\"gate\":\"Measure\",\"targets\":[" << measurement->qubit
                << "],\"measurementBit\":" << measurement->destination;
        } else {
            out << "{\"gate\":\"Reset\",\"targets\":[" << std::get<Reset>(instruction.operation).qubit << ']';
        }
        if (instruction.condition) {
            out << ",\"conditionBit\":" << instruction.condition->bit
                << ",\"conditionValue\":" << (instruction.condition->equals ? "true" : "false");
        }
        out << '}';
    }
    out << "]}";
    return out.str();
}

std::string simulate(JNIEnv* env, jint width, jint classicalWidth, jstring backendName,
    jint shots, jstring seed, jdoubleArray noise, jobjectArray names, jobjectArray targets,
    jobjectArray controls, jobjectArray angles, jobjectArray marks, jobjectArray axes, jintArray measurementBits, jintArray conditions,
    jboolean includeState, jstring example, jdoubleArray exampleParameters, jboolean validateOnly, jintArray retained, jstring branch, jlong cancellation, jboolean forceCpu, jboolean preferVulkan, jboolean explicitGles, jlong memoryBudgetBytes, jdouble mpsTruncation, jint cpuWorkers) {
    const auto entered = std::chrono::steady_clock::now();
    if (width < 1 || width > 128 || classicalWidth < 0 || classicalWidth > 128 ||
        shots < 1 || shots > 100000 || !names || !targets || !controls || !angles ||
        !measurementBits || !conditions || !marks || !axes) {
        throw std::invalid_argument("Invalid register width, shot count, or circuit data");
    }
    const auto size = env->GetArrayLength(names);
    if (size > workshopMaxSteps || env->GetArrayLength(targets) != size || env->GetArrayLength(controls) != size ||
        env->GetArrayLength(angles) != size || env->GetArrayLength(marks) != size || env->GetArrayLength(axes) != size || env->GetArrayLength(measurementBits) != size ||
        env->GetArrayLength(conditions) != size) {
        throw std::invalid_argument("Invalid circuit operation arrays");
    }
    Circuit circuit{static_cast<std::size_t>(width), static_cast<std::size_t>(classicalWidth)};
    ShotOptions options{static_cast<std::size_t>(shots)};
    if (auto* control = reinterpret_cast<SimulationRunControl*>(cancellation)) {
        options.cancellation = &control->cancelled;
        options.progress = &control->progress;
        options.pause = &control->pause;
    }
    options.checkCancellation();
    options.backend = readBackend(readString(env, backendName));
    if (!std::isfinite(mpsTruncation) || mpsTruncation < 0 || mpsTruncation >= 1)
        throw std::invalid_argument("MPS truncation tolerance must be in [0, 1).");
    options.mps.truncationThreshold = mpsTruncation;
    if (cpuWorkers < 1 || cpuWorkers > 4)
        throw std::invalid_argument("CPU worker count must be between one and four.");
    options.stateVectorThreads = static_cast<unsigned>(cpuWorkers);
#ifdef QUBITICA_ANDROID_ACCELERATION
    options.preferGpu = !forceCpu && !preferVulkan &&
                        (explicitGles || (!includeState && options.backend == SimulationBackend::StateVector));
#endif
    switch (options.backend) {
        case SimulationBackend::StateVector: options.qubitLimit = 20; break;
        case SimulationBackend::Stabilizer: options.qubitLimit = 128; break;
        case SimulationBackend::DensityMatrix: options.qubitLimit = 10; break;
        case SimulationBackend::Mps: options.qubitLimit = 64; break;
    }
    options.preferVulkan = preferVulkan;
    std::string gpuFailureReason;
    if (preferVulkan || explicitGles) options.gpuFailureReason = &gpuFailureReason;
    constexpr std::size_t visibleOutcomes = 256;
    options.maxExactOutcomes = visibleOutcomes;
    if (seed) {
        const auto input = readString(env, seed);
        std::uint64_t value;
        const auto end = input.data() + input.size();
        const auto parsed = std::from_chars(input.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            throw std::invalid_argument("Seed must be an unsigned 64-bit integer");
        }
        options.seed = value;
    }
    constexpr jsize noiseChannels = 7;
    if (!noise || env->GetArrayLength(noise) != noiseChannels) {
        throw std::invalid_argument("Invalid simulator noise settings");
    }
    jdouble probabilities[noiseChannels]{};
    env->GetDoubleArrayRegion(noise, 0, noiseChannels, probabilities);
    if (env->ExceptionCheck()) {
        throw std::runtime_error("Could not read simulator noise settings");
    }
    options.noise = {probabilities[0], probabilities[1], probabilities[2], probabilities[3],
                     probabilities[4], probabilities[5], probabilities[6]};
    if (example) {
        circuit = algorithmExample(readString(env, example), algorithmValues(env, exampleParameters));
    }
    const auto& catalog = gateCatalog();
    for (jsize i = 0; i < size; ++i) {
        const auto item = static_cast<jstring>(env->GetObjectArrayElement(names, i));
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read gate name");
        const auto name = readString(env, item);
        env->DeleteLocalRef(item);
        const auto readIndices = [&](jobjectArray rows, jsize limit, jint upper) {
            const auto array = static_cast<jintArray>(env->GetObjectArrayElement(rows, i));
            if (env->ExceptionCheck()) throw std::runtime_error("Could not read wire list");
            if (!array || env->GetArrayLength(array) > limit) {
                throw std::invalid_argument("Invalid wire list");
            }
            std::vector<jint> raw(env->GetArrayLength(array));
            if (!raw.empty()) env->GetIntArrayRegion(array, 0, raw.size(), raw.data());
            env->DeleteLocalRef(array);
            if (env->ExceptionCheck() || std::any_of(raw.begin(), raw.end(),
                [upper](jint value) { return value < 0 || (upper > 0 && value >= upper); })) {
                throw std::invalid_argument("Qubit index is outside the circuit");
            }
            return std::vector<Qubit>(raw.begin(), raw.end());
        };
        auto targetWires = readIndices(targets, width, width);
        auto controlWires = readIndices(controls, width, width);
        const auto array = static_cast<jdoubleArray>(env->GetObjectArrayElement(angles, i));
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read gate parameters");
        if (!array || env->GetArrayLength(array) > 7) {
            throw std::invalid_argument("Invalid gate parameter list");
        }
        std::vector<double> parameters(env->GetArrayLength(array));
        if (!parameters.empty()) env->GetDoubleArrayRegion(array, 0, parameters.size(), parameters.data());
        env->DeleteLocalRef(array);
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read gate parameters");
        jint destination, encodedCondition;
        env->GetIntArrayRegion(measurementBits, i, 1, &destination);
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read measurement destination");
        env->GetIntArrayRegion(conditions, i, 1, &encodedCondition);
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read circuit operation");

        if (encodedCondition < -1 || encodedCondition >= 2 * classicalWidth ||
            (encodedCondition >= 0 && name == "Measure")) {
            throw std::invalid_argument("Invalid classical condition at step " + std::to_string(i + 1));
        }
        std::optional<Condition> condition;
        if (encodedCondition >= 0) {
            condition = Condition{static_cast<ClassicalBit>(encodedCondition / 2), encodedCondition % 2 != 0};
        }
        if (name == "Measure" || name == "Reset") {
            if (targetWires.size() != 1 || !controlWires.empty() || !parameters.empty() ||
                (name == "Measure" ? destination < 0 || destination >= classicalWidth : destination != -1)) {
                throw std::invalid_argument("Invalid measurement or reset at step " + std::to_string(i + 1));
            }
            if (name == "Measure") {
                circuit.instructions.push_back({Measurement{targetWires.front(), static_cast<ClassicalBit>(destination)}});
            } else {
                circuit.instructions.push_back({Reset{targetWires.front()}, condition});
            }
            continue;
        }
        const auto definition = std::find_if(catalog.begin(), catalog.end(), [&](const auto& gate) {
            return name == gate.name;
        });
        if (definition == catalog.end() || destination != -1 || targetWires.empty() ||
            (definition->targets && targetWires.size() != definition->targets) ||
            controlWires.size() < definition->minimumControls || controlWires.size() > definition->maximumControls ||
            parameters.size() != definition->parameters || std::any_of(parameters.begin(), parameters.end(),
                [](double value) { return !std::isfinite(value); })) {
            throw std::invalid_argument("Invalid operation at step " + std::to_string(i + 1));
        }
        GateOperation operation{definition->gate, std::move(targetWires), std::move(controlWires), std::move(parameters)};
        operation.markedInputs = readIndices(marks, 4096, 0);
        const auto axis = static_cast<jdoubleArray>(env->GetObjectArrayElement(axes, i));
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read reflection axis");
        if (!axis || env->GetArrayLength(axis) > 512 || env->GetArrayLength(axis) % 2 != 0) {
            throw std::invalid_argument("Invalid reflection axis");
        }
        std::vector<double> components(env->GetArrayLength(axis));
        if (!components.empty()) env->GetDoubleArrayRegion(axis, 0, components.size(), components.data());
        env->DeleteLocalRef(axis);
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read reflection axis");
        for (std::size_t j = 0; j < components.size(); j += 2) {
            operation.reflectionAxis.emplace_back(components[j], components[j + 1]);
        }
        const auto compatibility = gateCompatibility(options.backend, operation, circuit.qubits);
        if (!compatibility.supported) {
            throw std::invalid_argument("Step " + std::to_string(i + 1) + ": " + compatibility.rejection);
        }
        circuit.instructions.push_back({std::move(operation), condition});
    }

    if (validateOnly) {
        validateShotConfiguration(circuit, options);
        return "{\"valid\":true}";
    }
    const auto branchLabel = includeState && branch ? readString(env, branch) : std::string{};
    const bool hasRetained = includeState && retained && env->GetArrayLength(retained) > 0;
    const auto fullStateLimit = options.backend == SimulationBackend::DensityMatrix ? 4U : 8U;
    const auto estimatedBytes = [&] {
        validateShotConfiguration(circuit, options);
        const auto width = circuit.qubits;
        constexpr std::uint64_t mib = 1024u * 1024u;
        std::uint64_t workspace = 0;
        switch (options.backend) {
            case SimulationBackend::StateVector:
                workspace = (std::uint64_t{1} << width) * ((options.preferGpu || options.preferVulkan) ? 80 : 64);
                break;
            case SimulationBackend::DensityMatrix:
                workspace = (std::uint64_t{1} << (2 * width)) * 64;
                break;
            case SimulationBackend::Stabilizer:
                workspace = 32 * (2 * width + 1) * ((2 * width + 63) / 64);
                break;
            case SimulationBackend::Mps:
                workspace = 96 * mib + width * 2 * 64 * 64 * 16;
                break;
        }
        return workspace + 24 * mib + 128 * options.shots;
    }();
    const auto memoryBudget = static_cast<std::uint64_t>(std::max<jlong>(0, memoryBudgetBytes));
    const SimulationMemoryReservation memory(estimatedBytes, memoryBudget, options);
    options.captureTerminalState = includeState && branchLabel.empty() &&
        (hasRetained || circuit.qubits <= fullStateLimit);
    const auto started = std::chrono::steady_clock::now();
    const auto result = runShots(circuit, options);
    options.reportProgress(-3);
    const auto sampled = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(sampled - started).count();

    using CountEntry = decltype(result.counts)::value_type;
    std::vector<const CountEntry*> display;
    display.reserve(result.counts.size());
    for (const auto& entry : result.counts) display.push_back(&entry);
    if (display.size() > visibleOutcomes) {
        std::partial_sort(display.begin(), display.begin() + visibleOutcomes, display.end(),
            [](const auto* left, const auto* right) {
                if (left->second != right->second) return left->second > right->second;
                return left->first < right->first;
            });
        display.resize(visibleOutcomes);
    }
    std::size_t shownShots = 0;
    for (const auto* entry : display) shownShots += entry->second;
    std::ostringstream response;
    response.imbue(std::locale::classic());
    response << std::setprecision(std::numeric_limits<double>::max_digits10);
    const bool classicalReadout = std::any_of(circuit.instructions.begin(), circuit.instructions.end(),
        [](const auto& instruction) { return std::holds_alternative<Measurement>(instruction.operation); });
    struct rusage usage {};
    const auto peakProcessKiB = getrusage(RUSAGE_SELF, &usage) == 0 ? usage.ru_maxrss : 0;
    response << "{\"seed\":\"" << result.seed << "\",\"qubits\":" << circuit.qubits
             << ",\"classicalReadout\":" << (classicalReadout ? "true" : "false")
             << ",\"elapsedMillis\":" << elapsed
             << ",\"estimatedBytes\":" << estimatedBytes
             << ",\"peakProcessKiB\":" << peakProcessKiB
             << ",\"usedGpu\":" << (result.usedGpu ? "true" : "false")
             << ",\"usedVulkan\":" << (result.usedVulkan ? "true" : "false")
             << ",\"omittedOutcomes\":" << result.counts.size() - display.size()
             << ",\"omittedShots\":" << options.shots - shownShots
             << ",\"counts\":{";
    bool first = true;
    for (const auto* entry : display) {
        const auto& [outcome, count] = *entry;
        if (!first) response << ',';
        first = false;
        response << quote(outcome) << ':' << count;
    }
    response << '}';
    if ((preferVulkan || explicitGles) && !result.usedGpu && gpuFailureReason.empty()) {
        if (explicitGles && options.backend == SimulationBackend::StateVector && circuit.qubits < 14)
            gpuFailureReason = "OpenGL ES State vector acceleration requires at least 14 qubits.";
        else
            gpuFailureReason = "The selected GPU path is unavailable for this circuit or device.";
    }
    if (!gpuFailureReason.empty()) response << ",\"gpuFallbackReason\":" << quote(gpuFailureReason);
    if (result.exactProbabilities) {
        response << ",\"probabilities\":{";
        bool firstProbability = true;
        for (const auto& [outcome, probability] : *result.exactProbabilities) {
            if (!firstProbability) response << ',';
            firstProbability = false;
            response << quote(outcome) << ':' << probability;
        }
        response << '}';
    }
    if (const auto& stats = result.mpsStatistics) {
        response << ",\"peakBondDimension\":" << stats->peakBondDimension
                 << ",\"discardedWeight\":" << stats->discardedWeight;
    }
    if (const auto& stats = result.stabilizerStatistics) {
        response << ",\"tableauBytes\":" << stats->tableauBytes
                 << ",\"randomMeasurements\":" << stats->randomMeasurements
                 << ",\"deterministicMeasurements\":" << stats->deterministicMeasurements;
    }
    if (result.mpsStatistics) response << ",\"peakMpsBytes\":" << result.peakMpsBytes;
    options.checkCancellation();
    std::chrono::steady_clock::duration snapshot{};
    if (includeState) {
        const auto snapshotStarted = std::chrono::steady_clock::now();
        SnapshotSelection selection;
        const auto length = retained ? env->GetArrayLength(retained) : 0;
        if (length > 4) throw std::invalid_argument("Choose up to four retained qubits");
        std::vector<jint> raw(length);
        if (length) env->GetIntArrayRegion(retained, 0, length, raw.data());
        if (env->ExceptionCheck()) throw std::runtime_error("Could not read retained qubits");
        for (const auto wire : raw) {
            if (wire < 0 || std::find(selection.retained.begin(), selection.retained.end(), wire) != selection.retained.end())
                throw std::invalid_argument("Retained qubits must be distinct and nonnegative");
            selection.retained.push_back(static_cast<Qubit>(wire));
        }
        selection.branch = branchLabel;
        writeState(response, circuit, options, selection, result);
        snapshot = std::chrono::steady_clock::now() - snapshotStarted;
    }
    const auto responseReady = std::chrono::steady_clock::now();
    const auto nanos = [](auto duration) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
    };
    response << ",\"timing\":{\"preparation\":" << nanos(started - entered)
             << ",\"shots\":" << nanos(sampled - started)
             << ",\"snapshot\":" << nanos(snapshot)
             << ",\"response\":" << nanos(responseReady - sampled - snapshot) << "}}";
    options.checkCancellation();
    return response.str();
}
jstring jniString(JNIEnv* env, const char* value) noexcept {
    return env->ExceptionCheck() ? nullptr : env->NewStringUTF(value);
}

template<typename Work>
jstring jniResponse(JNIEnv* env, Work&& work,
                    const char* allocationFailure = "{\"error\":\"Native allocation failed\"}") noexcept {
    try {
        return work();
    } catch (const SimulationCancelled&) {
        return jniString(env, "{\"cancelled\":true}");
    } catch (const std::bad_alloc&) {
        return jniString(env, allocationFailure);
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) return nullptr;
        try {
            return jniString(env, ("{\"error\":" + quote(error.what()) + "}").c_str());
        } catch (const std::bad_alloc&) {
            return jniString(env, allocationFailure);
        } catch (...) {
            return jniString(env, "{\"error\":\"Native simulation failed\"}");
        }
    } catch (...) {
        return jniString(env, "{\"error\":\"Native simulation failed\"}");
    }
}

} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_kdei_qubitica_LocalSimulator_runNative(JNIEnv* env, jobject, jint qubits, jint classicalBits,
    jstring backend, jint shots, jstring seed, jdoubleArray noise, jobjectArray names,
    jobjectArray targets, jobjectArray controls, jobjectArray angles, jobjectArray marks, jobjectArray axes, jintArray measurementBits,
    jintArray conditions, jboolean includeState, jstring example, jdoubleArray exampleParameters, jboolean validateOnly, jintArray retained, jstring branch, jlong cancellation, jboolean forceCpu, jboolean preferVulkan, jboolean explicitGles, jlong memoryBudgetBytes, jdouble mpsTruncation, jint cpuWorkers) {
    return jniResponse(env, [&] {
        return jniString(env, simulate(env, qubits, classicalBits, backend, shots, seed, noise, names,
            targets, controls, angles, marks, axes, measurementBits, conditions, includeState, example, exampleParameters, validateOnly, retained, branch, cancellation, forceCpu, preferVulkan, explicitGles, memoryBudgetBytes, mpsTruncation, cpuWorkers).c_str());
    }, "{\"allocationFailed\":true}");
}


namespace {
struct FockExample { const char* id; FockGate gate; bool twoModes; };
constexpr FockExample fockExamples[] = {
    {"beam-splitter", FockGate::BeamSplitter, true},
    {"displacement", FockGate::Displacement, false},
    {"rotation", FockGate::Rotation, false},
    {"squeezing", FockGate::Squeezing, false},
    {"two-mode-squeezing", FockGate::TwoModeSqueezing, true},
    {"cv-cz", FockGate::ControlledZ, true},
    {"sum", FockGate::Sum, true},
    {"cubic-phase", FockGate::CubicPhase, false},
    {"kerr", FockGate::Kerr, false},
    {"parity", FockGate::Parity, false},
    {"photon-addition", FockGate::PhotonAddition, false},
    {"photon-subtraction", FockGate::PhotonSubtraction, false}
};

void specialValues(std::ostream& output, const std::vector<std::complex<double>>& values,
                   std::size_t radix, std::size_t digits, double weight) {
    output << "{\"weight\":" << weight << ",\"states\":[";
    for (std::size_t index = 0; index < values.size(); ++index) {
        std::string label(digits, '0');
        auto occupation = index;
        for (std::size_t digit = digits; digit != 0; --digit) {
            label[digit - 1] = static_cast<char>('0' + occupation % radix);
            occupation /= radix;
        }
        if (index) output << ',';
        output << '[' << quote(label) << ',' << values[index].real() << ',' << values[index].imag() << ']';
    }
    output << "]}";
}

std::string specialOperation(std::string_view id, jint cutoff, jint first, jint second,
    jdouble strength, jdouble phase, std::string_view paulis, bool branchA, bool branchB) {
    if (!std::isfinite(strength) || !std::isfinite(phase)) {
        throw std::invalid_argument("Enter finite parameters");
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (const auto& example : fockExamples) {
        if (id != example.id) continue;
        if (cutoff < 2 || cutoff > 8 || first < 0 || first >= cutoff ||
            (example.twoModes && (second < 0 || second >= cutoff))) {
            throw std::invalid_argument("Occupations must fit the selected Fock cutoff");
        }
        std::vector<std::size_t> occupations{static_cast<std::size_t>(first)};
        std::vector<std::size_t> modes{0};
        if (example.twoModes) {
            occupations.push_back(static_cast<std::size_t>(second));
            modes.push_back(1);
        }
        FockState state(modes.size(), cutoff);
        state.prepareNumberState(occupations);
        const auto weight = state.apply({example.gate, modes, strength, phase});
        specialValues(output, state.amplitudes(), cutoff, modes.size(), weight);
        return output.str();
    }

    if (first < 0 || first > 1 || second < 0 || second > 1) {
        throw std::invalid_argument("Initial qubit values must be zero or one");
    }
    const auto width = id == "syndrome" ? 3U : 2U;
    StateVector state(width);
    if (first) state.apply({Gate::X, {0}});
    if (second && id != "magic") state.apply({Gate::X, {1}});
    double weight = 1;
    if (id == "fusion") {
        weight = fuseBell(state, 0, 1, branchA, branchB);
    } else if (id == "magic") {
        state.apply({Gate::H, {1}});
        state.apply({Gate::T, {1}});
        weight = injectMagicT(state, 0, 1, branchA);
    } else if (id == "stabilizer" || id == "syndrome") {
        if (paulis.size() != 2) throw std::invalid_argument("Choose one Pauli per data qubit");
        std::vector<PauliTerm> check;
        for (Qubit wire = 0; wire < paulis.size(); ++wire) {
            switch (paulis[wire]) {
                case 'I': break;
                case 'X': check.push_back({wire, Pauli::X}); break;
                case 'Y': check.push_back({wire, Pauli::Y}); break;
                case 'Z': check.push_back({wire, Pauli::Z}); break;
                default: throw std::invalid_argument("Unknown Pauli");
            }
        }
        if (!check.empty()) {
            if (id == "stabilizer") applyStabilizer(state, check);
            else extractSyndrome(state, check, 2);
        }
    } else {
        throw std::invalid_argument("Unknown special operation");
    }
    specialValues(output, state.amplitudes(), 2, width, weight);
    return output.str();
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_kdei_qubitica_SpecialSimulator_runNative(JNIEnv* env, jobject, jstring id, jint cutoff,
    jint first, jint second, jdouble strength, jdouble phase, jstring paulis,
    jboolean branchA, jboolean branchB) {
    return jniResponse(env, [&] {
        const auto result = specialOperation(readString(env, id), cutoff, first, second, strength, phase,
                                             readString(env, paulis), branchA, branchB);
        return jniString(env, result.c_str());
    });
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_kdei_qubitica_LocalSimulator_describeNative(JNIEnv* env, jobject, jstring example,
    jdoubleArray parameters) {
    return jniResponse(env, [&] {
        const auto response = describeCircuit(algorithmExample(readString(env, example),
                                                              algorithmValues(env, parameters)));
        return jniString(env, response.c_str());
    });
}

namespace {
std::string runAlgorithmAnalysis(std::string_view name, const std::vector<double>& values, std::uint64_t seed) {
    using namespace qubitica::algorithms;
    const auto count = [&](std::size_t size) {
        if (values.size() != size) throw std::invalid_argument("Wrong number of algorithm inputs");
    };
    const auto parameter = [&](std::size_t index, double min, double max) {
        const auto value = values.at(index);
        if (!std::isfinite(value) || value < min || value > max)
            throw std::invalid_argument("Algorithm input is outside its supported range");
        return value;
    };
    const auto whole = [&](std::size_t index, int min, int max) {
        const auto value = parameter(index, min, max);
        if (value != std::trunc(value)) throw std::invalid_argument("Expected a whole-number input");
        return static_cast<std::size_t>(value);
    };
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(8);
    const std::vector<WeightedEdge> graph{{0, 1, 1}, {1, 2, 2}, {2, 3, 1}, {0, 3, 4}};
    const auto items = [&] {
        std::vector<std::int64_t> data;
        for (std::size_t index = 0; index < 4; ++index) {
            const auto value = parameter(index, -100, 100);
            if (value != std::trunc(value)) throw std::invalid_argument("Expected integer table entries");
            data.push_back(static_cast<std::int64_t>(value));
        }
        return data;
    };
    const auto writeCollision = [&](const std::optional<Collision>& hit) {
        if (hit) out << "Matching indices (zero-based): " << hit->first << ", " << hit->second;
        else out << "No repeated value found in the search budget.";
    };
    const auto matrix = [&](const RealMatrix2& result) {
        out << "[" << result[0] << ", " << result[1] << "]\n[" << result[2] << ", " << result[3] << "]";
    };
    const auto key = [&](const Bb84Result& result) {
        out << "Sifted bits: " << result.aliceKey.size() << "\nMismatches: " << result.errors;
        if (!result.aliceKey.empty()) out << "\nError rate: " << static_cast<double>(result.errors) / result.aliceKey.size();
    };
    const auto spectral = [&](const std::vector<SpectralComponent>& components) {
        out << "Value · probability";
        for (const auto& item : components) out << "\n" << item.value << " · " << item.probability;
    };
    const auto qec = [&](QuantumCode code, Qubit wire, std::size_t pauli) {
        const auto reference = encode(code, 0.8, 0.3);
        auto faulty = reference;
        faulty.apply({std::array<Gate, 3>{Gate::X, Gate::Y, Gate::Z}.at(pauli), {wire}});
        const auto recovered = correct(code, faulty, seed);
        const auto& target = reference.amplitudes();
        const auto& actual = recovered.state.amplitudes();
        std::complex<double> overlap{};
        for (std::size_t i = 0; i < target.size(); ++i) overlap += std::conj(target[i]) * actual[i];
        out << "Syndrome: " << recovered.syndrome << "\nRecovered-state fidelity: " << std::norm(overlap);
    };
    const std::vector<DecoderEdge> decoderEdges{{0,1,1},{1,2,1},{2,3,1},{3,0,1}};
    const auto decoderSyndrome = [&](std::size_t index) {
        std::vector<bool> faults(decoderEdges.size());
        faults[index] = true;
        return graphSyndrome(4, decoderEdges, faults);
    };
    const auto decoder = [&](const DecoderResult& result) {
        out << "Syndrome satisfied: " << (result.satisfied ? "yes" : "no") << "\nCorrection bits: ";
        for (bool fault : result.faults) out << (fault ? 1 : 0);
    };
    if (name == "minimum") {
        count(4);
        const auto result = quantumExtremum({parameter(0, -100, 100), parameter(1, -100, 100), parameter(2, -100, 100)}, Extremum::Minimum, whole(3, 1, 512), seed);
        out << "Minimum candidate: " << result.value << "\nTable index: " << result.index << "\nOracle queries: " << result.oracleQueries;
    }     else if (name == "maximum") {
        count(4);
        const auto result = quantumExtremum({parameter(0, -100, 100), parameter(1, -100, 100), parameter(2, -100, 100)}, Extremum::Maximum, whole(3, 1, 512), seed);
        out << "Maximum candidate: " << result.value << "\nTable index: " << result.index << "\nOracle queries: " << result.oracleQueries;
    }     else if (name == "pell") {
        count(2);
        const auto result = boundedPellSearch(whole(0, 2, 100), whole(1, 1, 128), 512, seed);
        if (result) out << "x = " << result->x << "\ny = " << result->y;
        else out << "No solution within the search bound.";
    }     else if (name == "iterative") {
        count(3);
        const auto result = iterativeAmplitude(parameter(0, 0, 1), whole(1, 256, 4096), whole(2, 1, 8), 0.05, seed);
        out << "Estimate: " << result.estimate << "\n95% confidence interval: [" << result.lower << ", " << result.upper << "]";
    }     else if (name == "likelihood") {
        count(2);
        out << "Estimate: " << maximumLikelihoodAmplitude(sampleAmplitude(parameter(0, 0, 1), {0, 1, 2, 4, 8}, whole(1, 256, 4096), seed));
    }     else if (name == "faster") {
        count(3);
        out << "Estimate: " << fasterAmplitude(parameter(0, 0, 1), whole(2, 1, 6), whole(1, 256, 4096), seed);
    }     else if (name == "monte-carlo") {
        count(5);
        out << "Estimated mean: " << quantumMean({parameter(0, 0, 1), parameter(1, 0, 1), parameter(2, 0, 1), parameter(3, 0, 1)}, whole(4, 256, 4096), seed);
    }     else if (name == "risk") {
        count(2);
        out << "Estimated tail probability: " << quantumTailRisk({0.1, 0.3, 0.6, 0.9}, parameter(0, 0, 1), whole(1, 256, 4096), seed);
    }     else if (name == "option-price") {
        count(3);
        out << "Estimated discounted payoff: " << quantumCallPrice({80, 100, 120, 140}, parameter(0, 0, 200), parameter(1, 0.01, 1), whole(2, 256, 4096), seed);
    }     else if (name == "purification") {
        count(1);
        const auto result = purifyWernerPair(parameter(0, 0.25, 1));
        out << "Output fidelity: " << result.fidelity << "\nSuccess probability: " << result.success;
    }     else if (name == "distillation") {
        count(2);
        const auto result = distillWernerPairs(parameter(0, 0.25, 1), whole(1, 1, 6));
        out << "Output fidelity: " << result.fidelity << "\nSuccess probability: " << result.success;
    }     else if (name == "magic-distillation") {
        count(1);
        const auto result = distillMagic15(parameter(0, 0, 0.5));
        out << "Acceptance probability: " << result.acceptance << "\nOutput logical error: " << result.logicalError;
    }
    else if (name == "distinctness") {
        count(4);
        writeCollision(johnsonDistinctness(items(), 2, 128, seed));
    }
    else if (name == "collision") {
        count(4);
        writeCollision(collisionSearch(items(), 128, seed));
    }
    else if (name == "matrix-inverse") {
        count(4);
        matrix(quantumMatrixInverse({parameter(0, 0.25, 4), parameter(1, -4, 4), parameter(2, 0.25, 4)}, whole(3, 2, 6)));
    }
    else if (name == "matrix-multiply") {
        count(4);
        matrix(quantumMatrixMultiply({parameter(0, -4, 4), parameter(1, -4, 4), parameter(2, -4, 4), parameter(3, -4, 4)}, {1, 1, 1, -1}));
    }
    else if (name == "least-squares") {
        count(3);
        const auto fit = quantumLeastSquares({{1, 0}, {0, 1}, {1, 1}}, {parameter(0, -4, 4), parameter(1, -4, 4), parameter(2, -4, 4)}, 6);
        out << "Coefficients: " << fit[0] << ", " << fit[1];
    }
    else if (name == "regression") {
        count(2);
        const auto fit = quantumLeastSquares({{1, 0}, {0, 1}, {1, 1}}, {1, 2, 3}, 6);
        out << "Prediction: " << quantumRegressionPredict(fit, {parameter(0, -4, 4), parameter(1, -4, 4)});
    }
    else if (name == "components") {
        count(1);
        std::vector<WeightedEdge> edges{{0, 1, 1}, {2, 3, 1}};
        if (whole(0, 0, 1)) edges.push_back({1, 2, 1});
        const auto result = quantumComponents(4, edges, seed);
        out << "Component IDs for vertices 0–3: "; writeList(out, result);
    }
    else if (name == "triangle") {
        count(1);
        std::vector<WeightedEdge> edges{{0, 1, 1}, {1, 2, 1}, {2, 3, 1}};
        if (whole(0, 0, 1)) edges.push_back({2, 0, 1});
        const auto triangle = triangleSearch(4, edges, 128, seed);
        if (triangle) { out << "Triangle vertices: "; writeList(out, *triangle); }
        else out << "No triangle found in the sample budget.";
    }
    else if (name == "shortest") {
        count(1);
        out << "Distances to vertices 0–3: "; writeList(out, quantumShortestPaths(4, graph, whole(0, 0, 3), 128, seed));
    }
    else if (name == "spanning") {
        count(1);
        auto edges = graph;
        edges.back().weight = parameter(0, 0.25, 4);
        const auto tree = quantumSpanningForest(4, edges, 128, seed);
        double total = 0;
        for (const auto& edge : tree) { out << edge.first << " – " << edge.second << " (" << edge.weight << ")\n"; total += edge.weight; }
        out << "Total weight: " << total;
    }
    else if (name == "pagerank") {
        count(2);
        out << "Scores for vertices 0–2: "; writeList(out, quantumPageRank({{0,1,1},{0,0,1},{1,0,0}}, parameter(0, 0, 0.99), whole(1, 1, 64)));
    }
    else if (name == "b92") {
        count(1);
        key(b92(whole(0, 32, 1024), seed));
    }
    else if (name == "sarg04") {
        count(1);
        key(sarg04(whole(0, 32, 1024), seed));
    }
    else if (name == "six-state") {
        count(2);
        key(sixStateQkd(whole(0, 32, 1024), seed, whole(1, 0, 1) != 0));
    }
    else if (name == "e91") {
        count(1);
        const auto result = e91(whole(0, 32, 1024), seed);
        out << "CHSH: " << result.chsh << "\n"; key(result.key);
    }
    else if (name == "mdi") {
        count(1);
        key(mdiQkd(whole(0, 32, 1024), seed));
    }
    else if (name == "decoy") {
        count(4);
        const auto result = vacuumWeakDecoy(parameter(0, 0, 1), parameter(1, 0, 1), parameter(2, 0, 1), parameter(3, 0, 1));
        out << "Signal gain: " << result.signalGain << "\nWeak gain: " << result.weakGain << "\nSingle-photon yield lower bound: " << result.singlePhotonYieldLower;
    }
    else if (name == "pca") {
        count(2);
        const auto p = parameter(0, 0, 1);
        const auto h = std::sqrt(0.5);
        spectral(quantumPca({p, 1 - p}, {0, 0}, {h, h}, whole(1, 2, 6)));
    }
    else if (name == "singular") {
        count(3);
        const auto h = std::sqrt(0.5);
        spectral(quantumSingularValues({parameter(0, 0.25, 4), 0, 0, parameter(1, 0.25, 4)}, {h, h}, whole(2, 2, 6)));
    }
    else if (name == "anneal") {
        count(2);
        const auto result = annealIsing({1, 1}, {{0, 1, -0.25}}, parameter(0, 1, 24), whole(1, 4, 96), 128, seed);
        out << "Configuration: " << result.configuration << "\nEnergy: " << result.energy;
    }
    else if (name == "szegedy") {
        count(2);
        const auto p = parameter(0, 0, 1);
        const auto result = szegedyWalk({{p, 1 - p}, {1 - p, p}}, whole(1, 0, 32));
        out << "Joint probabilities (00, 01, 10, 11): ";
        writeList(out, std::array<double, 4>{result.probability(0), result.probability(1), result.probability(2), result.probability(3)});
    }
    else if (name == "marked-vertex") {
        count(1);
        std::vector<bool> marked(4);
        marked[whole(0, 0, 3)] = true;
        const auto hit = walkMarkedVertex(4, {{0,1,1},{1,2,1},{2,3,1},{3,0,1}}, marked, 128, seed);
        if (hit) out << "Marked vertex found: " << *hit;
        else out << "No marked vertex found within the search budget.";
    }
    else if (name == "walk-optimize") {
        count(4);
        const std::vector<double> scores{parameter(0, -100, 100), parameter(1, -100, 100), parameter(2, -100, 100), parameter(3, -100, 100)};
        const auto best = walkOptimize(scores, {{0,1,1},{1,2,1},{2,3,1},{3,0,1}}, 128, seed);
        out << "Best vertex found: " << best << "\nScore: " << scores.at(best);
    }
    else if (name == "device-independent") {
        count(1);
        const auto result = deviceIndependentQkd(whole(0, 128, 2048), seed);
        out << "CHSH: " << result.observed.chsh << "\nAsymptotic key fraction: " << result.asymptoticFraction << "\n";
        key(result.observed.key);
    }
    else if (name == "coin-flip") {
        count(1);
        const auto result = quantumCoinFlip(whole(0, 32, 1024), seed);
        out << "Coin outcome: " << result.outcome << "\nAccepted: " << (result.accepted ? "yes" : "no");
    }
    else if (name == "commitment") {
        count(3);
        const auto basis = [&](std::size_t i) { return whole(i, 0, 1) == 0 ? Basis::Z : Basis::X; };
        const auto result = bb84Commitment(whole(2, 32, 1024), basis(0), basis(1), false, seed);
        out << "Compared bits: " << result.compared << "\nDisagreements: " << result.disagreements;
    }
    else if (name == "routing") {
        count(3);
        const auto result = entanglementRoute(3, {{0,1,parameter(0,0,1)},{1,2,parameter(1,0,1)},{0,2,parameter(2,0,1)}}, 0, 2);
        if (!result) out << "No route connects the endpoints.";
        else { out << "Route: "; writeList(out, result->path); out << "\nSuccess probability: " << result->success; }
    }
    else if (name == "five-qubit") {
        count(2);
        qec(QuantumCode::FiveQubit, whole(0, 0, 4), whole(1, 0, 2));
    }
    else if (name == "steane") {
        count(2);
        qec(QuantumCode::Steane, whole(0, 0, 6), whole(1, 0, 2));
    }
    else if (name == "shor-nine") {
        count(2);
        qec(QuantumCode::ShorNine, whole(0, 0, 8), whole(1, 0, 2));
    }
    else if (name == "matching") {
        count(1);
        const auto syndrome = decoderSyndrome(whole(0, 0, 3));
        decoder(matchingDecode(4, decoderEdges, syndrome));
    }
    else if (name == "union-find") {
        count(1);
        const auto syndrome = decoderSyndrome(whole(0, 0, 3));
        decoder(unionFindDecode(4, decoderEdges, syndrome));
    }
    else if (name == "belief") {
        count(1);
        decoder(beliefPropagationDecode({{0,1},{1,2}}, {true,true}, {0.1,0.1,0.1}, whole(0,1,64)));
    }
    else throw std::invalid_argument("Unknown analysis algorithm");
    return out.str();
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_kdei_qubitica_LocalSimulator_runAnalysisNative(JNIEnv* env, jobject, jstring id,
    jdoubleArray parameters, jlong seed) {
    return jniResponse(env, [&] {
        const auto result = runAlgorithmAnalysis(readString(env, id), algorithmValues(env, parameters, 5),
                                                  static_cast<std::uint64_t>(seed));
        return jniString(env, ("{\"result\":" + quote(result) + "}").c_str());
    });
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_kdei_qubitica_SimulationCancellation_createNative(JNIEnv*, jobject) {
    return reinterpret_cast<jlong>(new (std::nothrow) SimulationRunControl);
}

extern "C" JNIEXPORT void JNICALL
Java_com_kdei_qubitica_SimulationCancellation_cancelNative(JNIEnv*, jobject, jlong handle) {
    auto* control = reinterpret_cast<SimulationRunControl*>(handle);
    control->cancelled.store(true, std::memory_order_relaxed);
    control->pause.setPaused(false);
}

extern "C" JNIEXPORT void JNICALL
Java_com_kdei_qubitica_SimulationCancellation_pauseNative(JNIEnv*, jobject, jlong handle, jboolean paused) {
    reinterpret_cast<SimulationRunControl*>(handle)->pause.setPaused(paused);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_kdei_qubitica_SimulationCancellation_progressNative(JNIEnv*, jobject, jlong handle) {
    return reinterpret_cast<SimulationRunControl*>(handle)->progress.load(std::memory_order_relaxed);
}

extern "C" JNIEXPORT void JNICALL
Java_com_kdei_qubitica_SimulationCancellation_releaseNative(JNIEnv*, jobject, jlong handle) {
    delete reinterpret_cast<SimulationRunControl*>(handle);
}
extern "C" JNIEXPORT jstring JNICALL
Java_com_kdei_qubitica_LocalSimulator_nativeVulkanStatus(JNIEnv* env, jobject) {
#ifdef QUBITICA_ANDROID_VULKAN
    try {
        return jniString(env, qubitica::vulkanCapabilityStatus().c_str());
    } catch (...) {
        return jniString(env, "Vulkan capability query failed");
    }
#else
    return env->NewStringUTF("Vulkan is disabled in this build");
#endif
}