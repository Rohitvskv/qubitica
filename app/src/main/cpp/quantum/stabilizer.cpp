#include "engine_compute.h"
#include "stabilizer.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace qubitica {
namespace {

constexpr std::size_t wordBits = 64;
using Word = std::uint64_t;

bool bit(const std::vector<Word>& words, Qubit qubit) {
    return (words[qubit / wordBits] >> (qubit % wordBits)) & 1;
}

void toggle(std::vector<Word>& words, Qubit qubit) {
    words[qubit / wordBits] ^= Word{1} << (qubit % wordBits);
}

bool parity(Word value) {
    value ^= value >> 32;
    value ^= value >> 16;
    value ^= value >> 8;
    value ^= value >> 4;
    return (0x6996U >> (value & 15)) & 1;
}

std::size_t wordCount(std::size_t qubits) {
    return (qubits + wordBits - 1) / wordBits;
}

std::size_t checkedQubits(std::size_t qubits) {
    if (qubits == 0 || qubits > StabilizerState::maxQubits) {
        throw std::invalid_argument("Stabilizer qubit count is outside the supported range");
    }
    return qubits;
}

enum class Primitive { H, S, Sdg, X, Y, Z, Cx };
enum class Axis { X, Y, Z };

int quarterTurns(double angle) {
    const auto halfPi = std::acos(-1.0) / 2;
    const auto reduced = std::remainder(angle, 4 * halfPi);
    const auto turns = std::round(reduced / halfPi);
    if (!std::isfinite(angle) || std::abs(reduced - turns * halfPi) > 1e-12) {
        throw std::invalid_argument("Stabilizer rotations must be multiples of pi/2");
    }
    return (static_cast<int>(turns) + 4) % 4;
}

void validateOperands(const GateOperation& operation, std::size_t qubits) {
    checkedQubits(qubits);
    const auto& definition = gateDefinition(operation.gate);
    if (operation.targets.empty() ||
        (definition.targets != 0 && operation.targets.size() != definition.targets) ||
        operation.controls.size() < definition.minimumControls ||
        operation.controls.size() > definition.maximumControls ||
        operation.parameters.size() != definition.parameters ||
        !operation.markedInputs.empty() || !operation.reflectionAxis.empty()) {
        throw std::invalid_argument("Invalid stabilizer gate operands");
    }

    if (operation.targets.size() == 1 && operation.controls.empty()) {
        if (operation.targets.front() >= qubits) {
            throw std::out_of_range("Stabilizer gate wire is outside the register");
        }
        return;
    }
    // This also validates wide operations before the lowering step rejects unsupported gates.
    std::vector<bool> used(qubits);
    for (const auto* wires : {&operation.targets, &operation.controls}) {
        for (const auto wire : *wires) {
            if (wire >= qubits) {
                throw std::out_of_range("Stabilizer gate wire is outside the register");
            }
            if (used[wire]) {
                throw std::invalid_argument("Stabilizer gate wires must be distinct");
            }
            used[wire] = true;
        }
    }
}

template<typename Emit>
void lower(const GateOperation& operation, const Emit& emit) {
    const auto first = operation.targets.front();
    const auto single = [&](Primitive gate, Qubit wire) { emit(gate, wire, wire); };
    const auto cx = [&](Qubit control, Qubit target) { emit(Primitive::Cx, control, target); };
    const auto cz = [&](Qubit control, Qubit target) {
        single(Primitive::H, target);
        cx(control, target);
        single(Primitive::H, target);
    };
    const auto swap = [&](Qubit a, Qubit b) {
        cx(a, b);
        cx(b, a);
        cx(a, b);
    };
    const auto rotateZ = [&](Qubit wire, int turns) {
        if (turns != 0) {
            single(turns == 1 ? Primitive::S : turns == 2 ? Primitive::Z : Primitive::Sdg, wire);
        }
    };
    const auto basis = [&](Qubit wire, Axis axis, bool inverse) {
        if (axis == Axis::Y && !inverse) {
            single(Primitive::Sdg, wire);
        }
        if (axis != Axis::Z) {
            single(Primitive::H, wire);
        }
        if (axis == Axis::Y && inverse) {
            single(Primitive::S, wire);
        }
    };
    const auto rotate = [&](Axis axis, int turns) {
        if (turns == 0) {
            return;
        }
        basis(first, axis, false);
        rotateZ(first, turns);
        basis(first, axis, true);
    };
    const auto pair = [&](Qubit left, Qubit right, Axis a, Axis b, int turns) {
        if (turns == 0) {
            return;
        }
        basis(left, a, false);
        basis(right, b, false);
        cx(left, right);
        rotateZ(right, turns);
        cx(left, right);
        basis(right, b, true);
        basis(left, a, true);
    };
    const auto rotatePair = [&](Axis a, Axis b, int turns) {
        pair(first, operation.targets[1], a, b, turns);
    };
    const auto controlledPauli = [&](Axis axis) {
        const auto control = operation.controls[0];
        if (axis == Axis::Z) {
            cz(control, first);
            return;
        }
        if (axis == Axis::Y) {
            single(Primitive::Sdg, first);
        }
        cx(control, first);
        if (axis == Axis::Y) {
            single(Primitive::S, first);
        }
    };
    const auto gate = operation.gate;
    switch (gate) {
        case Gate::I: return;
        case Gate::X: case Gate::X180: single(Primitive::X, first); return;
        case Gate::Y: case Gate::Y180: single(Primitive::Y, first); return;
        case Gate::Z: single(Primitive::Z, first); return;
        case Gate::H: single(Primitive::H, first); return;
        case Gate::S: case Gate::SqrtZ: single(Primitive::S, first); return;
        case Gate::Sdg: single(Primitive::Sdg, first); return;
        case Gate::SqrtX: case Gate::SX: case Gate::X90: rotate(Axis::X, 1); return;
        case Gate::SqrtXdg: case Gate::SXdg: case Gate::Xm90: rotate(Axis::X, 3); return;
        case Gate::SqrtY: case Gate::Y90: rotate(Axis::Y, 1); return;
        case Gate::SqrtYdg: case Gate::Ym90: rotate(Axis::Y, 3); return;
        case Gate::Rx: rotate(Axis::X, quarterTurns(operation.parameters[0])); return;
        case Gate::Ry: rotate(Axis::Y, quarterTurns(operation.parameters[0])); return;
        case Gate::Rz: case Gate::P: case Gate::U1:
            rotateZ(first, quarterTurns(operation.parameters[0])); return;
        case Gate::U: case Gate::U2: case Gate::U3: {
            const bool u2 = gate == Gate::U2;
            const auto& parameters = operation.parameters;
            const auto lambda = quarterTurns(parameters[u2 ? 1 : 2]);
            const auto theta = u2 ? 1 : quarterTurns(parameters[0]);
            const auto phi = quarterTurns(parameters[u2 ? 0 : 1]);
            rotateZ(first, lambda);
            rotate(Axis::Y, theta);
            rotateZ(first, phi);
            return;
        }
        case Gate::CX: case Gate::CY: case Gate::CZ:
        case Gate::MCX: case Gate::MCY: case Gate::MCZ:
            if (operation.controls.size() == 1) {
                const auto axis = gate == Gate::CX || gate == Gate::MCX ? Axis::X :
                    gate == Gate::CY || gate == Gate::MCY ? Axis::Y : Axis::Z;
                controlledPauli(axis);
                return;
            }
            break;
        case Gate::CP: case Gate::CCP: case Gate::MCP: {
            const auto turns = quarterTurns(operation.parameters[0]);
            if (turns == 0) {
                return;
            }
            if (turns == 2 && operation.controls.size() == 1) {
                cz(operation.controls[0], first);
                return;
            }
            break;
        }
        case Gate::CRx: case Gate::CRy: case Gate::CRz: {
            // A 2π controlled rotation is Z on the control, so retain 4π periodicity.
            const auto pi = std::acos(-1.0);
            const auto angle = operation.parameters[0];
            if (!std::isfinite(angle)) {
                break;
            }
            const auto reduced = std::remainder(angle, 4 * pi);
            const auto count = std::round(reduced / pi);
            if (std::abs(reduced - count * pi) > 1e-12) {
                break;
            }
            const auto turns = (static_cast<int>(count) + 4) % 4;
            rotateZ(operation.controls[0], (4 - turns) % 4);
            if (turns % 2 != 0) {
                controlledPauli(gate == Gate::CRx ? Axis::X : gate == Gate::CRy ? Axis::Y : Axis::Z);
            }
            return;
        }
        case Gate::Swap: swap(first, operation.targets[1]); return;
        case Gate::FSwap:
            cz(first, operation.targets[1]);
            swap(first, operation.targets[1]);
            return;
        case Gate::ISwap: case Gate::ISwapdg: {
            const auto phase = gate == Gate::ISwap ? Primitive::S : Primitive::Sdg;
            single(phase, first);
            single(phase, operation.targets[1]);
            cz(first, operation.targets[1]);
            swap(first, operation.targets[1]);
            return;
        }
        case Gate::XX: case Gate::YY: case Gate::ZZ: case Gate::XY:
            single(gate == Gate::ZZ ? Primitive::Z : gate == Gate::YY ? Primitive::Y : Primitive::X,
                   first);
            single(gate == Gate::ZZ ? Primitive::Z : gate == Gate::XX ? Primitive::X : Primitive::Y,
                   operation.targets[1]);
            return;
        case Gate::RXX: case Gate::MS:
            rotatePair(Axis::X, Axis::X, quarterTurns(operation.parameters[0])); return;
        case Gate::RYY:
            rotatePair(Axis::Y, Axis::Y, quarterTurns(operation.parameters[0])); return;
        case Gate::RZZ:
            rotatePair(Axis::Z, Axis::Z, quarterTurns(operation.parameters[0])); return;
        case Gate::RXY:
            rotatePair(Axis::X, Axis::Y, quarterTurns(operation.parameters[0])); return;
        case Gate::CR:
            rotatePair(Axis::Z, Axis::X, quarterTurns(operation.parameters[0])); return;
        case Gate::QFT: case Gate::InverseQFT:
            if (operation.targets.size() == 1) {
                single(Primitive::H, first);
                return;
            }
            break;
        case Gate::LogicalX: case Gate::LogicalY: case Gate::LogicalZ:
        case Gate::LogicalH: case Gate::LogicalS: {
            const auto& q = operation.targets;
            cx(q[0], q[1]);
            cx(q[0], q[2]);
            const auto physical = gate == Gate::LogicalX ? Primitive::X :
                gate == Gate::LogicalY ? Primitive::Y : gate == Gate::LogicalZ ? Primitive::Z :
                gate == Gate::LogicalH ? Primitive::H : Primitive::S;
            single(physical, q[0]);
            cx(q[0], q[2]);
            cx(q[0], q[1]);
            return;
        }
        case Gate::LogicalCnot:
            for (std::size_t index = 0; index < 3; ++index) {
                cx(operation.targets[index], operation.targets[index + 3]);
            }
            return;
        case Gate::MajoranaBraid: {
            const auto& q = operation.targets;
            const auto index = operation.parameters[0];
            const auto dir = operation.parameters[1];
            if (index < 0 || index >= 2 * q.size() - 1 || std::floor(index) != index ||
                (dir != 1 && dir != -1)) {
                break;
            }
            const auto firstMajorana = static_cast<std::size_t>(index);
            const auto mode = firstMajorana / 2;
            const auto turns = dir > 0 ? 3 : 1;
            if (firstMajorana % 2 == 0) {
                rotateZ(q[mode], turns);
            } else {
                pair(q[mode], q[mode + 1], Axis::X, Axis::X, turns);
            }
            return;
        }
        case Gate::ECR: {
            const auto second = operation.targets[1];
            single(Primitive::S, first);
            single(Primitive::H, second);
            single(Primitive::S, second);
            single(Primitive::H, second);
            cx(first, second);
            single(Primitive::X, first);
            return;
        }
        default: break;
    }
    throw std::invalid_argument(std::string("Gate is not supported by the stabilizer backend: ") +
                                gateDefinition(gate).name);
}

} // namespace

StabilizerState::StabilizerState(std::size_t qubits)
    : qubits_(checkedQubits(qubits)),
      rows_(2 * qubits_ + 1, Row{std::vector<Word>(wordCount(qubits_)),
                                 std::vector<Word>(wordCount(qubits_))}) {
    clear();
}

void StabilizerState::resetRow(Row& row) noexcept {
    std::fill(row.x.begin(), row.x.end(), 0);
    std::fill(row.z.begin(), row.z.end(), 0);
    row.phase = 0;
}

void StabilizerState::clear() noexcept {
    randomMeasurements_ = 0;
    deterministicMeasurements_ = 0;
    for (auto& row : rows_) {
        resetRow(row);
    }
    for (Qubit qubit = 0; qubit < qubits_; ++qubit) {
        toggle(rows_[qubit].x, qubit);
        toggle(rows_[qubits_ + qubit].z, qubit);
    }
}

std::size_t StabilizerState::storageBytes() const noexcept {
    return rows_.size() * (sizeof(Row) + 2 * wordCount(qubits_) * sizeof(Word));
}

void StabilizerState::multiply(Row& left, const Row& right) noexcept {
    Word crossing = 0;
    for (std::size_t word = 0; word < left.x.size(); ++word) {
        crossing ^= left.z[word] & right.x[word];
        left.x[word] ^= right.x[word];
        left.z[word] ^= right.z[word];
    }
    left.phase = (left.phase + right.phase + 2 * parity(crossing)) % 4;
}

void validateStabilizerGate(const GateOperation& operation, std::size_t qubits) {
    validateOperands(operation, qubits);
    lower(operation, [](Primitive, Qubit, Qubit) {});
}

bool StabilizerState::applyAccelerated(const Circuit& circuit, std::size_t end, EngineCompute& compute) {
    if (!compute.enabled() || !end || qubits_ > 128) return false;
    const auto rows = static_cast<std::uint32_t>(2 * qubits_);
    const auto rowWords = static_cast<std::uint32_t>(2 * wordCount(qubits_));
    const auto tapeOffset = rows * (2 * rowWords + 1);
    std::vector<std::uint32_t> words;
    for (std::size_t i = 0; i < rows; ++i) {
        const auto& row = rows_[i];
        for (const auto* bits : {&row.x, &row.z}) {
            for (const auto value : *bits) {
                words.push_back(static_cast<uint32_t>(value));
                words.push_back(static_cast<uint32_t>(value >> 32));
            }
        }
        words.push_back(row.phase);
    }
    std::vector<EngineDispatch> commands;
    constexpr std::uint32_t primitivesPerDispatch = 128;
    constexpr std::size_t maximumTapeWords = 3 * 8192;
    for (std::size_t i = 0; i < end; ++i) {
        const auto& instruction = circuit.instructions[i];
        const auto* gate = std::get_if<GateOperation>(&instruction.operation);
        if (!gate || instruction.condition) return false;
        validateOperands(*gate, qubits_);
        lower(*gate, [&](Primitive primitive, Qubit first, Qubit second) {
            words.insert(words.end(), {static_cast<uint32_t>(primitive),
                                       static_cast<uint32_t>(first), static_cast<uint32_t>(second)});
        });
        if (words.size() > tapeOffset + maximumTapeWords) return false;
    }
    const auto primitives = static_cast<uint32_t>((words.size() - tapeOffset) / 3);
    for (uint32_t first = 0; first < primitives; first += primitivesPerDispatch) {
        commands.push_back({2, rowWords, tapeOffset + 3 * first,
                            std::min(primitivesPerDispatch, primitives - first), rows, 0});
    }
    if (!compute.dispatch(words, commands)) return false;
    std::size_t cursor = 0;
    for (std::size_t i = 0; i < rows; ++i) {
        auto& row = rows_[i];
        for (auto* bits : {&row.x, &row.z}) {
            for (auto& value : *bits) {
                value = words[cursor] | (std::uint64_t{words[cursor + 1]} << 32);
                cursor += 2;
            }
        }
        row.phase = words[cursor++];
    }
    compute.recordSuccess();
    return true;
}

void StabilizerState::apply(const GateOperation& operation) {
    validateOperands(operation, qubits_);
    lower(operation, [&](Primitive gate, Qubit first, Qubit second) {
        for (std::size_t index = 0; index < 2 * qubits_; ++index) {
            auto& row = rows_[index];
            const auto x = bit(row.x, first);
            const auto z = bit(row.z, first);
            switch (gate) {
                case Primitive::H:
                    if (x != z) {
                        toggle(row.x, first);
                        toggle(row.z, first);
                    }
                    row.phase += 2 * (x && z);
                    break;
                case Primitive::S: case Primitive::Sdg:
                    if (x) {
                        toggle(row.z, first);
                        row.phase += gate == Primitive::S ? 1 : 3;
                    }
                    break;
                case Primitive::X: row.phase += 2 * z; break;
                case Primitive::Y: row.phase += 2 * (x != z); break;
                case Primitive::Z: row.phase += 2 * x; break;
                case Primitive::Cx:
                    if (x) {
                        toggle(row.x, second);
                    }
                    if (bit(row.z, second)) {
                        toggle(row.z, first);
                    }
                    break;
            }
            row.phase %= 4;
        }
    });
}

bool StabilizerState::measure(Qubit qubit, double draw) {
    if (qubit >= qubits_) {
        throw std::out_of_range("Measurement qubit is outside the stabilizer register");
    }
    if (!(draw >= 0 && draw < 1)) {
        throw std::invalid_argument("Measurement draw must be in [0, 1)");
    }

    const auto end = 2 * qubits_;
    auto pivot = qubits_;
    while (pivot < end && !bit(rows_[pivot].x, qubit)) {
        ++pivot;
    }
    if (pivot == end) {
        ++deterministicMeasurements_;
        auto& scratch = rows_.back();
        resetRow(scratch);
        for (std::size_t index = 0; index < qubits_; ++index) {
            if (bit(rows_[index].x, qubit)) {
                multiply(scratch, rows_[index + qubits_]);
            }
        }
        return scratch.phase == 2;
    }

    ++randomMeasurements_;
    const auto partner = pivot - qubits_;
    for (std::size_t index = 0; index < end; ++index) {
        if (index != pivot && index != partner && bit(rows_[index].x, qubit)) {
            multiply(rows_[index], rows_[pivot]);
        }
    }
    rows_[partner] = rows_[pivot];
    resetRow(rows_[pivot]);
    const bool outcome = draw >= 0.5;
    rows_[pivot].phase = outcome ? 2 : 0;
    toggle(rows_[pivot].z, qubit);
    return outcome;
}

} // namespace qubitica
