#include "algorithms.h"

#include "shot_engine.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

const double pi = std::acos(-1.0);

std::size_t domain(std::size_t bits, std::size_t maxBits = StateVector::maxQubits) {
    if (bits == 0 || bits > maxBits) {
        throw std::invalid_argument("Unsupported algorithm register width");
    }
    return std::size_t{1} << bits;
}

std::vector<Qubit> wires(std::size_t count) {
    std::vector<Qubit> result(count);
    std::iota(result.begin(), result.end(), Qubit{0});
    return result;
}

void gate(Circuit& circuit, Gate kind, std::vector<Qubit> targets,
          std::vector<Qubit> controls = {}, std::vector<double> angles = {}) {
    circuit.instructions.push_back({GateOperation{kind, std::move(targets), std::move(controls),
                                                   std::move(angles)}});
}

void hadamards(Circuit& circuit, const std::vector<Qubit>& registerWires) {
    for (const auto qubit : registerWires) {
        gate(circuit, Gate::H, {qubit});
    }
}

void measureRegister(Circuit& circuit, const std::vector<Qubit>& registerWires) {
    for (std::size_t index = 0; index < registerWires.size(); ++index) {
        circuit.instructions.push_back({Measurement{registerWires[index], index}});
    }
}

void setBasis(Circuit& circuit, std::size_t bits, std::size_t value) {
    for (Qubit qubit = 0; qubit < bits; ++qubit) {
        if ((value >> qubit) & 1) {
            gate(circuit, Gate::X, {qubit});
        }
    }
}

void validateMarked(const std::vector<std::size_t>& marked, std::size_t size) {
    auto sorted = marked;
    std::sort(sorted.begin(), sorted.end());
    if ((!sorted.empty() && sorted.back() >= size) ||
        std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
        throw std::invalid_argument("Oracle labels must be unique and inside the input register");
    }
}

template<typename Oracle>
Circuit phaseKickback(std::size_t bits, const Oracle& oracle) {
    domain(bits, StateVector::maxQubits - 1);
    Circuit circuit{bits + 1, bits};
    auto input = wires(bits);
    gate(circuit, Gate::X, {bits});
    gate(circuit, Gate::H, {bits});
    hadamards(circuit, input);
    oracle(circuit, input);
    hadamards(circuit, input);
    measureRegister(circuit, input);
    return circuit;
}

bool parity(std::size_t bits) {
    bool value = false;
    while (bits != 0) {
        value = !value;
        bits &= bits - 1;
    }
    return value;
}

void appendQft(Circuit& circuit, const std::vector<Qubit>& input, std::size_t distance, bool inverse) {
    Circuit rotations{circuit.qubits, 0};
    for (std::size_t high = input.size(); high-- > 0;) {
        gate(rotations, Gate::H, {input[high]});
        for (std::size_t offset = 1; offset <= std::min(high, distance); ++offset) {
            gate(rotations, Gate::CP, {input[high]}, {input[high - offset]},
                 {std::ldexp(pi, -static_cast<int>(offset))});
        }
    }
    for (std::size_t index = 0; index < input.size() / 2; ++index) {
        gate(rotations, Gate::Swap, {input[index], input[input.size() - 1 - index]});
    }
    if (inverse) {
        std::reverse(rotations.instructions.begin(), rotations.instructions.end());
        for (auto& instruction : rotations.instructions) {
            auto& operation = std::get<GateOperation>(instruction.operation);
            if (operation.gate == Gate::CP) {
                operation.parameters.front() *= -1;
            }
        }
    }
    circuit.instructions.insert(circuit.instructions.end(), rotations.instructions.begin(),
                                rotations.instructions.end());
}

template<typename Power>
void appendPhaseEstimation(Circuit& circuit, std::size_t precisionBits, const Power& power) {
    const auto counting = wires(precisionBits);
    hadamards(circuit, counting);
    for (Qubit qubit = 0; qubit < precisionBits; ++qubit) {
        power(qubit);
    }
    gate(circuit, Gate::InverseQFT, counting);
    measureRegister(circuit, counting);
}

double amplitudeAngle(double probability) {
    if (!(probability >= 0 && probability <= 1)) {
        throw std::invalid_argument("Probability must be in [0, 1]");
    }
    return std::asin(std::sqrt(probability));
}

void controlledBasisPhase(Circuit& circuit, const std::vector<Qubit>& input,
                          Qubit control, std::size_t basis) {
    std::vector<Qubit> zeros;
    for (std::size_t bit = 0; bit < input.size(); ++bit) {
        if (((basis >> bit) & 1) == 0) {
            zeros.push_back(input[bit]);
            gate(circuit, Gate::X, {input[bit]});
        }
    }
    auto controls = input;
    const auto target = controls.back();
    controls.back() = control;
    gate(circuit, Gate::MCP, {target}, std::move(controls), {pi});
    for (const auto wire : zeros) {
        gate(circuit, Gate::X, {wire});
    }
}

} // namespace

Circuit deutsch(bool f0, bool f1) {
    std::vector<std::size_t> marked;
    if (f0) {
        marked.push_back(0);
    }
    if (f1) {
        marked.push_back(1);
    }
    return deutschJozsa(1, marked);
}

Circuit deutschJozsa(std::size_t bits, const std::vector<std::size_t>& marked) {
    const auto size = domain(bits, StateVector::maxQubits - 1);
    validateMarked(marked, size);
    if (!marked.empty() && marked.size() != size / 2 && marked.size() != size) {
        throw std::invalid_argument("Deutsch–Jozsa oracle must be constant or balanced");
    }
    return phaseKickback(bits, [&](Circuit& circuit, std::vector<Qubit> input) {
        input.push_back(bits);
        circuit.instructions.push_back({GateOperation{Gate::BooleanOracle, std::move(input),
                                                      {}, {}, marked}});
    });
}

Circuit bernsteinVazirani(std::size_t bits, std::size_t secret) {
    if (secret >= domain(bits, StateVector::maxQubits - 1)) {
        throw std::invalid_argument("Bernstein–Vazirani secret exceeds its width");
    }
    return phaseKickback(bits, [&](Circuit& circuit, const std::vector<Qubit>&) {
        for (Qubit qubit = 0; qubit < bits; ++qubit) {
            if ((secret >> qubit) & 1) {
                gate(circuit, Gate::CX, {bits}, {qubit});
            }
        }
    });
}

Circuit simon(const std::vector<std::size_t>& table) {
    const auto size = table.size();
    if (size < 2 || size > 64 || (size & (size - 1)) != 0) {
        throw std::invalid_argument("Simon oracle needs a power-of-two table with 2–64 entries");
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < size) {
        ++bits;
    }
    const auto input = wires(bits);
    Circuit circuit{2 * bits, bits};
    hadamards(circuit, input);
    for (std::size_t x = 0; x < size; ++x) {
        if (table[x] >= size) {
            throw std::invalid_argument("Simon oracle output exceeds its width");
        }
        if (table[x] == 0) {
            continue;
        }
        for (Qubit bit = 0; bit < bits; ++bit) {
            if (((x >> bit) & 1) == 0) {
                gate(circuit, Gate::X, {bit});
            }
        }
        for (Qubit bit = 0; bit < bits; ++bit) {
            if ((table[x] >> bit) & 1) {
                gate(circuit, Gate::MCX, {bits + bit}, input);
            }
        }
        for (Qubit bit = 0; bit < bits; ++bit) {
            if (((x >> bit) & 1) == 0) {
                gate(circuit, Gate::X, {bit});
            }
        }
    }
    hadamards(circuit, input);
    measureRegister(circuit, input);
    return circuit;
}

std::optional<std::size_t> recoverSimonPeriod(std::size_t bits,
                                             const std::vector<std::size_t>& samples) {
    const auto size = domain(bits);
    std::vector<std::size_t> pivots(bits);
    for (auto row : samples) {
        if (row >= size) {
            throw std::invalid_argument("Simon sample exceeds its width");
        }
        for (std::size_t bit = bits; row != 0 && bit-- > 0;) {
            if (((row >> bit) & 1) == 0) {
                continue;
            }
            if (pivots[bit] == 0) {
                pivots[bit] = row;
                break;
            }
            row ^= pivots[bit];
        }
    }
    const auto free = std::count(pivots.begin(), pivots.end(), 0);
    if (free > 1) {
        return std::nullopt;
    }
    std::size_t period = 0;
    for (std::size_t bit = 0; bit < bits; ++bit) {
        if (pivots[bit] == 0 || parity(period & pivots[bit])) {
            period |= std::size_t{1} << bit;
        }
    }
    return period;
}

Circuit fourier(std::size_t bits, std::size_t input, std::optional<std::size_t> distance,
                bool inverse) {
    if (input >= domain(bits)) {
        throw std::invalid_argument("Fourier input exceeds its width");
    }
    Circuit circuit{bits, 0};
    setBasis(circuit, bits, input);
    if (distance) {
        appendQft(circuit, wires(bits), *distance, inverse);
    } else {
        gate(circuit, inverse ? Gate::InverseQFT : Gate::QFT, wires(bits));
    }
    return circuit;
}

Circuit phaseEstimation(std::size_t bits, double phase) {
    domain(bits, StateVector::maxQubits - 1);
    if (!std::isfinite(phase)) {
        throw std::invalid_argument("Phase must be finite");
    }
    Circuit circuit{bits + 1, bits};
    gate(circuit, Gate::X, {bits});
    appendPhaseEstimation(circuit, bits, [&](Qubit control) {
        const auto turns = std::remainder(std::ldexp(std::remainder(phase, 1.0),
                                                   static_cast<int>(control)), 1.0);
        gate(circuit, Gate::CP, {bits}, {control}, {2 * pi * turns});
    });
    return circuit;
}

Circuit grover(std::size_t bits, const std::vector<std::size_t>& marked,
               std::optional<std::size_t> iterations) {
    const auto size = domain(bits);
    validateMarked(marked, size);
    const auto theta = std::asin(std::sqrt(static_cast<double>(marked.size()) / size));
    const auto optimal = theta == 0 ? 0 : static_cast<std::size_t>(pi / (4 * theta));
    const auto steps = iterations.value_or(optimal);
    if (steps > 10000) {
        throw std::invalid_argument("Grover iteration count exceeds the supported range");
    }
    Circuit circuit{bits, bits};
    const auto input = wires(bits);
    hadamards(circuit, input);
    for (std::size_t step = 0; step < steps; ++step) {
        circuit.instructions.push_back({GateOperation{Gate::PhaseOracle, input, {}, {}, marked}});
        gate(circuit, Gate::GroverDiffusion, input);
    }
    measureRegister(circuit, input);
    return circuit;
}

Circuit fixedPointGrover(std::size_t bits, const std::vector<std::size_t>& marked, std::size_t depth) {
    const auto size = domain(bits, 10);
    validateMarked(marked, size);
    if (depth > 6) {
        throw std::invalid_argument("Fixed-point recursion depth exceeds six");
    }
    const auto input = wires(bits);
    Circuit circuit{bits, bits};
    const auto phase = [&](std::size_t basis, double angle) {
        auto controls = input;
        const auto target = controls.back();
        controls.pop_back();
        for (const auto wire : input) {
            if (((basis >> wire) & 1) == 0) {
                gate(circuit, Gate::X, {wire});
            }
        }
        gate(circuit, controls.empty() ? Gate::P : Gate::MCP, {target}, controls, {angle});
        for (const auto wire : input) {
            if (((basis >> wire) & 1) == 0) {
                gate(circuit, Gate::X, {wire});
            }
        }
    };
    const auto selectivePhase = [&](bool source, double angle) {
        if (source) {
            phase(0, angle);
        } else {
            for (const auto target : marked) {
                phase(target, angle);
            }
        }
    };
    const auto append = [&](const auto& self, std::size_t level, bool inverse) -> void {
        if (level == 0) {
            hadamards(circuit, input);
            return;
        }
        const auto angle = (inverse ? -pi : pi) / 3;
        self(self, level - 1, inverse);
        selectivePhase(inverse, angle);
        self(self, level - 1, !inverse);
        selectivePhase(!inverse, angle);
        self(self, level - 1, inverse);
    };
    append(append, depth, false);
    measureRegister(circuit, input);
    return circuit;
}

ExtremumResult quantumExtremum(const std::vector<double>& values, Extremum direction,
                              std::size_t budget, std::uint64_t seed) {
    if (values.empty() || values.size() > 1024 || budget == 0 ||
        (direction != Extremum::Minimum && direction != Extremum::Maximum) ||
        !std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); })) {
        throw std::invalid_argument("Invalid quantum extremum table, direction, or budget");
    }
    if (values.size() == 1) {
        return {0, values.front(), 0};
    }
    const auto better = [&](double candidate, double threshold) {
        return direction == Extremum::Minimum ? candidate < threshold : candidate > threshold;
    };
    std::size_t bits = 1;
    while ((std::size_t{1} << bits) < values.size()) {
        ++bits;
    }
    std::mt19937_64 random(seed);
    auto best = static_cast<std::size_t>(random() % values.size());
    std::size_t queries = 0;
    const auto cap = std::sqrt(static_cast<double>(std::size_t{1} << bits));
    double range = 1;
    while (queries < budget) {
        std::vector<std::size_t> marked;
        for (std::size_t index = 0; index < values.size(); ++index) {
            if (better(values[index], values[best])) {
                marked.push_back(index);
            }
        }
        const auto iterations = std::min(budget - queries - 1,
            static_cast<std::size_t>(random() % static_cast<std::size_t>(std::ceil(range))));
        const auto sample = runShots(grover(bits, marked, iterations), {1, random()});
        const auto index = std::stoul(sample.counts.begin()->first, nullptr, 2);
        queries += iterations + 1;
        if (index < values.size() && better(values[index], values[best])) {
            best = index;
            range = 1;
        } else {
            range = std::min(cap, range * 1.2);
        }
    }
    return {best, values[best], queries};
}

Circuit amplitudeAmplification(double probability, std::size_t iterations) {
    const auto theta = amplitudeAngle(probability);
    if (iterations > 10000) {
        throw std::invalid_argument("Amplification iteration count exceeds the supported range");
    }
    Circuit circuit{1, 1};
    gate(circuit, Gate::Ry, {0}, {}, {2 * theta});
    for (std::size_t index = 0; index < iterations; ++index) {
        gate(circuit, Gate::Ry, {0}, {}, {4 * theta});
    }
    measureRegister(circuit, {0});
    return circuit;
}

Circuit amplitudeEstimation(std::size_t bits, double probability) {
    domain(bits, StateVector::maxQubits - 1);
    const auto theta = amplitudeAngle(probability);
    Circuit circuit{bits + 1, bits};
    gate(circuit, Gate::Ry, {bits}, {}, {2 * theta});
    appendPhaseEstimation(circuit, bits, [&](Qubit control) {
        gate(circuit, Gate::CRy, {bits}, {control},
             {std::remainder(std::ldexp(4 * theta, static_cast<int>(control)), 4 * pi)});
    });
    return circuit;
}

Circuit quantumCounting(std::size_t inputBits, const std::vector<std::size_t>& marked,
                        std::size_t precisionBits) {
    const auto size = domain(inputBits, 8);
    domain(precisionBits, 8);
    validateMarked(marked, size);
    Circuit circuit{inputBits + precisionBits, precisionBits};
    auto input = wires(inputBits);
    for (auto& qubit : input) {
        qubit += precisionBits;
    }
    hadamards(circuit, input);
    appendPhaseEstimation(circuit, precisionBits, [&](Qubit control) {
        const auto repeats = std::size_t{1} << control;
        for (std::size_t iteration = 0; iteration < repeats; ++iteration) {
            for (const auto target : marked) {
                controlledBasisPhase(circuit, input, control, target);
            }
            hadamards(circuit, input);
            controlledBasisPhase(circuit, input, control, 0);
            hadamards(circuit, input);
            gate(circuit, Gate::Z, {control});
        }
    });
    return circuit;
}

double amplitudeFromPhaseBin(std::size_t bits, std::size_t bin) {
    const auto size = domain(bits);
    if (bin >= size) {
        throw std::invalid_argument("Phase bin exceeds the precision register");
    }
    const auto sinusoid = std::sin(pi * static_cast<double>(bin) / size);
    return sinusoid * sinusoid;
}

namespace {

std::size_t modulusBits(std::size_t modulus) {
    if (modulus < 3 || modulus > 31) {
        throw std::invalid_argument("Order finding supports moduli from 3 through 31");
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < modulus) {
        ++bits;
    }
    return bits;
}

void validateOrderInput(std::size_t base, std::size_t modulus, std::size_t bits) {
    modulusBits(modulus);
    domain(bits, 12);
    if (base < 2 || base >= modulus || std::gcd(base, modulus) != 1) {
        throw std::invalid_argument("Order-finding base must be coprime to the modulus");
    }
}

std::size_t modularPower(std::size_t base, std::size_t exponent, std::size_t modulus) {
    std::size_t value = 1;
    while (exponent != 0) {
        if (exponent & 1) {
            value = value * base % modulus;
        }
        base = base * base % modulus;
        exponent >>= 1;
    }
    return value;
}

void controlledBasisSwap(Circuit& circuit, const std::vector<Qubit>& registerWires, Qubit control,
                         std::size_t first, std::size_t last) {
    // A Gray path lets a transposition use only swaps of bitstrings differing in one bit.
    std::vector<std::size_t> path{first};
    for (std::size_t bit = 0; bit < registerWires.size(); ++bit) {
        const auto toggle = std::size_t{1} << bit;
        if ((first ^ last) & toggle) {
            path.push_back(path.back() ^ toggle);
        }
    }
    const auto edge = [&](std::size_t a, std::size_t b) {
        const auto difference = a ^ b;
        std::vector<Qubit> controls{control};
        std::vector<Qubit> zeros;
        Qubit target = 0;
        for (std::size_t bit = 0; bit < registerWires.size(); ++bit) {
            const auto mask = std::size_t{1} << bit;
            const auto wire = registerWires[bit];
            if (difference == mask) {
                target = wire;
            } else {
                controls.push_back(wire);
                if ((a & mask) == 0) {
                    zeros.push_back(wire);
                    gate(circuit, Gate::X, {wire});
                }
            }
        }
        gate(circuit, Gate::MCX, {target}, std::move(controls));
        for (const auto wire : zeros) {
            gate(circuit, Gate::X, {wire});
        }
    };
    for (std::size_t index = 1; index < path.size(); ++index) {
        edge(path[index - 1], path[index]);
    }
    for (std::size_t index = path.size() - 1; index-- > 1;) {
        edge(path[index - 1], path[index]);
    }
}

void controlledModularMultiply(Circuit& circuit, const std::vector<Qubit>& registerWires,
                               Qubit control, std::size_t factor, std::size_t modulus) {
    std::vector<bool> seen(modulus);
    for (std::size_t first = 0; first < modulus; ++first) {
        if (seen[first]) {
            continue;
        }
        seen[first] = true;
        for (auto value = first * factor % modulus; value != first;
             value = value * factor % modulus) {
            seen[value] = true;
            controlledBasisSwap(circuit, registerWires, control, first, value);
        }
    }
}

} // namespace

Circuit orderFinding(std::size_t base, std::size_t modulus, std::size_t precisionBits) {
    validateOrderInput(base, modulus, precisionBits);
    const auto width = modulusBits(modulus);
    Circuit circuit{precisionBits + width, precisionBits};
    auto working = wires(width);
    for (auto& wire : working) {
        wire += precisionBits;
    }
    gate(circuit, Gate::X, {working.front()});
    appendPhaseEstimation(circuit, precisionBits, [&](Qubit control) {
        controlledModularMultiply(circuit, working, control,
                                  modularPower(base, std::size_t{1} << control, modulus), modulus);
    });
    return circuit;
}

std::optional<std::size_t> recoverOrder(std::size_t base, std::size_t modulus,
                                       std::size_t precisionBits,
                                       const std::vector<std::size_t>& phaseBins) {
    validateOrderInput(base, modulus, precisionBits);
    const auto size = domain(precisionBits);
    std::size_t candidate = 1;
    for (const auto bin : phaseBins) {
        if (bin >= size) {
            throw std::invalid_argument("Order-finding phase bin exceeds the precision register");
        }
    }
    for (const auto bin : phaseBins) {
        std::size_t numerator = bin;
        std::size_t denominator = size;
        std::size_t p0 = 0, p1 = 1, q0 = 1, q1 = 0;
        while (denominator != 0) {
            const auto quotient = numerator / denominator;
            const auto p2 = quotient * p1 + p0;
            const auto q2 = quotient * q1 + q0;
            if (q2 >= modulus) {
                break;
            }
            const auto difference = std::abs(static_cast<double>(bin) / size -
                                             static_cast<double>(p2) / q2);
            if (q2 > 1 && difference <= 0.5 / size) {
                const auto combined = std::lcm(candidate, q2);
                if (combined < modulus) {
                    candidate = combined;
                }
                for (const auto order : {q2, candidate}) {
                    if (modularPower(base, order, modulus) == 1) {
                        auto minimal = order;
                        for (std::size_t divisor = 2; divisor <= minimal; ++divisor) {
                            while (minimal % divisor == 0 &&
                                   modularPower(base, minimal / divisor, modulus) == 1) {
                                minimal /= divisor;
                            }
                        }
                        return minimal;
                    }
                }
                break;
            }
            const auto remainder = numerator % denominator;
            numerator = denominator;
            denominator = remainder;
            p0 = p1;
            p1 = p2;
            q0 = q1;
            q1 = q2;
        }
    }
    return std::nullopt;
}

std::optional<std::pair<std::size_t, std::size_t>> shorFactor(
    std::size_t modulus, std::size_t base, std::size_t shots, std::uint64_t seed) {
    const auto precision = 2 * modulusBits(modulus);
    if (base < 2 || base >= modulus || shots == 0) {
        throw std::invalid_argument("Invalid Shor base or shot count");
    }
    const auto pair = [&](std::size_t divisor) -> std::pair<std::size_t, std::size_t> {
        const auto other = modulus / divisor;
        return {std::min(divisor, other), std::max(divisor, other)};
    };
    const auto trivial = std::gcd(base, modulus);
    if (trivial > 1) {
        return pair(trivial);
    }
    const auto result = runShots(orderFinding(base, modulus, precision), {shots, seed});
    std::vector<std::size_t> bins;
    for (const auto& [label, count] : result.counts) {
        bins.push_back(std::stoul(label, nullptr, 2));
    }
    const auto order = recoverOrder(base, modulus, precision, bins);
    if (order && *order % 2 == 0) {
        const auto half = modularPower(base, *order / 2, modulus);
        for (const auto divisor : {std::gcd(half - 1, modulus), std::gcd(half + 1, modulus)}) {
            if (divisor > 1 && divisor < modulus) {
                return pair(divisor);
            }
        }
    }
    return std::nullopt;
}

Circuit teleportation(double theta, double phi, bool verify) {
    if (!std::isfinite(theta) || !std::isfinite(phi)) {
        throw std::invalid_argument("Teleportation angles must be finite");
    }
    Circuit circuit{3, 3};
    gate(circuit, Gate::U, {0}, {}, {theta, phi, 0});
    gate(circuit, Gate::H, {1});
    gate(circuit, Gate::CX, {2}, {1});
    gate(circuit, Gate::CX, {1}, {0});
    gate(circuit, Gate::H, {0});
    measureRegister(circuit, {0, 1});
    circuit.instructions.push_back({GateOperation{Gate::X, {2}}, Condition{1, true}});
    circuit.instructions.push_back({GateOperation{Gate::Z, {2}}, Condition{0, true}});
    if (verify) {
        gate(circuit, Gate::U, {2}, {}, {-theta, 0, -phi});
    }
    circuit.instructions.push_back({Measurement{2, 2}});
    return circuit;
}

Circuit superdenseCoding(std::size_t message) {
    if (message > 3) {
        throw std::invalid_argument("Superdense coding requires a two-bit message");
    }
    Circuit circuit{2, 2};
    gate(circuit, Gate::H, {0});
    gate(circuit, Gate::CX, {1}, {0});
    if (message & 2) {
        gate(circuit, Gate::X, {0});
    }
    if (message & 1) {
        gate(circuit, Gate::Z, {0});
    }
    gate(circuit, Gate::CX, {1}, {0});
    gate(circuit, Gate::H, {0});
    measureRegister(circuit, {0, 1});
    return circuit;
}

Circuit bb84Round(bool bit, Basis alice, Basis bob, std::optional<Basis> eve) {
    const auto valid = [](Basis basis) { return basis == Basis::Z || basis == Basis::X; };
    if (!valid(alice) || !valid(bob) || (eve && !valid(*eve))) {
        throw std::invalid_argument("BB84 supports the Z and X bases");
    }
    Circuit circuit{1, eve ? 2U : 1U};
    if (bit) {
        gate(circuit, Gate::X, {0});
    }
    if (alice == Basis::X) {
        gate(circuit, Gate::H, {0});
    }
    if (eve) {
        if (*eve == Basis::X) {
            gate(circuit, Gate::H, {0});
        }
        circuit.instructions.push_back({Measurement{0, 1}});
        circuit.instructions.push_back({Reset{0}});
        circuit.instructions.push_back({GateOperation{Gate::X, {0}}, Condition{1, true}});
        if (*eve == Basis::X) {
            gate(circuit, Gate::H, {0});
        }
    }
    if (bob == Basis::X) {
        gate(circuit, Gate::H, {0});
    }
    circuit.instructions.push_back({Measurement{0, 0}});
    return circuit;
}

Bb84Result bb84(std::size_t rounds, std::uint64_t seed, bool intercept) {
    if (rounds == 0) {
        throw std::invalid_argument("BB84 requires at least one round");
    }
    std::mt19937_64 random(seed);
    const auto randomBasis = [&] { return (random() & 1) ? Basis::X : Basis::Z; };
    Bb84Result result;
    for (std::size_t round = 0; round < rounds; ++round) {
        const bool sent = (random() & 1) != 0;
        const auto alice = randomBasis();
        const auto bob = randomBasis();
        const auto eve = intercept ? std::optional<Basis>{randomBasis()} : std::nullopt;
        const auto counts = runShots(bb84Round(sent, alice, bob, eve), {1, random()}).counts;
        if (alice == bob) {
            const bool received = counts.begin()->first.back() == '1';
            result.aliceKey.push_back(sent);
            result.bobKey.push_back(received);
            result.errors += sent != received;
        }
    }
    return result;
}

Circuit entanglementSwapping(Basis basis) {
    if (basis != Basis::X && basis != Basis::Z) {
        throw std::invalid_argument("Entanglement swapping supports X and Z measurements");
    }
    Circuit circuit{4, 4};
    gate(circuit, Gate::H, {0});
    gate(circuit, Gate::CX, {1}, {0});
    gate(circuit, Gate::H, {2});
    gate(circuit, Gate::CX, {3}, {2});
    gate(circuit, Gate::CX, {2}, {1});
    gate(circuit, Gate::H, {1});
    measureRegister(circuit, {1, 2});
    circuit.instructions.push_back({GateOperation{Gate::X, {3}}, Condition{1, true}});
    circuit.instructions.push_back({GateOperation{Gate::Z, {3}}, Condition{0, true}});
    if (basis == Basis::X) {
        hadamards(circuit, {0, 3});
    }
    circuit.instructions.push_back({Measurement{0, 2}});
    circuit.instructions.push_back({Measurement{3, 3}});
    return circuit;
}

Circuit repetitionCode(bool phaseFlip, double theta, double phi, std::optional<Qubit> errorWire,
                       bool verify) {
    if (!std::isfinite(theta) || !std::isfinite(phi) || (errorWire && *errorWire >= 3)) {
        throw std::invalid_argument("Invalid repetition code input or error wire");
    }
    Circuit circuit{3, 1};
    gate(circuit, Gate::U, {0}, {}, {theta, phi, 0});
    gate(circuit, Gate::CX, {1}, {0});
    gate(circuit, Gate::CX, {2}, {0});
    if (phaseFlip) {
        hadamards(circuit, {0, 1, 2});
    }
    if (errorWire) {
        gate(circuit, phaseFlip ? Gate::Z : Gate::X, {*errorWire});
    }
    if (phaseFlip) {
        hadamards(circuit, {0, 1, 2});
    }
    gate(circuit, Gate::CX, {2}, {0});
    gate(circuit, Gate::CX, {1}, {0});
    gate(circuit, Gate::CCX, {0}, {1, 2});
    if (verify) {
        gate(circuit, Gate::U, {0}, {}, {-theta, 0, -phi});
    }
    measureRegister(circuit, {0});
    return circuit;
}

Circuit hamiltonianEvolution(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                             double time, std::size_t steps, ProductFormula order) {
    domain(qubits);
    if (!std::isfinite(time) || steps == 0 || steps > 10000 ||
        (order != ProductFormula::First && order != ProductFormula::Second &&
         order != ProductFormula::Fourth)) {
        throw std::invalid_argument("Invalid Hamiltonian evolution time, steps, or order");
    }
    for (const auto& term : terms) {
        if (!std::isfinite(term.coefficient) || term.operators.empty()) {
            throw std::invalid_argument("Hamiltonian terms must have finite weights and Pauli operators");
        }
        std::size_t used = 0;
        for (const auto op : term.operators) {
            if (op.qubit >= qubits || (used & (std::size_t{1} << op.qubit)) != 0 ||
                (op.pauli != Pauli::X && op.pauli != Pauli::Y && op.pauli != Pauli::Z)) {
                throw std::invalid_argument("Hamiltonian Pauli terms require distinct valid wires");
            }
            used |= std::size_t{1} << op.qubit;
        }
    }

    Circuit circuit{qubits, 0};
    const auto appendTerm = [&](const HamiltonianTerm& term, double interval) {
        const auto angle = 2 * (interval * term.coefficient);
        if (!std::isfinite(angle)) {
            throw std::invalid_argument("Hamiltonian rotation angle overflowed");
        }
        if (angle == 0) {
            return;
        }
        for (const auto op : term.operators) {
            if (op.pauli == Pauli::Y) {
                gate(circuit, Gate::Sdg, {op.qubit});
            }
            if (op.pauli != Pauli::Z) {
                gate(circuit, Gate::H, {op.qubit});
            }
        }
        const auto target = term.operators.back().qubit;
        for (std::size_t i = 0; i + 1 < term.operators.size(); ++i) {
            gate(circuit, Gate::CX, {target}, {term.operators[i].qubit});
        }
        gate(circuit, Gate::Rz, {target}, {}, {angle});
        for (std::size_t i = term.operators.size() - 1; i-- > 0;) {
            gate(circuit, Gate::CX, {target}, {term.operators[i].qubit});
        }
        for (const auto op : term.operators) {
            if (op.pauli != Pauli::Z) {
                gate(circuit, Gate::H, {op.qubit});
            }
            if (op.pauli == Pauli::Y) {
                gate(circuit, Gate::S, {op.qubit});
            }
        }
    };
    const auto secondOrder = [&](double interval) {
        for (const auto& term : terms) {
            appendTerm(term, interval / 2);
        }
        for (auto term = terms.rbegin(); term != terms.rend(); ++term) {
            appendTerm(*term, interval / 2);
        }
    };
    const auto dt = time / static_cast<double>(steps);
    for (std::size_t step = 0; step < steps; ++step) {
        if (order == ProductFormula::First) {
            for (const auto& term : terms) {
                appendTerm(term, dt);
            }
        } else if (order == ProductFormula::Second) {
            secondOrder(dt);
        } else {
            const auto fraction = 1 / (4 - std::cbrt(4.0));
            secondOrder(fraction * dt);
            secondOrder(fraction * dt);
            secondOrder((1 - 4 * fraction) * dt);
            secondOrder(fraction * dt);
            secondOrder(fraction * dt);
        }
    }
    return circuit;
}

namespace {

void appendXorTable(Circuit& circuit, const std::vector<Qubit>& address, std::size_t resultBits,
                    const std::vector<std::size_t>& table) {
    for (std::size_t index = 0; index < table.size(); ++index) {
        if (table[index] >= (std::size_t{1} << resultBits)) {
            throw std::invalid_argument("XOR table label exceeds the output register");
        }
        if (table[index] == 0) {
            continue;
        }
        for (std::size_t bit = 0; bit < address.size(); ++bit) {
            if (((index >> bit) & 1) == 0) {
                gate(circuit, Gate::X, {address[bit]});
            }
        }
        for (Qubit wire = 0; wire < resultBits; ++wire) {
            if ((table[index] >> wire) & 1) {
                gate(circuit, Gate::MCX, {address.size() + wire}, address);
            }
        }
        for (std::size_t bit = 0; bit < address.size(); ++bit) {
            if (((index >> bit) & 1) == 0) {
                gate(circuit, Gate::X, {address[bit]});
            }
        }
    }
}

std::size_t binaryOrder(std::size_t size, std::size_t limit) {
    if (size < 2 || size > limit || (size & (size - 1)) != 0) {
        throw std::invalid_argument("Reference Fourier sampling requires a bounded power-of-two order");
    }
    std::size_t bits = 0;
    for (; size > 1; size >>= 1) {
        ++bits;
    }
    return bits;
}

} // namespace

Circuit cyclicHiddenSubgroup(const std::vector<std::size_t>& labels) {
    const auto bits = binaryOrder(labels.size(), 64);
    Circuit circuit{2 * bits, bits};
    const auto input = wires(bits);
    hadamards(circuit, input);
    appendXorTable(circuit, input, bits, labels);
    gate(circuit, Gate::QFT, input);
    measureRegister(circuit, input);
    return circuit;
}

std::size_t recoverCyclicPeriod(std::size_t order, const std::vector<std::size_t>& samples) {
    binaryOrder(order, 64);
    auto step = order;
    for (const auto sample : samples) {
        if (sample >= order) {
            throw std::invalid_argument("Fourier sample is outside the cyclic group");
        }
        step = std::gcd(step, sample);
    }
    return order / step;
}

Circuit discreteLogCircuit(std::size_t generator, std::size_t element,
                           std::size_t modulus, std::size_t order) {
    const auto bits = binaryOrder(order, 16);
    if (modulus < 3 || modulus > 31 || generator < 2 || generator >= modulus || element == 0 ||
        element >= modulus || modularPower(generator, order, modulus) != 1 ||
        modularPower(generator, order / 2, modulus) == 1 || modularPower(element, order, modulus) != 1) {
        throw std::invalid_argument("Discrete-log reference requires a generator of the supplied order");
    }
    std::size_t outputBits = 1;
    while ((std::size_t{1} << outputBits) < modulus) {
        ++outputBits;
    }
    const auto input = wires(2 * bits);
    Circuit circuit{2 * bits + outputBits, 2 * bits};
    std::vector<std::size_t> table(order * order);
    for (std::size_t y = 0; y < order; ++y) {
        for (std::size_t x = 0; x < order; ++x) {
            table[x + order * y] = modularPower(generator, x, modulus) *
                                   modularPower(element, y, modulus) % modulus;
        }
    }
    hadamards(circuit, input);
    appendXorTable(circuit, input, outputBits, table);
    gate(circuit, Gate::InverseQFT, std::vector<Qubit>(input.begin(), input.begin() + bits));
    gate(circuit, Gate::InverseQFT, std::vector<Qubit>(input.begin() + bits, input.end()));
    measureRegister(circuit, input);
    return circuit;
}

std::optional<std::size_t> shorDiscreteLog(std::size_t generator, std::size_t element,
    std::size_t modulus, std::size_t order, std::size_t shots, std::uint64_t seed) {
    const auto output = runShots(discreteLogCircuit(generator, element, modulus, order), {shots, seed});
    for (const auto& [label, count] : output.counts) {
        const auto joined = std::stoul(label, nullptr, 2);
        const auto a = joined % order, b = joined / order;
        if (count == 0 || std::gcd(a, order) != 1) {
            continue;
        }
        std::size_t inverse = 1;
        while (inverse * a % order != 1) {
            ++inverse;
        }
        const auto log = b * inverse % order;
        if (modularPower(generator, log, modulus) == element) {
            return log;
        }
    }
    return {};
}

} // namespace qubitica::algorithms
