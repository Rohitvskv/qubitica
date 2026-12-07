#include "spectral.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

using Complex = StateVector::Amplitude;
const double pi = std::acos(-1.0);

struct PauliMask {
    std::size_t x = 0, z = 0;
    Complex phase = 1;
};

PauliMask compilePauli(const std::vector<PauliTerm>& terms, std::size_t bits) {
    PauliMask mask;
    std::size_t used = 0;
    for (const auto& item : terms) {
        if (item.qubit >= bits || (used & (std::size_t{1} << item.qubit))) {
            throw std::invalid_argument("Pauli terms require distinct valid wires");
        }
        const auto bit = std::size_t{1} << item.qubit;
        used |= bit;
        switch (item.pauli) {
            case Pauli::X: mask.x |= bit; break;
            case Pauli::Z: mask.z |= bit; break;
            case Pauli::Y: mask.x |= bit; mask.z |= bit; mask.phase *= Complex{0, 1}; break;
            default: throw std::invalid_argument("Invalid Pauli operator");
        }
    }
    return mask;
}

bool odd(std::size_t value) {
    bool parity = false;
    while (value != 0) {
        value &= value - 1;
        parity = !parity;
    }
    return parity;
}

PostselectedState normalize(std::size_t width, std::vector<Complex> values) {
    double weight = 0;
    for (const auto value : values) {
        weight += std::norm(value);
    }
    if (!(weight > 0) || !std::isfinite(weight)) {
        throw std::runtime_error("Postselected state has zero or invalid weight");
    }
    const auto norm = std::sqrt(weight);
    for (auto& value : values) {
        value /= norm;
    }
    return {StateVector::fromAmplitudes(width, std::move(values)), weight};
}

struct Oracles {
    std::size_t cells;
    std::vector<PauliMask> paulis;
    std::vector<double> prepare;
    double normalization = 0;
};

Oracles compileLcu(const StateVector& input, const std::vector<LinearCombinationTerm>& terms) {
    if (input.qubits() > 10 || terms.empty() || terms.size() > 1024) {
        throw std::invalid_argument("LCU supports up to ten data qubits and 1024 terms");
    }
    Oracles oracles{input.amplitudes().size(), {}, {}};
    for (const auto& term : terms) {
        const auto magnitude = std::abs(term.coefficient);
        if (!std::isfinite(magnitude)) {
            throw std::invalid_argument("LCU coefficient must be finite");
        }
        auto mask = compilePauli(term.operators, input.qubits());
        if (magnitude > 0) {
            mask.phase *= term.coefficient / magnitude;
        }
        oracles.normalization += magnitude;
        oracles.paulis.push_back(mask);
        oracles.prepare.push_back(std::sqrt(magnitude));
    }
    if (!(oracles.normalization > 0) || !std::isfinite(oracles.normalization)) {
        throw std::invalid_argument("LCU needs nonzero finite coefficient weight");
    }
    for (auto& value : oracles.prepare) {
        value /= std::sqrt(oracles.normalization);
    }
    return oracles;
}

std::vector<Complex> prepareJoint(const StateVector& input, const Oracles& oracles) {
    std::vector<Complex> state(oracles.prepare.size() * oracles.cells);
    for (std::size_t j = 0; j < oracles.prepare.size(); ++j) {
        for (std::size_t basis = 0; basis < oracles.cells; ++basis) {
            state[j * oracles.cells + basis] = oracles.prepare[j] * input.amplitudes()[basis];
        }
    }
    return state;
}

void select(std::vector<Complex>& state, const Oracles& oracles) {
    std::vector<Complex> result(state.size());
    for (std::size_t j = 0; j < oracles.paulis.size(); ++j) {
        const auto& p = oracles.paulis[j];
        const auto start = j * oracles.cells;
        for (std::size_t basis = 0; basis < oracles.cells; ++basis) {
            const auto phase = odd(p.z & basis) ? -p.phase : p.phase;
            result[start + (basis ^ p.x)] = phase * state[start + basis];
        }
    }
    state.swap(result);
}

std::vector<Complex> project(const std::vector<Complex>& state, const Oracles& oracles) {
    std::vector<Complex> output(oracles.cells);
    for (std::size_t j = 0; j < oracles.prepare.size(); ++j) {
        for (std::size_t basis = 0; basis < oracles.cells; ++basis) {
            output[basis] += oracles.prepare[j] * state[j * oracles.cells + basis];
        }
    }
    return output;
}

void walkStep(std::vector<Complex>& state, const Oracles& oracles) {
    select(state, oracles);
    const auto projection = project(state, oracles);
    for (std::size_t j = 0; j < oracles.prepare.size(); ++j) {
        for (std::size_t basis = 0; basis < oracles.cells; ++basis) {
            auto& value = state[j * oracles.cells + basis];
            value = 2.0 * oracles.prepare[j] * projection[basis] - value;
        }
    }
}

std::vector<LinearCombinationTerm> realLcu(const std::vector<HamiltonianTerm>& terms) {
    std::vector<LinearCombinationTerm> result;
    for (const auto& term : terms) {
        result.push_back({term.coefficient, term.operators});
    }
    return result;
}

using Word = std::pair<std::size_t, std::size_t>;
using Polynomial = std::map<Word, Complex>;

Polynomial multiply(const Polynomial& left, const Polynomial& right) {
    Polynomial result;
    for (const auto& [a, first] : left) {
        for (const auto& [b, second] : right) {
            result[{a.first ^ b.first, a.second ^ b.second}] +=
                (odd(a.second & b.first) ? -first : first) * second;
        }
    }
    return result;
}

std::vector<LinearCombinationTerm> taylorTerms(const std::vector<HamiltonianTerm>& h,
    std::size_t width, Complex interval, std::size_t order) {
    Polynomial generator;
    for (const auto& term : h) {
        if (!std::isfinite(term.coefficient)) {
            throw std::invalid_argument("Hamiltonian coefficient must be finite");
        }
        const auto mask = compilePauli(term.operators, width);
        generator[{mask.x, mask.z}] += term.coefficient * interval * mask.phase;
    }
    Polynomial power{{{0, 0}, 1}}, combined = power;
    for (std::size_t degree = 1; degree <= order; ++degree) {
        power = multiply(generator, power);
        for (auto& [mask, value] : power) {
            value /= static_cast<double>(degree);
            combined[mask] += value;
        }
        if (combined.size() > 1024) {
            throw std::invalid_argument("Taylor LCU exceeds the supported term count");
        }
    }
    std::vector<LinearCombinationTerm> terms;
    for (const auto& [mask, value] : combined) {
        if (value == Complex{}) {
            continue;
        }
        LinearCombinationTerm term{value, {}};
        for (Qubit wire = 0; wire < width; ++wire) {
            const auto x = (mask.first >> wire) & 1;
            const auto z = (mask.second >> wire) & 1;
            if (x || z) {
                term.operators.push_back({wire, x && z ? Pauli::Y : x ? Pauli::X : Pauli::Z});
                if (x && z) {
                    term.coefficient *= Complex{0, -1};
                }
            }
        }
        terms.push_back(std::move(term));
    }
    return terms;
}

} // namespace

std::vector<StateVector::Amplitude> linearCombinationAction(const StateVector& input,
    const std::vector<LinearCombinationTerm>& terms) {
    const auto oracles = compileLcu(input, terms);
    auto joint = prepareJoint(input, oracles);
    select(joint, oracles);
    auto result = project(joint, oracles);
    for (auto& value : result) {
        value *= oracles.normalization;
    }
    return result;
}

PostselectedState postselectLinearCombination(const StateVector& input,
    const std::vector<LinearCombinationTerm>& terms) {
    const auto oracles = compileLcu(input, terms);
    auto joint = prepareJoint(input, oracles);
    select(joint, oracles);
    return normalize(input.qubits(), project(joint, oracles));
}

PostselectedState taylorEvolution(const StateVector& input, const std::vector<HamiltonianTerm>& h,
    double time, std::size_t segments, std::size_t order, bool imaginary) {
    if (!std::isfinite(time) || (imaginary && time < 0) || segments == 0 || segments > 1000 ||
        order == 0 || order > 24 || input.qubits() > 10) {
        throw std::invalid_argument("Invalid Taylor evolution settings");
    }
    const auto step = time / static_cast<double>(segments);
    const auto terms = taylorTerms(h, input.qubits(), imaginary ? Complex{-step,0} : Complex{0,-step},
                                   order);
    PostselectedState output{input, 1};
    for (std::size_t segment = 0; segment < segments; ++segment) {
        auto next = postselectLinearCombination(output.state, terms);
        output.state = std::move(next.state);
        output.weight *= next.weight;
    }
    return output;
}

std::vector<double> qubitizationMoments(const StateVector& input,
    const std::vector<HamiltonianTerm>& h, std::size_t degree) {
    if (degree > 256) {
        throw std::invalid_argument("Qubitization degree exceeds 256");
    }
    const auto oracles = compileLcu(input, realLcu(h));
    auto state = prepareJoint(input, oracles);
    std::vector<double> result;
    for (std::size_t index = 0; index <= degree; ++index) {
        const auto projected = project(state, oracles);
        Complex mean{};
        for (std::size_t p = 0; p < projected.size(); ++p) {
            mean += std::conj(input.amplitudes()[p]) * projected[p];
        }
        result.push_back(mean.real());
        if (index < degree) {
            walkStep(state, oracles);
        }
    }
    return result;
}

std::vector<StateVector::Amplitude> qsvtPolynomial(const StateVector& input,
    const std::vector<HamiltonianTerm>& h, const std::vector<double>& phases) {
    if (phases.empty() || phases.size() > 257 ||
        !std::all_of(phases.begin(), phases.end(), [](double phase) { return std::isfinite(phase); })) {
        throw std::invalid_argument("QSVT requires one to 257 finite projector phases");
    }
    const auto oracle = compileLcu(input, realLcu(h));
    auto state = prepareJoint(input, oracle);
    for (std::size_t step = 0; step < phases.size(); ++step) {
        const auto projection = project(state, oracle);
        const auto minus = std::polar(1.0, -phases[step]);
        const auto delta = std::polar(1.0, phases[step]) - minus;
        for (std::size_t index = 0; index < oracle.prepare.size(); ++index) {
            for (std::size_t basis = 0; basis < oracle.cells; ++basis) {
                auto& value = state[index * oracle.cells + basis];
                value = minus * value + delta * oracle.prepare[index] * projection[basis];
            }
        }
        if (step + 1 < phases.size()) {
            select(state, oracle);
        }
    }
    return project(state, oracle);
}

StateVector qubitizedEvolution(const StateVector& input, const std::vector<HamiltonianTerm>& h,
    double time, std::size_t degree) {
    const auto oracles = compileLcu(input, realLcu(h));
    const auto scaled = time * oracles.normalization;
    if (!std::isfinite(scaled) || std::abs(scaled) > 64 || degree == 0 || degree > 256) {
        throw std::invalid_argument("Qubitized evolution exceeds the supported time or degree");
    }
    const auto samples = std::max<std::size_t>(256, 2 * (degree + 1));
    std::vector<Complex> coefficients(degree + 1);
    for (std::size_t k = 0; k < samples; ++k) {
        const auto angle = (static_cast<double>(k) + 0.5) * pi / samples;
        const auto value = std::polar(1.0, -scaled * std::cos(angle));
        for (std::size_t n = 0; n <= degree; ++n) {
            coefficients[n] += value * std::cos(n * angle) * (n == 0 ? 1.0 : 2.0) /
                               static_cast<double>(samples);
        }
    }
    auto state = prepareJoint(input, oracles);
    std::vector<Complex> output(oracles.cells);
    for (std::size_t n = 0; n <= degree; ++n) {
        const auto value = project(state, oracles);
        for (std::size_t p = 0; p < output.size(); ++p) {
            output[p] += coefficients[n] * value[p];
        }
        if (n < degree) {
            walkStep(state, oracles);
        }
    }
    return normalize(input.qubits(), std::move(output)).state;
}

Circuit interactionPicture(std::size_t qubits, const std::vector<HamiltonianTerm>& diagonal,
    const std::vector<HamiltonianTerm>& perturbation, double time, std::size_t slices) {
    if (!(slices > 0 && slices <= 1000) || !std::isfinite(time)) {
        throw std::invalid_argument("Invalid interaction-picture slices or time");
    }
    for (const auto& term : diagonal) {
        for (const auto& op : term.operators) {
            if (op.pauli != Pauli::Z) {
                throw std::invalid_argument("Reference interaction picture requires diagonal drift");
            }
        }
    }
    Circuit circuit{qubits, 0};
    const auto append = [&](const auto& terms, double interval) {
        const auto segment = hamiltonianEvolution(qubits, terms, interval, 1);
        circuit.instructions.insert(circuit.instructions.end(), segment.instructions.begin(),
                                    segment.instructions.end());
    };
    const auto dt = time / static_cast<double>(slices);
    for (std::size_t index = 0; index < slices; ++index) {
        const auto midpoint = (index + 0.5) * dt;
        append(diagonal, midpoint);
        append(perturbation, dt);
        append(diagonal, -midpoint);
    }
    append(diagonal, time);
    return circuit;
}

double singleExcitationEquationOfMotion(const StateVector& reference,
    const std::vector<HamiltonianTerm>& h, Qubit occupied, Qubit virtualOrbital) {
    if (occupied >= reference.qubits() || virtualOrbital >= reference.qubits() ||
        occupied == virtualOrbital || reference.qubits() > 10) {
        throw std::invalid_argument("Invalid fermion excitation orbitals");
    }
    std::vector<std::pair<double, PauliMask>> terms;
    for (const auto& term : h) {
        if (!std::isfinite(term.coefficient)) {
            throw std::invalid_argument("Nonfinite equation-of-motion Hamiltonian");
        }
        terms.push_back({term.coefficient, compilePauli(term.operators, reference.qubits())});
    }
    const auto hamiltonian = [&](const std::vector<Complex>& state) {
        std::vector<Complex> output(state.size());
        for (const auto& [weight, mask] : terms) {
            for (std::size_t basis = 0; basis < state.size(); ++basis) {
                output[basis ^ mask.x] += weight * (odd(mask.z & basis) ? -mask.phase : mask.phase) *
                                          state[basis];
            }
        }
        return output;
    };
    const auto excite = [](const std::vector<Complex>& state, Qubit from, Qubit to) {
        const auto fromMask = std::size_t{1} << from;
        const auto toMask = std::size_t{1} << to;
        std::vector<Complex> output(state.size());
        for (std::size_t basis = 0; basis < state.size(); ++basis) {
            if ((basis & (fromMask | toMask)) == fromMask) {
                const auto intermediate = basis ^ fromMask;
                const bool sign = odd(basis & (fromMask - 1)) != odd(intermediate & (toMask - 1));
                output[intermediate | toMask] = sign ? -state[basis] : state[basis];
            }
        }
        return output;
    };
    const auto inner = [](const auto& left, const auto& right) {
        Complex result{};
        for (std::size_t i = 0; i < left.size(); ++i) {
            result += std::conj(left[i]) * right[i];
        }
        return result.real();
    };
    const auto& ground = reference.amplitudes();
    const auto raised = excite(ground, occupied, virtualOrbital);
    const auto lowered = excite(ground, virtualOrbital, occupied);
    const auto denominator = inner(raised, raised) - inner(lowered, lowered);
    if (!(denominator > 1e-12)) {
        throw std::invalid_argument("Excitation metric must be positive");
    }
    const auto evolved = hamiltonian(ground);
    const auto numerator = inner(raised, hamiltonian(raised)) + inner(lowered, hamiltonian(lowered)) -
        inner(raised, excite(evolved, occupied, virtualOrbital)) -
        inner(lowered, excite(evolved, virtualOrbital, occupied));
    return numerator / denominator;
}

} // namespace qubitica::algorithms
