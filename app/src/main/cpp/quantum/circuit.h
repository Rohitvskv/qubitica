#pragma once

#include <complex>
#include <cstddef>
#include <optional>
#include <variant>
#include <vector>

namespace qubitica {

using Qubit = std::size_t;
using ClassicalBit = std::size_t;

enum class Gate {
    I, X, Y, Z, H, S, Sdg, T, Tdg, P, Rx, Ry, Rz, U, U1, U2, U3,
    CX, CY, CZ, CH, CP, CRx, CRy, CRz, CS, CT,
    Swap, CCX, CCY, CCZ, CCH, CCP, CSwap, MCX, MCY, MCZ, MCP,
    SqrtX, SqrtXdg, SqrtY, SqrtYdg, SqrtZ, SX, SXdg, X90, Xm90, Y90, Ym90, X180, Y180,
    CU, MCU, SqrtSwap, SqrtSwapdg, ISwap, ISwapdg, SqrtISwap, SqrtISwapdg,
    FSim, RXX, RYY, RZZ, RXY, XX, YY, ZZ, XY, FSwap, FermionicSimulation,
    Givens, Matchgate, MS, ECR, CR, Margolus, Peres,
    QFT, InverseQFT, GroverDiffusion, PhaseOracle, BooleanOracle, Reflection,
    Householder, Adder, Subtractor, Incrementer, Decrementer, Comparator, Carry, InverseCarry,
    Braid, AnyonBraid, MajoranaBraid, LogicalX, LogicalY, LogicalZ, LogicalH,
    LogicalS, LogicalT, LogicalCnot
};

struct GateDefinition {
    Gate gate;
    const char* name;
    std::size_t targets; // Zero denotes a variable-width register.
    std::size_t minimumControls;
    std::size_t maximumControls;
    std::size_t parameters;
};

const std::vector<GateDefinition>& gateCatalog();
const GateDefinition& gateDefinition(Gate gate);

struct GateOperation {
    Gate gate;
    std::vector<Qubit> targets;
    std::vector<Qubit> controls{};
    std::vector<double> parameters{}; // Radians, in catalog order.
    // Oracle input indices, packed with targets[0] as the least significant bit.
    std::vector<std::size_t> markedInputs{};
    // Normalized reflection axis in the local target basis.
    std::vector<std::complex<double>> reflectionAxis{};
};

struct Measurement {
    Qubit qubit;
    ClassicalBit destination;
};

struct Reset {
    Qubit qubit;
};

struct Condition {
    ClassicalBit bit;
    bool equals;
};

struct Instruction {
    std::variant<GateOperation, Measurement, Reset> operation;
    std::optional<Condition> condition{};
};

struct Circuit {
    std::size_t qubits;
    std::size_t classicalBits;
    std::vector<Instruction> instructions{};
};

} // namespace qubitica
