#include "protocols.h"

#include "density_matrix.h"
#include "shot_engine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <limits>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

const double pi = std::acos(-1.0);

void apply(Circuit& circuit, Gate gate, Qubit target, std::vector<Qubit> controls = {},
           std::vector<double> angles = {}) {
    circuit.instructions.push_back({GateOperation{gate, {target}, std::move(controls),
                                                   std::move(angles)}});
}

void measure(Circuit& circuit, Qubit wire, ClassicalBit bit) {
    circuit.instructions.push_back({Measurement{wire, bit}});
}

void prepareBell(Circuit& circuit, Qubit first, Qubit second) {
    apply(circuit, Gate::H, first);
    apply(circuit, Gate::CX, second, {first});
}

void basisChange(Circuit& circuit, PolarizationBasis basis, bool inverse) {
    if (basis == PolarizationBasis::Y && inverse) {
        apply(circuit, Gate::Sdg, 0);
    }
    if (basis != PolarizationBasis::Z) {
        apply(circuit, Gate::H, 0);
    }
    if (basis == PolarizationBasis::Y && !inverse) {
        apply(circuit, Gate::S, 0);
    }
}

void addKey(Bb84Result& result, bool sent, bool received) {
    result.aliceKey.push_back(sent);
    result.bobKey.push_back(received);
    result.errors += sent != received;
}

ShotResult sampleBell(double alice, double bob, std::size_t shots, std::uint64_t seed) {
    Circuit circuit{2, 2};
    prepareBell(circuit, 0, 1);
    apply(circuit, Gate::Ry, 0, {}, {-alice});
    apply(circuit, Gate::Ry, 1, {}, {-bob});
    measure(circuit, 0, 0);
    measure(circuit, 1, 1);
    return runShots(circuit, {shots, seed});
}

} // namespace

Bb84Result b92(std::size_t rounds, std::uint64_t seed) {
    if (rounds == 0) {
        throw std::invalid_argument("B92 requires at least one round");
    }
    std::mt19937_64 rng(seed);
    Bb84Result result;
    for (std::size_t i = 0; i < rounds; ++i) {
        const bool bit = (rng() & 1) != 0;
        const bool bobX = (rng() & 1) != 0;
        Circuit circuit{1, 1};
        if (bit) {
            apply(circuit, Gate::H, 0);
        }
        if (bobX) {
            apply(circuit, Gate::H, 0);
        }
        measure(circuit, 0, 0);
        const auto outcome = runShots(circuit, {1, rng()}).counts.begin()->first;
        if (outcome == "1") {
            addKey(result, bit, !bobX);
        }
    }
    return result;
}

Bb84Result sixStateQkd(std::size_t rounds, std::uint64_t seed, bool intercept) {
    if (rounds == 0) {
        throw std::invalid_argument("Six-state QKD requires at least one round");
    }
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<unsigned> choose(0, 2);
    Bb84Result result;
    for (std::size_t round = 0; round < rounds; ++round) {
        const bool bit = (rng() & 1) != 0;
        const auto alice = static_cast<PolarizationBasis>(choose(rng));
        const auto bob = static_cast<PolarizationBasis>(choose(rng));
        Circuit circuit{1, intercept ? 2U : 1U};
        if (bit) {
            apply(circuit, Gate::X, 0);
        }
        basisChange(circuit, alice, false);
        if (intercept) {
            const auto eve = static_cast<PolarizationBasis>(choose(rng));
            basisChange(circuit, eve, true);
            measure(circuit, 0, 1);
            basisChange(circuit, eve, false);
        }
        basisChange(circuit, bob, true);
        measure(circuit, 0, 0);
        const auto outcome = runShots(circuit, {1, rng()}).counts.begin()->first;
        if (alice == bob) {
            addKey(result, bit, outcome.back() == '1');
        }
    }
    return result;
}

BellKeyResult e91(std::size_t shots, std::uint64_t seed) {
    if (shots == 0) {
        throw std::invalid_argument("E91 requires shots for each basis setting");
    }
    std::mt19937_64 rng(seed);
    BellKeyResult result{};
    for (unsigned a = 0; a < 2; ++a) {
        for (unsigned b = 0; b < 2; ++b) {
            const auto data = sampleBell(a * pi / 2, b == 0 ? pi / 4 : -pi / 4, shots, rng());
            double correlation = 0;
            for (const auto& [bits, count] : data.counts) {
                correlation += (bits[0] == bits[1] ? 1.0 : -1.0) * count / shots;
            }
            result.chsh += a == 1 && b == 1 ? -correlation : correlation;
        }
    }
    const auto key = sampleBell(0, 0, shots, rng());
    for (const auto& [bits, count] : key.counts) {
        for (std::size_t index = 0; index < count; ++index) {
            addKey(result.key, bits[1] == '1', bits[0] == '1');
        }
    }
    // Histograms have no chronology. Shuffle paired key data together for an ordered sample.
    for (std::size_t index = result.key.aliceKey.size(); index > 1; --index) {
        const auto other = std::uniform_int_distribution<std::size_t>(0, index - 1)(rng);
        const bool a = result.key.aliceKey[index - 1];
        const bool b = result.key.bobKey[index - 1];
        result.key.aliceKey[index - 1] = result.key.aliceKey[other];
        result.key.bobKey[index - 1] = result.key.bobKey[other];
        result.key.aliceKey[other] = a;
        result.key.bobKey[other] = b;
    }
    return result;
}

Circuit ghzSecretSharing(bool secret, const std::vector<Qubit>& yWires) {
    if ((!yWires.empty() && yWires.size() != 2) ||
        (yWires.size() == 2 && (yWires[0] > 2 || yWires[1] > 2 || yWires[0] == yWires[1]))) {
        throw std::invalid_argument("Secret sharing needs zero or two distinct Y bases");
    }
    Circuit circuit{3, 3};
    apply(circuit, Gate::H, 0);
    apply(circuit, Gate::CX, 1, {0});
    apply(circuit, Gate::CX, 2, {0});
    if (secret) {
        apply(circuit, Gate::Z, 0);
    }
    for (const auto qubit : yWires) {
        apply(circuit, Gate::Sdg, qubit);
    }
    for (Qubit qubit = 0; qubit < 3; ++qubit) {
        apply(circuit, Gate::H, qubit);
        measure(circuit, qubit, qubit);
    }
    return circuit;
}

Circuit quantumRepeater(std::size_t links, Basis basis) {
    if (links == 0 || links > 12 || (basis != Basis::X && basis != Basis::Z)) {
        throw std::invalid_argument("Repeater supports one to twelve links and X/Z endpoints");
    }
    Circuit circuit{2 * links, 2 * links};
    for (std::size_t index = 0; index < links; ++index) {
        prepareBell(circuit, 2 * index, 2 * index + 1);
    }
    for (std::size_t index = 1; index < links; ++index) {
        const auto first = 2 * index - 1;
        const auto second = 2 * index;
        const auto end = second + 1;
        apply(circuit, Gate::CX, second, {first});
        apply(circuit, Gate::H, first);
        measure(circuit, first, first);
        measure(circuit, second, second);
        circuit.instructions.push_back({GateOperation{Gate::X, {end}}, Condition{second, true}});
        circuit.instructions.push_back({GateOperation{Gate::Z, {end}}, Condition{first, true}});
    }
    for (const auto wire : {Qubit{0}, circuit.qubits - 1}) {
        if (basis == Basis::X) {
            apply(circuit, Gate::H, wire);
        }
        measure(circuit, wire, wire);
    }
    return circuit;
}

Circuit clusterRotation(double theta, double phi, double angle, bool verify) {
    if (!std::isfinite(theta) || !std::isfinite(phi) || !std::isfinite(angle)) {
        throw std::invalid_argument("Cluster rotation angles must be finite");
    }
    Circuit circuit{2, 2};
    apply(circuit, Gate::U, 0, {}, {theta, phi, 0});
    apply(circuit, Gate::H, 1);
    apply(circuit, Gate::CZ, 1, {0});
    apply(circuit, Gate::Rz, 0, {}, {angle});
    apply(circuit, Gate::H, 0);
    measure(circuit, 0, 0);
    circuit.instructions.push_back({GateOperation{Gate::X, {1}}, Condition{0, true}});
    if (verify) {
        apply(circuit, Gate::H, 1);
        apply(circuit, Gate::Rz, 1, {}, {-angle});
        apply(circuit, Gate::U, 1, {}, {-theta, 0, -phi});
    }
    measure(circuit, 1, 1);
    return circuit;
}

PurificationResult purifyWernerPair(double fidelity) {
    if (!(fidelity >= 0.25 && fidelity <= 1)) {
        throw std::invalid_argument("Werner fidelity must be in [1/4, 1]");
    }
    DensityMatrix state(4);
    for (const auto first : {Qubit{0}, Qubit{2}}) {
        state.apply({Gate::H, {first}});
        state.apply({Gate::CX, {first + 1}, {first}});
        NoiseModel noise;
        noise.depolarizing = std::min(1.0, 4 * (1 - fidelity) / 3);
        state.applyNoise(first, noise);
    }
    state.apply({Gate::CX, {2}, {0}});
    state.apply({Gate::CX, {3}, {1}});
    double success = 0;
    double retained = 0;
    for (const auto base : {std::size_t{0}, std::size_t{12}}) {
        for (std::size_t basis = 0; basis < 4; ++basis) {
            success += state.probability(base + basis);
        }
        retained += (state.element(base, base) + state.element(base + 3, base + 3) +
                     state.element(base, base + 3) + state.element(base + 3, base)).real() / 2;
    }
    return {retained / success, success};
}

PurificationResult distillWernerPairs(double fidelity, std::size_t rounds) {
    if (rounds == 0 || rounds > 10) {
        throw std::invalid_argument("Distillation rounds must be in [1, 10]");
    }
    auto result = purifyWernerPair(fidelity);
    for (std::size_t round = 1; round < rounds; ++round) {
        const auto next = purifyWernerPair(result.fidelity);
        // Each recurrence consumes two independently conditioned outputs and twirls them.
        result = {next.fidelity, next.success * result.success * result.success};
    }
    return result;
}

Bb84Result sarg04(std::size_t rounds, std::uint64_t seed) {
    if (rounds == 0) {
        throw std::invalid_argument("SARG04 requires positive rounds");
    }
    std::mt19937_64 rng(seed);
    Bb84Result result;
    for (std::size_t round = 0; round < rounds; ++round) {
        const bool aliceX = (rng() & 1) != 0;
        const bool sentSign = (rng() & 1) != 0;
        const bool announcedSign = (rng() & 1) != 0;
        const bool bobX = (rng() & 1) != 0;
        Circuit circuit{1, 1};
        if (sentSign) {
            apply(circuit, Gate::X, 0);
        }
        if (aliceX) {
            apply(circuit, Gate::H, 0);
        }
        if (bobX) {
            apply(circuit, Gate::H, 0);
        }
        measure(circuit, 0, 0);
        const bool measured = runShots(circuit, {1, rng()}).counts.begin()->first == "1";
        const bool candidateSign = aliceX == bobX ? sentSign : announcedSign;
        if (measured != candidateSign) {
            addKey(result, aliceX, !bobX);
        }
    }
    return result;
}

DecoyEstimate vacuumWeakDecoy(double signal, double weak, double transmittance, double dark) {
    if (!(signal > weak && weak >= 1e-8 && signal <= 20) ||
        !(transmittance >= 0 && transmittance <= 1) || !(dark >= 0 && dark <= 1)) {
        throw std::invalid_argument("Invalid decoy intensities or channel probabilities");
    }
    const auto gain = [&](double intensity) {
        return dark - (1 - dark) * std::expm1(-transmittance * intensity);
    };
    const auto signalGain = gain(signal), weakGain = gain(weak);
    const auto ratio = weak / signal;
    const auto bound = (weakGain * std::exp(weak) - ratio * ratio * signalGain * std::exp(signal) -
                        (1 - ratio * ratio) * dark) / (weak * (1 - ratio));
    return {signalGain, weakGain, dark, std::clamp(bound, 0.0, 1.0)};
}

std::optional<EntanglementRoute> entanglementRoute(std::size_t nodes,
    const std::vector<EntanglementLink>& links, std::size_t source, std::size_t destination) {
    if (source >= nodes || destination >= nodes) {
        throw std::invalid_argument("Route endpoints are outside the network");
    }
    using Neighbor = std::pair<std::size_t, double>;
    std::vector<std::vector<Neighbor>> adjacent(nodes);
    for (const auto& link : links) {
        if (link.first >= nodes || link.second >= nodes || link.first == link.second ||
            !(link.success >= 0 && link.success <= 1)) {
            throw std::invalid_argument("Invalid entanglement link");
        }
        if (link.success > 0) {
            const auto cost = -std::log(link.success);
            adjacent[link.first].push_back({link.second, cost});
            adjacent[link.second].push_back({link.first, cost});
        }
    }
    std::vector<double> distance(nodes, std::numeric_limits<double>::infinity());
    std::vector<bool> visited(nodes);
    std::vector<std::size_t> parent(nodes, nodes);
    distance[source] = 0;
    for (std::size_t step = 0; step < nodes; ++step) {
        auto current = nodes;
        for (std::size_t node = 0; node < nodes; ++node) {
            if (!visited[node] && (current == nodes || distance[node] < distance[current])) {
                current = node;
            }
        }
        if (!std::isfinite(distance[current]) || current == destination) {
            break;
        }
        visited[current] = true;
        for (const auto& [next, cost] : adjacent[current]) {
            if (distance[current] + cost < distance[next]) {
                distance[next] = distance[current] + cost;
                parent[next] = current;
            }
        }
    }
    if (!std::isfinite(distance[destination])) {
        return {};
    }
    EntanglementRoute result{{}, std::exp(-distance[destination])};
    for (auto position = destination;; position = parent[position]) {
        result.path.push_back(position);
        if (position == source) {
            break;
        }
    }
    std::reverse(result.path.begin(), result.path.end());
    return result;
}

Circuit distributedCnot(double tc, double pc, double tt, double pt, bool verify) {
    for (const auto angle : {tc, pc, tt, pt}) {
        if (!std::isfinite(angle)) {
            throw std::invalid_argument("Distributed CNOT input angles must be finite");
        }
    }
    Circuit circuit{4, 4};
    apply(circuit, Gate::U, 0, {}, {tc, pc, 0});
    apply(circuit, Gate::U, 3, {}, {tt, pt, 0});
    prepareBell(circuit, 1, 2);
    apply(circuit, Gate::CX, 1, {0});
    measure(circuit, 1, 0);
    circuit.instructions.push_back({GateOperation{Gate::X, {2}}, Condition{0, true}});
    apply(circuit, Gate::CX, 3, {2});
    apply(circuit, Gate::H, 2);
    measure(circuit, 2, 1);
    circuit.instructions.push_back({GateOperation{Gate::Z, {0}}, Condition{1, true}});
    if (verify) {
        apply(circuit, Gate::CX, 3, {0});
        apply(circuit, Gate::U, 0, {}, {-tc, 0, -pc});
        apply(circuit, Gate::U, 3, {}, {-tt, 0, -pt});
    }
    measure(circuit, 0, 2);
    measure(circuit, 3, 3);
    return circuit;
}

Bb84Result mdiQkd(std::size_t rounds, std::uint64_t seed) {
    if (rounds == 0) {
        throw std::invalid_argument("MDI-QKD requires positive rounds");
    }
    std::mt19937_64 rng(seed);
    Bb84Result result;
    for (std::size_t i = 0; i < rounds; ++i) {
        const bool bitA = (rng() & 1) != 0, bitB = (rng() & 1) != 0;
        const bool basisA = (rng() & 1) != 0, basisB = (rng() & 1) != 0;
        Circuit circuit{2, 2};
        for (const auto wire : {Qubit{0}, Qubit{1}}) {
            if (wire == 0 ? bitA : bitB) {
                apply(circuit, Gate::X, wire);
            }
            if (wire == 0 ? basisA : basisB) {
                apply(circuit, Gate::H, wire);
            }
        }
        apply(circuit, Gate::CX, 1, {0});
        apply(circuit, Gate::H, 0);
        measure(circuit, 0, 0);
        measure(circuit, 1, 1);
        const auto label = runShots(circuit, {1, rng()}).counts.begin()->first;
        // Retain Psi+ and Psi- as in a partial Bell-state analyzer.
        if (basisA == basisB && label.front() == '1') {
            const bool complement = !basisA || label.back() == '1';
            addKey(result, bitA, bitB != complement);
        }
    }
    return result;
}

double collectiveAttackKeyFraction(double chsh, double bitError) {
    if (!std::isfinite(chsh) || !(bitError >= 0 && bitError <= 0.5)) {
        throw std::invalid_argument("Invalid CHSH or bit-error estimate");
    }
    const auto observed = std::clamp(std::abs(chsh), 2.0, 2 * std::sqrt(2.0));
    const auto uncertainty = (1 + std::sqrt(std::max(0.0, observed * observed / 4 - 1))) / 2;
    const auto entropy = [](double p) {
        return p <= 0 || p >= 1 ? 0 : -p * std::log2(p) - (1 - p) * std::log2(1 - p);
    };
    return std::max(0.0, 1 - entropy(bitError) - entropy(uncertainty));
}

CommitmentCheck bb84Commitment(std::size_t rounds, Basis committed, Basis opened,
                               bool deferred, std::uint64_t seed) {
    if (rounds == 0 || (committed != Basis::X && committed != Basis::Z) ||
        (opened != Basis::X && opened != Basis::Z)) {
        throw std::invalid_argument("Commitment demonstration requires X/Z choices and rounds");
    }
    std::mt19937_64 rng(seed);
    CommitmentCheck result{};
    for (std::size_t round = 0; round < rounds; ++round) {
        const auto bob = (rng() & 1) ? Basis::X : Basis::Z;
        const bool sent = (rng() & 1) != 0;
        Circuit circuit{deferred ? 2U : 1U, deferred ? 2U : 1U};
        if (deferred) {
            prepareBell(circuit, 0, 1);
            // Bob receives his qubit before Alice chooses the deferred measurement basis.
            if (bob == Basis::X) {
                apply(circuit, Gate::H, 1);
            }
            measure(circuit, 1, 0);
            if (opened == Basis::X) {
                apply(circuit, Gate::H, 0);
            }
            measure(circuit, 0, 1);
        } else {
            if (sent) {
                apply(circuit, Gate::X, 0);
            }
            if (committed == Basis::X) {
                apply(circuit, Gate::H, 0);
            }
            if (bob == Basis::X) {
                apply(circuit, Gate::H, 0);
            }
            measure(circuit, 0, 0);
        }
        const auto sample = runShots(circuit, {1, rng()}).counts.begin()->first;
        if (bob == opened) {
            ++result.compared;
            const bool announced = deferred ? sample.front() == '1' : sent;
            result.disagreements += announced != (sample.back() == '1');
        }
    }
    return result;
}

CoinFlip quantumCoinFlip(std::size_t rounds, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    const auto basis = (rng() & 1) ? Basis::X : Basis::Z;
    const auto guess = (rng() & 1) ? Basis::X : Basis::Z;
    const auto check = bb84Commitment(rounds, basis, basis, false, rng());
    return {basis != guess, check.compared > 0 && check.disagreements == 0};
}

BlindRotation blindRotation(double theta, double phi, unsigned target, unsigned mask, bool flip,
                            bool verify) {
    if (!std::isfinite(theta) || !std::isfinite(phi) || target >= 8 || mask >= 8) {
        throw std::invalid_argument("Blind rotation uses finite input and modulo-eight angles");
    }
    const auto announcement = (mask + 8 - target + (flip ? 4 : 0)) % 8;
    Circuit circuit{2, 2};
    apply(circuit, Gate::U, 0, {}, {theta, phi, 0});
    apply(circuit, Gate::P, 0, {}, {mask * pi / 4});
    apply(circuit, Gate::H, 1);
    apply(circuit, Gate::CZ, 1, {0});
    apply(circuit, Gate::P, 0, {}, {-static_cast<double>(announcement) * pi / 4});
    apply(circuit, Gate::H, 0);
    measure(circuit, 0, 0);
    circuit.instructions.push_back({GateOperation{Gate::X, {1}}, Condition{0, !flip}});
    if (verify) {
        apply(circuit, Gate::H, 1);
        apply(circuit, Gate::P, 1, {}, {-static_cast<double>(target) * pi / 4});
        apply(circuit, Gate::U, 1, {}, {-theta, 0, -phi});
    }
    measure(circuit, 1, 1);
    return {std::move(circuit), announcement};
}

Circuit coherentNetworkCode(Circuit input, const std::vector<std::vector<Qubit>>& edges,
                            const std::vector<Qubit>& outputs) {
    const auto width = input.qubits;
    if (width == 0 || width > 12 || edges.size() > StateVector::maxQubits - width ||
        outputs.size() != width || input.classicalBits != 0) {
        throw std::invalid_argument("Invalid network code width or output count");
    }
    for (const auto& instruction : input.instructions) {
        if (instruction.condition || !std::holds_alternative<GateOperation>(instruction.operation)) {
            throw std::invalid_argument("Network input preparation must be unitary");
        }
        validateStateVectorGate(std::get<GateOperation>(instruction.operation), width);
    }
    input.qubits += edges.size();
    std::vector<std::size_t> dependencies(input.qubits);
    for (Qubit wire = 0; wire < width; ++wire) {
        dependencies[wire] = std::size_t{1} << wire;
    }
    for (std::size_t edge = 0; edge < edges.size(); ++edge) {
        const auto out = width + edge;
        for (const auto previous : edges[edge]) {
            if (previous >= out) {
                throw std::invalid_argument("Network edge inputs must precede their output");
            }
            apply(input, Gate::CX, out, {previous});
            dependencies[out] ^= dependencies[previous];
        }
    }
    std::vector<bool> retained(input.qubits);
    for (std::size_t i = 0; i < width; ++i) {
        if (outputs[i] >= input.qubits || retained[outputs[i]] ||
            dependencies[outputs[i]] != (std::size_t{1} << i)) {
            throw std::invalid_argument("Network outputs must reproduce the inputs in order");
        }
        retained[outputs[i]] = true;
    }
    for (Qubit wire = 0; wire < input.qubits; ++wire) {
        if (retained[wire]) {
            continue;
        }
        apply(input, Gate::H, wire);
        const auto bit = input.classicalBits++;
        measure(input, wire, bit);
        for (std::size_t i = 0; i < width; ++i) {
            if ((dependencies[wire] >> i) & 1) {
                input.instructions.push_back({GateOperation{Gate::Z, {outputs[i]}}, Condition{bit, true}});
            }
        }
    }
    return input;
}

StateVector signatureFingerprint(unsigned label) {
    if (label > 15) {
        throw std::invalid_argument("Reference signature labels have four bits");
    }
    constexpr std::array<unsigned, 8> columns{1,2,4,8,3,6,12,9};
    std::vector<StateVector::Amplitude> values;
    for (const auto column : columns) {
        auto parity = label & column;
        parity ^= parity >> 2;
        parity ^= parity >> 1;
        values.emplace_back((parity & 1 ? -1 : 1) / std::sqrt(8.0));
    }
    return StateVector::fromAmplitudes(3, std::move(values));
}

std::size_t verifySignatureFingerprint(const StateVector& publicKey, unsigned label,
                                      std::size_t copies, std::uint64_t seed) {
    if (publicKey.qubits() != 3 || copies == 0) {
        throw std::invalid_argument("Reference signature verification needs three-qubit key copies");
    }
    const auto disclosed = signatureFingerprint(label);
    std::vector<StateVector::Amplitude> joint(128);
    for (std::size_t left = 0; left < 8; ++left) {
        for (std::size_t right = 0; right < 8; ++right) {
            joint[left + 8 * right] = publicKey.amplitudes()[left] * disclosed.amplitudes()[right];
        }
    }
    auto state = StateVector::fromAmplitudes(7, std::move(joint));
    state.apply({Gate::H, {6}});
    for (Qubit wire = 0; wire < 3; ++wire) {
        state.apply({Gate::CSwap, {wire, wire + 3}, {6}});
    }
    state.apply({Gate::H, {6}});
    double difference = 0;
    for (std::size_t basis = 64; basis < 128; ++basis) {
        difference += state.probability(basis);
    }
    std::mt19937_64 rng(seed);
    return std::binomial_distribution<std::size_t>(copies, std::clamp(difference, 0.0, 1.0))(rng);
}

DeviceIndependentKey deviceIndependentQkd(std::size_t shotsPerSetting, std::uint64_t seed) {
    auto observed = e91(shotsPerSetting, seed);
    const auto error = static_cast<double>(observed.key.errors) / observed.key.aliceKey.size();
    const auto fraction = collectiveAttackKeyFraction(observed.chsh, error);
    return {std::move(observed), fraction};
}

SignaturePublicKey publishSignatureKey(unsigned zeroLabel, unsigned oneLabel) {
    if (zeroLabel == oneLabel) {
        throw std::invalid_argument("A public signature needs two distinct labels");
    }
    return {signatureFingerprint(zeroLabel), signatureFingerprint(oneLabel)};
}

bool verifyQuantumSignature(const SignaturePublicKey& publicKey, bool message,
    unsigned disclosedLabel, std::size_t copies, std::uint64_t seed) {
    return verifySignatureFingerprint(message ? publicKey.one : publicKey.zero,
                                      disclosedLabel, copies, seed) == 0;
}

} // namespace qubitica::algorithms
