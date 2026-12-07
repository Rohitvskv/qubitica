#include "state_vector.h"
#include "state_vector_workers.h"
#include "gate_decomposition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace qubitica {
namespace {

using Complex = StateVector::Amplitude;
using Matrix = std::array<Complex, 4>;

Matrix phase(double angle) {
    return {1, 0, 0, std::polar(1.0, angle)};
}

Matrix universal(double theta, double phi, double lambda) {
    const auto cosine = std::cos(theta / 2);
    const auto sine = std::sin(theta / 2);
    return {cosine, -std::polar(1.0, lambda) * sine,
            std::polar(1.0, phi) * sine, std::polar(1.0, phi) * std::polar(1.0, lambda) * cosine};
}

Matrix matrixFor(const GateOperation& operation) {
    constexpr Complex imaginary{0, 1};
    const auto pi = std::acos(-1.0);
    const auto h = std::sqrt(0.5);
    const auto& p = operation.parameters;

    switch (operation.gate) {
        case Gate::I: return {1, 0, 0, 1};
        case Gate::X: case Gate::CX: case Gate::CCX: case Gate::MCX:
            return {0, 1, 1, 0};
        case Gate::Y: case Gate::CY: case Gate::CCY: case Gate::MCY:
            return {0, -imaginary, imaginary, 0};
        case Gate::Z: case Gate::CZ: case Gate::CCZ: case Gate::MCZ:
            return {1, 0, 0, -1};
        case Gate::H: case Gate::CH: case Gate::CCH:
            return {h, h, h, -h};
        case Gate::S: case Gate::CS: return {1, 0, 0, imaginary};
        case Gate::Sdg: return {1, 0, 0, -imaginary};
        case Gate::T: case Gate::CT: return phase(pi / 4);
        case Gate::Tdg: return phase(-pi / 4);
        case Gate::P: case Gate::CP: case Gate::CCP: case Gate::MCP: case Gate::U1:
            return phase(p[0]);
        case Gate::Rx: case Gate::CRx: {
            const auto cosine = std::cos(p[0] / 2);
            const auto sine = -imaginary * std::sin(p[0] / 2);
            return {cosine, sine, sine, cosine};
        }
        case Gate::Ry: case Gate::CRy: {
            const auto cosine = std::cos(p[0] / 2);
            const auto sine = std::sin(p[0] / 2);
            return {cosine, -sine, sine, cosine};
        }
        case Gate::Rz: case Gate::CRz:
            return {std::polar(1.0, -p[0] / 2), 0, 0, std::polar(1.0, p[0] / 2)};
        case Gate::U2: return universal(pi / 2, p[0], p[1]);
        case Gate::U: case Gate::U3: return universal(p[0], p[1], p[2]);
        case Gate::CU: case Gate::MCU: {
            auto matrix = universal(p[0], p[1], p[2]);
            const auto phaseFactor = std::polar(1.0, p[3]);
            for (auto& entry : matrix) {
                entry *= phaseFactor;
            }
            return matrix;
        }
        case Gate::SqrtX: case Gate::SX: return {(1.0 + imaginary) / 2.0,
            (1.0 - imaginary) / 2.0, (1.0 - imaginary) / 2.0, (1.0 + imaginary) / 2.0};
        case Gate::SqrtXdg: case Gate::SXdg: return {(1.0 - imaginary) / 2.0,
            (1.0 + imaginary) / 2.0, (1.0 + imaginary) / 2.0, (1.0 - imaginary) / 2.0};
        case Gate::SqrtY: return {(1.0 + imaginary) / 2.0,
            -(1.0 + imaginary) / 2.0, (1.0 + imaginary) / 2.0, (1.0 + imaginary) / 2.0};
        case Gate::SqrtYdg: return {(1.0 - imaginary) / 2.0,
            (1.0 - imaginary) / 2.0, -(1.0 - imaginary) / 2.0, (1.0 - imaginary) / 2.0};
        case Gate::Braid: case Gate::AnyonBraid: {
            const auto trivial = std::polar(1.0, -p[1] * 4 * pi / 5);
            const auto nontrivial = std::polar(1.0, p[1] * 3 * pi / 5);
            if (p[0] == 1) {
                return {trivial, 0, 0, nontrivial};
            }
            const auto a = 2 / (1 + std::sqrt(5.0));
            const auto b = std::sqrt(a);
            const auto mixing = a * b * (trivial - nontrivial);
            return {a*a*trivial + b*b*nontrivial, mixing, mixing,
                    b*b*trivial + a*a*nontrivial};
        }
        case Gate::SqrtZ: return phase(pi / 2);
        case Gate::X90: return {h, -imaginary * h, -imaginary * h, h};
        case Gate::Xm90: return {h, imaginary * h, imaginary * h, h};
        case Gate::Y90: return {h, -h, h, h};
        case Gate::Ym90: return {h, h, -h, h};
        case Gate::X180: return {0, -imaginary, -imaginary, 0};
        case Gate::Y180: return {0, -1, 1, 0};
        default: break;
    }
    throw std::invalid_argument("Gate does not have a single-target matrix");
}

using TwoQubitMatrix = std::array<Complex, 16>;

TwoQubitMatrix exchange(Complex diagonal, Complex upper, Complex lower, Complex last = 1) {
    return {1, 0, 0, 0, 0, diagonal, upper, 0,
            0, lower, diagonal, 0, 0, 0, 0, last};
}

// The first target is the low bit of the local matrix index.
TwoQubitMatrix twoQubitMatrix(const GateOperation& operation) {
    constexpr Complex i{0, 1};
    const double h = std::sqrt(0.5);
    const auto& p = operation.parameters;
    switch (operation.gate) {
        case Gate::Swap: case Gate::CSwap: return exchange(0, 1, 1);
        case Gate::SqrtSwap: return exchange((1.0 + i) / 2.0, (1.0 - i) / 2.0, (1.0 - i) / 2.0);
        case Gate::SqrtSwapdg: return exchange((1.0 - i) / 2.0, (1.0 + i) / 2.0, (1.0 + i) / 2.0);
        case Gate::ISwap: return exchange(0, i, i);
        case Gate::ISwapdg: return exchange(0, -i, -i);
        case Gate::SqrtISwap: return exchange(h, i * h, i * h);
        case Gate::SqrtISwapdg: return exchange(h, -i * h, -i * h);
        case Gate::FSwap: return exchange(0, 1, 1, -1);
        case Gate::FSim: case Gate::FermionicSimulation:
            return exchange(std::cos(p[0]), -i * std::sin(p[0]),
                            -i * std::sin(p[0]), std::polar(1.0, -p[1]));
        case Gate::Matchgate: {
            auto even = universal(p[0], p[1], p[2]);
            auto odd = universal(p[3], p[4], p[5]);
            const auto evenFactor = std::polar(1.0, p[6]) * std::polar(1.0, -p[1] / 2) *
                                    std::polar(1.0, -p[2] / 2);
            const auto oddFactor = std::polar(1.0, p[6]) * std::polar(1.0, -p[4] / 2) *
                                   std::polar(1.0, -p[5] / 2);
            for (std::size_t index = 0; index < even.size(); ++index) {
                even[index] *= evenFactor;
                odd[index] *= oddFactor;
            }
            return {even[0],0,0,even[1], 0,odd[0],odd[1],0,
                    0,odd[2],odd[3],0, even[2],0,0,even[3]};
        }
        case Gate::Givens:
            return exchange(std::cos(p[0]), -std::sin(p[0]), std::sin(p[0]));
        case Gate::XX: return {0,0,0,1, 0,0,1,0, 0,1,0,0, 1,0,0,0};
        case Gate::YY: return {0,0,0,-1, 0,0,1,0, 0,1,0,0, -1,0,0,0};
        case Gate::ZZ: return {1,0,0,0, 0,-1,0,0, 0,0,-1,0, 0,0,0,1};
        case Gate::XY: return {0,0,0,-i, 0,0,-i,0, 0,i,0,0, i,0,0,0};
        case Gate::ECR:
            return {0,h,0,i*h, h,0,-i*h,0, 0,i*h,0,h, -i*h,0,h,0};
        case Gate::RXX: case Gate::MS: case Gate::RYY: case Gate::RZZ:
        case Gate::RXY: case Gate::CR: {
            TwoQubitMatrix pauli;
            switch (operation.gate) {
                case Gate::RYY: pauli = twoQubitMatrix({Gate::YY, {}}); break;
                case Gate::RZZ: pauli = twoQubitMatrix({Gate::ZZ, {}}); break;
                case Gate::RXY: pauli = twoQubitMatrix({Gate::XY, {}}); break;
                // ZX, with Z on the first target and X on the second.
                case Gate::CR: pauli = {0,0,1,0, 0,0,0,-1, 1,0,0,0, 0,-1,0,0}; break;
                default: pauli = twoQubitMatrix({Gate::XX, {}}); break;
            }
            const auto sine = -i * std::sin(p[0] / 2);
            const auto cosine = std::cos(p[0] / 2);
            for (std::size_t index = 0; index < pauli.size(); ++index) {
                pauli[index] *= sine;
                if (index % 5 == 0) {
                    pauli[index] += cosine;
                }
            }
            return pauli;
        }
        default: throw std::invalid_argument("Gate does not have a two-target matrix");
    }
}

struct GateMasks {
    std::size_t targets;
    std::size_t controls;
};

GateMasks validateGate(const GateOperation& operation, std::size_t qubits) {
    const auto& definition = gateDefinition(operation.gate);
    if (operation.targets.empty() ||
        (definition.targets != 0 && operation.targets.size() != definition.targets) ||
        operation.controls.size() < definition.minimumControls ||
        operation.controls.size() > definition.maximumControls ||
        operation.parameters.size() != definition.parameters) {
        throw std::invalid_argument("Incorrect number of targets, controls, or parameters");
    }

    for (const auto parameter : operation.parameters) {
        if (!std::isfinite(parameter)) {
            throw std::invalid_argument("Gate parameters must be finite");
        }
    }

    std::size_t used = 0;
    const auto maskFor = [&used, qubits](const std::vector<Qubit>& wires) {
        std::size_t mask = 0;
        for (const auto wire : wires) {
            if (wire >= qubits) {
                throw std::out_of_range("Gate qubit is outside the register");
            }
            const auto bit = std::size_t{1} << wire;
            if ((used & bit) != 0) {
                throw std::invalid_argument("Gate qubits must be distinct");
            }
            used |= bit;
            mask |= bit;
        }
        return mask;
    };
    const auto targets = maskFor(operation.targets);
    const auto controls = maskFor(operation.controls);

    const bool oracle = operation.gate == Gate::PhaseOracle || operation.gate == Gate::BooleanOracle;
    const bool reflection = operation.gate == Gate::Reflection || operation.gate == Gate::Householder;
    if ((!oracle && !operation.markedInputs.empty()) ||
        (!reflection && !operation.reflectionAxis.empty())) {
        throw std::invalid_argument("Gate does not accept the supplied register data");
    }
    const auto gate = operation.gate;
    const auto width = operation.targets.size();
    const auto dimension = std::size_t{1} << width;
    if (gate == Gate::Braid || gate == Gate::AnyonBraid) {
        const auto& p = operation.parameters;
        if ((p[0] != 1 && p[0] != 2) || (p[1] != 1 && p[1] != -1)) {
            throw std::invalid_argument("Fibonacci braid requires generator 1 or 2 and direction ±1");
        }
    }
    if (gate == Gate::MajoranaBraid) {
        const auto index = operation.parameters[0];
        const auto direction = operation.parameters[1];
        if (index < 0 || index >= 2 * width - 1 || std::floor(index) != index ||
            (direction != 1 && direction != -1)) {
            throw std::invalid_argument("Invalid adjacent Majorana pair or braid direction");
        }
    }
    const bool booleanOracle = gate == Gate::BooleanOracle;
    const bool comparator = gate == Gate::Comparator;
    const bool addition = gate == Gate::Adder || gate == Gate::Subtractor;

    if ((booleanOracle && width < 2) ||
        (comparator && (width < 3 || width % 2 == 0)) ||
        (addition && width % 2 != 0)) {
        throw std::invalid_argument("Incorrect register layout for gate");
    }

    if (reflection) {
        double norm = 0;
        for (const auto& value : operation.reflectionAxis) {
            norm += std::norm(value);
        }
        if (operation.reflectionAxis.size() != dimension || !(std::abs(norm - 1) < 1e-12)) {
            throw std::invalid_argument("Reflection axis must be normalized and match its register");
        }
    }

    const auto oracleDomain = booleanOracle ? dimension / 2 : dimension;
    auto marked = operation.markedInputs;
    std::sort(marked.begin(), marked.end());
    if ((!marked.empty() && marked.back() >= oracleDomain) ||
        std::adjacent_find(marked.begin(), marked.end()) != marked.end()) {
        throw std::invalid_argument("Oracle indices must be unique and within the input register");
    }
    return {targets, controls};
}

} // namespace

void validateStateVectorGate(const GateOperation& operation, std::size_t qubits) {
    if (qubits == 0 || qubits > StateVector::maxQubits) {
        throw std::invalid_argument("State-vector qubit count is outside the supported range");
    }
    validateGate(operation, qubits);
}

StateVector::StateVector(std::size_t qubits) : qubits_(qubits) {
    if (qubits == 0 || qubits > maxQubits) {
        throw std::invalid_argument("State-vector qubit count is outside the supported range");
    }
    amplitudes_.resize(std::size_t{1} << qubits);
    amplitudes_.front() = 1;
}

StateVector StateVector::fromAmplitudes(std::size_t qubits, std::vector<Amplitude> amplitudes) {
    if (qubits == 0 || qubits > maxQubits || amplitudes.size() != (std::size_t{1} << qubits)) {
        throw std::invalid_argument("Amplitudes do not match the state-vector width");
    }
    double norm = 0;
    for (const auto value : amplitudes) {
        norm += std::norm(value);
    }
    if (!(std::abs(norm - 1) < 1e-10)) {
        throw std::invalid_argument("State-vector amplitudes must be normalized");
    }
    return StateVector(qubits, std::move(amplitudes));
}

void StateVector::clear() noexcept {
    std::fill(amplitudes_.begin(), amplitudes_.end(), Amplitude{});
    amplitudes_.front() = 1;
}

bool StateVector::measure(Qubit qubit, double draw) {
    if (qubit >= qubits_) {
        throw std::out_of_range("Measurement qubit is outside the register");
    }
    if (!(draw >= 0 && draw < 1)) {
        throw std::invalid_argument("Measurement draw must be in [0, 1)");
    }
    const auto mask = std::size_t{1} << qubit;
    std::array<double, 2> weights{};
    for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
        weights[(index & mask) != 0] += std::norm(amplitudes_[index]);
    }
    const bool outcome = weights[0] == 0 ||
                         (weights[1] > 0 && draw * (weights[0] + weights[1]) >= weights[0]);
    collapse(mask, outcome ? mask : 0, weights[outcome]);
    return outcome;
}

void StateVector::damp(Qubit qubit, Damping channel, double probability, double draw) {
    if (qubit >= qubits_) {
        throw std::out_of_range("Damping qubit is outside the register");
    }
    if (!(probability >= 0 && probability <= 1) || !(draw >= 0 && draw < 1) ||
        (channel != Damping::Amplitude && channel != Damping::Phase)) {
        throw std::invalid_argument("Invalid damping channel, probability, or draw");
    }
    if (probability == 0) {
        return;
    }

    const auto mask = std::size_t{1} << qubit;
    std::array<double, 2> weights{};
    for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
        weights[(index & mask) != 0] += std::norm(amplitudes_[index]);
    }
    const auto surviving = (1 - probability) * weights[1];
    const auto noJumpWeight = weights[0] + surviving;
    const auto jumpWeight = probability * weights[1];
    const bool jump = noJumpWeight == 0 ||
                      (jumpWeight > 0 && draw * (jumpWeight + noJumpWeight) < jumpWeight);
    if (jump) {
        if (channel == Damping::Phase) {
            collapse(mask, mask, weights[1]);
        } else {
            const auto scale = 1 / std::sqrt(weights[1]);
            for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
                if ((index & mask) == 0) {
                    amplitudes_[index] = amplitudes_[index | mask] * scale;
                    amplitudes_[index | mask] = {};
                }
            }
        }
    } else {
        const auto scaleZero = 1 / std::sqrt(noJumpWeight);
        const auto scaleOne = std::sqrt(1 - probability) * scaleZero;
        for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
            amplitudes_[index] *= (index & mask) == 0 ? scaleZero : scaleOne;
        }
    }
}

StateVector::PreparedGate StateVector::prepare(const GateOperation& operation, std::size_t qubits) {
    using Kernel = PreparedGate::Kernel;
    if (qubits == 0 || qubits > maxQubits)
        throw std::invalid_argument("Prepared gate width is outside the state-vector range");
    const auto masks = validateGate(operation, qubits);
    PreparedGate result(qubits);
    if (operation.gate == Gate::I) return result;
    if (gateDefinition(operation.gate).targets == 0 || operation.targets.size() > 2) {
        result.kernel = Kernel::Complex;
        result.complex = operation;
        return result;
    }
    result.target = std::size_t{1} << operation.targets.front();
    result.controls = masks.controls;
    if (operation.targets.size() == 1) {
        const auto matrix = matrixFor(operation);
        std::copy(matrix.begin(), matrix.end(), result.matrix.begin());
        if (matrix[0] == Complex{} && matrix[3] == Complex{}) {
            result.kernel = matrix[1] == Complex{1} && matrix[2] == Complex{1}
                ? Kernel::SwapPair : Kernel::Pair;
        } else {
            result.kernel = matrix[1] == Complex{} && matrix[2] == Complex{}
                ? Kernel::DiagonalPair : Kernel::Pair;
        }
        return result;
    }
    result.other = masks.targets ^ result.target;
    result.matrix = twoQubitMatrix(operation);
    if (operation.gate == Gate::Swap) {
        result.kernel = Kernel::Swap;
    } else {
        bool diagonal = true;
        for (std::size_t row = 0; row < 4; ++row)
            for (std::size_t column = 0; column < 4; ++column)
                if (row != column && result.matrix[4 * row + column] != Complex{}) diagonal = false;
        result.kernel = diagonal ? Kernel::DiagonalQuad : Kernel::Quad;
    }
    return result;
}

std::optional<StateVector::PreparedGate> StateVector::fusePair(const PreparedGate& first,
                                                              const PreparedGate& second) {
    if (!first.target || first.other || second.other || first.controls || second.controls ||
        first.target != second.target || first.qubits != second.qubits) return std::nullopt;
    PreparedGate fused(first.qubits);
    fused.kernel = PreparedGate::Kernel::Pair;
    fused.target = first.target;
    for (std::size_t row = 0; row < 2; ++row)
        for (std::size_t column = 0; column < 2; ++column)
            fused.matrix[2 * row + column] = second.matrix[2 * row] * first.matrix[column]
                + second.matrix[2 * row + 1] * first.matrix[2 + column];
    return fused;
}

namespace {
std::size_t insertZeroBit(std::size_t index, std::size_t bit) {
    return (index & (bit - 1)) | ((index & ~(bit - 1)) << 1);
}

} // namespace

void StateVector::apply(const GateOperation& operation) {
    applyPrepared(prepare(operation, qubits_));
}

void StateVector::applyPrepared(const PreparedGate& gate, unsigned threads) {
    using Kernel = PreparedGate::Kernel;
    if (threads == 0 || threads > 4)
        throw std::invalid_argument("Prepared gate thread budget is invalid");
    if (threads == 1 || qubits_ < 18 || gate.kernel == Kernel::Identity || gate.kernel == Kernel::Complex) {
        applyWithWorkers(gate, nullptr);
        return;
    }
    detail::StateVectorWorkers workers(threads);
    applyWithWorkers(gate, &workers);
}

void StateVector::applyWithWorkers(const PreparedGate& gate, detail::StateVectorWorkers* workers) {
    using Kernel = PreparedGate::Kernel;
    if (gate.qubits != qubits_)
        throw std::invalid_argument("Prepared gate width does not match the state");
    if (gate.kernel == Kernel::Identity) return;
    if (gate.kernel == Kernel::Complex) {
        applyComplex(*gate.complex);
        return;
    }
    const auto count = amplitudes_.size() / (gate.other ? 4 : 2);
    const auto low = gate.other ? std::min(gate.target, gate.other) : gate.target;
    const auto high = std::max(gate.target, gate.other);
    const auto& matrix = gate.matrix;
    const auto phase = [&](std::size_t index, Complex factor) {
        if (factor != Complex{1}) amplitudes_[index] *= factor;
    };
    const auto applyBlocks = [&](auto operation) {
        const auto work = [&](std::size_t begin, std::size_t end) {
            for (auto block = begin; block < end; ++block) {
                auto base = insertZeroBit(block, low);
                if (gate.other) base = insertZeroBit(base, high);
                if ((base & gate.controls) == gate.controls) operation(base);
            }
        };
        if (workers) workers->run(count, work);
        else work(0, count);
    };
    switch (gate.kernel) {
        case Kernel::SwapPair:
            applyBlocks([&](auto base) { std::swap(amplitudes_[base], amplitudes_[base | gate.target]); });
            break;
        case Kernel::DiagonalPair:
            applyBlocks([&](auto base) { phase(base, matrix[0]); phase(base | gate.target, matrix[3]); });
            break;
        case Kernel::Pair:
            applyBlocks([&](auto base) {
                const auto upper = base | gate.target;
                const auto zero = amplitudes_[base];
                const auto one = amplitudes_[upper];
                amplitudes_[base] = matrix[0] * zero + matrix[1] * one;
                amplitudes_[upper] = matrix[2] * zero + matrix[3] * one;
            });
            break;
        case Kernel::Swap:
            applyBlocks([&](auto base) { std::swap(amplitudes_[base | gate.target], amplitudes_[base | gate.other]); });
            break;
        case Kernel::DiagonalQuad:
            applyBlocks([&](auto base) {
                phase(base, matrix[0]);
                phase(base | gate.target, matrix[5]);
                phase(base | gate.other, matrix[10]);
                phase(base | gate.target | gate.other, matrix[15]);
            });
            break;
        case Kernel::Quad:
            applyBlocks([&](auto base) {
                const std::array<std::size_t, 4> indices{
                    base, base | gate.target, base | gate.other, base | gate.target | gate.other};
                const std::array<Complex, 4> input{
                    amplitudes_[indices[0]], amplitudes_[indices[1]],
                    amplitudes_[indices[2]], amplitudes_[indices[3]]};
                for (std::size_t row = 0; row < input.size(); ++row) {
                    Complex output{};
                    for (std::size_t column = 0; column < input.size(); ++column)
                        output += matrix[4 * row + column] * input[column];
                    amplitudes_[indices[row]] = output;
                }
            });
            break;
        default: break;
    }
}

void StateVector::applyComplex(const GateOperation& operation) {
    const auto masks = validateGate(operation, qubits_);

    if (operation.gate == Gate::I) {
        return;
    }
    if (gateDefinition(operation.gate).targets == 0) {
        applyRegisterGate(operation, masks.targets);
        return;
    }

    const auto target = std::size_t{1} << operation.targets.front();
    if (operation.gate == Gate::Carry || operation.gate == Gate::InverseCarry) {
        // Targets are carry-in, a, b, carry-out as in the reversible ripple-carry primitive.
        const auto& q = operation.targets;
        if (operation.gate == Gate::Carry) {
            apply({Gate::CCX, {q[3]}, {q[1], q[2]}});
            apply({Gate::CX, {q[2]}, {q[1]}});
            apply({Gate::CCX, {q[3]}, {q[0], q[2]}});
        } else {
            apply({Gate::CCX, {q[3]}, {q[0], q[2]}});
            apply({Gate::CX, {q[2]}, {q[1]}});
            apply({Gate::CCX, {q[3]}, {q[1], q[2]}});
        }
        return;
    }
    if (operation.gate == Gate::LogicalCnot) {
        for (std::size_t index = 0; index < 3; ++index) {
            apply({Gate::CX, {operation.targets[index + 3]}, {operation.targets[index]}});
        }
        return;
    }
    if (operation.targets.size() == 3 &&
        operation.gate != Gate::Margolus && operation.gate != Gate::Peres) {
        // Encode/decode for the three-qubit repetition code, |b> -> |bbb>.
        const auto& q = operation.targets;
        Gate physical;
        switch (operation.gate) {
            case Gate::LogicalX: physical = Gate::X; break;
            case Gate::LogicalY: physical = Gate::Y; break;
            case Gate::LogicalZ: physical = Gate::Z; break;
            case Gate::LogicalH: physical = Gate::H; break;
            case Gate::LogicalS: physical = Gate::S; break;
            case Gate::LogicalT: physical = Gate::T; break;
            default: throw std::invalid_argument("Unknown three-qubit logical gate");
        }
        apply({Gate::CX, {q[1]}, {q[0]}});
        apply({Gate::CX, {q[2]}, {q[0]}});
        apply({physical, {q[0]}});
        apply({Gate::CX, {q[2]}, {q[0]}});
        apply({Gate::CX, {q[1]}, {q[0]}});
        return;
    }
    if (operation.targets.size() == 3) {
        const auto second = std::size_t{1} << operation.targets[1];
        const auto third = std::size_t{1} << operation.targets[2];
        for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
            const auto local = index & masks.targets;
            if (local == (target | second)) {
                std::swap(amplitudes_[index], amplitudes_[index | third]);
            }
            if (operation.gate == Gate::Margolus && local == (target | third)) {
                amplitudes_[index] = -amplitudes_[index];
            }
        }
        if (operation.gate == Gate::Peres) {
            apply({Gate::CX, {operation.targets[1]}, {operation.targets[0]}});
        }
        return;
    }
    throw std::logic_error("Unexpected complex gate");
}

void StateVector::applyRegisterGate(const GateOperation& operation, std::size_t targetMask) {
    const auto gate = operation.gate;
    const auto& wires = operation.targets;
    const auto width = wires.size();
    const auto dimension = std::size_t{1} << width;
    if (gate == Gate::MajoranaBraid) {
        const auto index = operation.parameters[0];
        const auto direction = operation.parameters[1];
        const auto first = static_cast<std::size_t>(index);
        const auto mode = first / 2;
        const auto angle = -direction * std::acos(-1.0) / 2;
        if (first % 2 == 0) {
            apply({Gate::Rz, {wires[mode]}, {}, {angle}});
        } else {
            apply({Gate::RXX, {wires[mode], wires[mode + 1]}, {}, {angle}});
        }
        return;
    }
    if (gate == Gate::QFT || gate == Gate::InverseQFT) {
        detail::applyFourier(operation, [this](const GateOperation& local) { apply(local); });
        return;
    }

    const bool booleanOracle = gate == Gate::BooleanOracle;
    const bool comparator = gate == Gate::Comparator;
    const bool addition = gate == Gate::Adder || gate == Gate::Subtractor;
    const bool reflection = gate == Gate::Reflection || gate == Gate::Householder;
    const auto oracleDomain = booleanOracle ? dimension / 2 : dimension;

    std::vector<std::size_t> offsets(dimension);
    for (std::size_t bit = 0; bit < width; ++bit) {
        const auto span = std::size_t{1} << bit;
        const auto physicalBit = std::size_t{1} << wires[bit];
        for (std::size_t index = 0; index < span; ++index) {
            offsets[index + span] = offsets[index] | physicalBit;
        }
    }

    const bool permutation = addition || gate == Gate::Incrementer || gate == Gate::Decrementer;
    std::vector<Complex> input(permutation ? dimension : 0);
    const auto half = width / 2;
    const auto registerSize = std::size_t{1} << half;
    const auto registerMask = registerSize - 1;

    for (std::size_t base = 0; base < amplitudes_.size(); ++base) {
        if ((base & targetMask) != 0) {
            continue;
        }
        if (gate == Gate::PhaseOracle || booleanOracle) {
            for (const auto index : operation.markedInputs) {
                auto& value = amplitudes_[base | offsets[index]];
                if (booleanOracle) {
                    std::swap(value, amplitudes_[base | offsets[index + oracleDomain]]);
                } else {
                    value = -value;
                }
            }
        } else if (comparator) {
            for (std::size_t lhs = 0; lhs < registerSize; ++lhs) {
                for (std::size_t rhs = 0; rhs < lhs; ++rhs) {
                    const auto index = lhs | (rhs << half);
                    std::swap(amplitudes_[base | offsets[index]],
                              amplitudes_[base | offsets[index + dimension / 2]]);
                }
            }
        } else if (reflection || gate == Gate::GroverDiffusion) {
            Complex projection{};
            for (std::size_t index = 0; index < dimension; ++index) {
                const auto value = amplitudes_[base | offsets[index]];
                projection += reflection ? std::conj(operation.reflectionAxis[index]) * value : value;
            }
            for (std::size_t index = 0; index < dimension; ++index) {
                auto& value = amplitudes_[base | offsets[index]];
                if (reflection) {
                    const auto reflected = 2.0 * operation.reflectionAxis[index] * projection - value;
                    value = gate == Gate::Householder ? -reflected : reflected;
                } else {
                    value = 2.0 * projection / static_cast<double>(dimension) - value;
                }
            }
        } else {
            for (std::size_t index = 0; index < dimension; ++index) {
                input[index] = amplitudes_[base | offsets[index]];
            }
            for (std::size_t index = 0; index < dimension; ++index) {
                auto destination = (index + (gate == Gate::Incrementer ? 1 : dimension - 1)) %
                                   dimension;
                if (addition) {
                    const auto lhs = index & registerMask;
                    const auto rhs = index >> half;
                    const auto result = gate == Gate::Adder ? rhs + lhs : rhs + registerSize - lhs;
                    destination = lhs | ((result & registerMask) << half);
                }
                amplitudes_[base | offsets[destination]] = input[index];
            }
        }
    }
}

double StateVector::postselect(const std::vector<std::pair<Qubit, bool>>& outcomes) {
    std::size_t mask = 0;
    std::size_t selected = 0;
    for (const auto& [qubit, bit] : outcomes) {
        if (qubit >= qubits_ || (mask & (std::size_t{1} << qubit)) != 0) {
            throw std::invalid_argument("Postselection requires distinct, valid wires");
        }
        const auto wire = std::size_t{1} << qubit;
        mask |= wire;
        if (bit) {
            selected |= wire;
        }
    }
    double weight = 0;
    for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
        if ((index & mask) == selected) {
            weight += std::norm(amplitudes_[index]);
        }
    }
    if (weight > 0) {
        collapse(mask, selected, weight);
    }
    return weight;
}

void StateVector::collapse(std::size_t mask, std::size_t selected, double weight) {
    const auto scale = 1 / std::sqrt(weight);
    for (std::size_t index = 0; index < amplitudes_.size(); ++index) {
        amplitudes_[index] = (index & mask) == selected ? amplitudes_[index] * scale : Complex{};
    }
}

double StateVector::probability(std::size_t basisIndex) const {
    return std::norm(amplitudes_.at(basisIndex));
}

StateVector simulateStateVector(const Circuit& circuit, std::size_t qubitLimit) {
    if (circuit.qubits == 0 || circuit.qubits > std::min(qubitLimit, StateVector::maxQubits)) {
        throw std::invalid_argument("Circuit exceeds the configured state-vector qubit range");
    }

    for (const auto& instruction : circuit.instructions) {
        if (instruction.condition || !std::holds_alternative<GateOperation>(instruction.operation)) {
            throw std::invalid_argument("Measurement, reset, and conditions require the shot engine");
        }
    }

    StateVector state(circuit.qubits);
    for (const auto& instruction : circuit.instructions) {
        state.apply(std::get<GateOperation>(instruction.operation));
    }
    return state;
}

} // namespace qubitica
