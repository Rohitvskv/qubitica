#include "circuit.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace qubitica {

const std::vector<GateDefinition>& gateCatalog() {
    constexpr auto many = std::numeric_limits<std::size_t>::max();
    static const std::vector<GateDefinition> catalog{
        {Gate::I, "I", 1, 0, 0, 0},
        {Gate::X, "X", 1, 0, 0, 0},
        {Gate::Y, "Y", 1, 0, 0, 0},
        {Gate::Z, "Z", 1, 0, 0, 0},
        {Gate::H, "H", 1, 0, 0, 0},
        {Gate::S, "S", 1, 0, 0, 0},
        {Gate::Sdg, "Sdg", 1, 0, 0, 0},
        {Gate::T, "T", 1, 0, 0, 0},
        {Gate::Tdg, "Tdg", 1, 0, 0, 0},
        {Gate::P, "P", 1, 0, 0, 1},
        {Gate::Rx, "Rx", 1, 0, 0, 1},
        {Gate::Ry, "Ry", 1, 0, 0, 1},
        {Gate::Rz, "Rz", 1, 0, 0, 1},
        {Gate::U, "U", 1, 0, 0, 3},
        {Gate::U1, "U1", 1, 0, 0, 1},
        {Gate::U2, "U2", 1, 0, 0, 2},
        {Gate::U3, "U3", 1, 0, 0, 3},
        {Gate::CX, "CX", 1, 1, 1, 0},
        {Gate::CY, "CY", 1, 1, 1, 0},
        {Gate::CZ, "CZ", 1, 1, 1, 0},
        {Gate::CH, "CH", 1, 1, 1, 0},
        {Gate::CS, "CS", 1, 1, 1, 0},
        {Gate::CT, "CT", 1, 1, 1, 0},
        {Gate::CP, "CP", 1, 1, 1, 1},
        {Gate::CRx, "CRx", 1, 1, 1, 1},
        {Gate::CRy, "CRy", 1, 1, 1, 1},
        {Gate::CRz, "CRz", 1, 1, 1, 1},
        {Gate::Swap, "SWAP", 2, 0, 0, 0},
        {Gate::CCX, "CCX", 1, 2, 2, 0},
        {Gate::CCY, "CCY", 1, 2, 2, 0},
        {Gate::CCZ, "CCZ", 1, 2, 2, 0},
        {Gate::CCH, "CCH", 1, 2, 2, 0},
        {Gate::CCP, "CCP", 1, 2, 2, 1},
        {Gate::CSwap, "CSWAP", 2, 1, 1, 0},
        {Gate::MCX, "MCX", 1, 1, many, 0},
        {Gate::MCY, "MCY", 1, 1, many, 0},
        {Gate::MCZ, "MCZ", 1, 1, many, 0},
        {Gate::MCP, "MCP", 1, 1, many, 1},
        {Gate::SqrtX, "SqrtX", 1, 0, 0, 0},
        {Gate::SqrtXdg, "SqrtXdg", 1, 0, 0, 0},
        {Gate::SqrtY, "SqrtY", 1, 0, 0, 0},
        {Gate::SqrtYdg, "SqrtYdg", 1, 0, 0, 0},
        {Gate::SqrtZ, "SqrtZ", 1, 0, 0, 0},
        {Gate::SX, "SX", 1, 0, 0, 0},
        {Gate::SXdg, "SXdg", 1, 0, 0, 0},
        {Gate::X90, "X90", 1, 0, 0, 0},
        {Gate::Xm90, "Xm90", 1, 0, 0, 0},
        {Gate::Y90, "Y90", 1, 0, 0, 0},
        {Gate::Ym90, "Ym90", 1, 0, 0, 0},
        {Gate::X180, "X180", 1, 0, 0, 0},
        {Gate::Y180, "Y180", 1, 0, 0, 0},
        {Gate::CU, "CU", 1, 1, 1, 4},
        {Gate::MCU, "MCU", 1, 1, many, 4},
        {Gate::SqrtSwap, "SqrtSwap", 2, 0, 0, 0},
        {Gate::SqrtSwapdg, "SqrtSwapdg", 2, 0, 0, 0},
        {Gate::ISwap, "ISwap", 2, 0, 0, 0},
        {Gate::ISwapdg, "ISwapdg", 2, 0, 0, 0},
        {Gate::SqrtISwap, "SqrtISwap", 2, 0, 0, 0},
        {Gate::SqrtISwapdg, "SqrtISwapdg", 2, 0, 0, 0},
        {Gate::FSim, "FSim", 2, 0, 0, 2},
        {Gate::RXX, "RXX", 2, 0, 0, 1},
        {Gate::RYY, "RYY", 2, 0, 0, 1},
        {Gate::RZZ, "RZZ", 2, 0, 0, 1},
        {Gate::RXY, "RXY", 2, 0, 0, 1},
        {Gate::XX, "XX", 2, 0, 0, 0},
        {Gate::YY, "YY", 2, 0, 0, 0},
        {Gate::ZZ, "ZZ", 2, 0, 0, 0},
        {Gate::XY, "XY", 2, 0, 0, 0},
        {Gate::FSwap, "FSwap", 2, 0, 0, 0},
        {Gate::FermionicSimulation, "FermionicSimulation", 2, 0, 0, 2},
        {Gate::Givens, "Givens", 2, 0, 0, 1},
        {Gate::Matchgate, "Matchgate", 2, 0, 0, 7},
        {Gate::MS, "MS", 2, 0, 0, 1},
        {Gate::ECR, "ECR", 2, 0, 0, 0},
        {Gate::CR, "CR", 2, 0, 0, 1},
        {Gate::Margolus, "Margolus", 3, 0, 0, 0},
        {Gate::Peres, "Peres", 3, 0, 0, 0},
        {Gate::QFT, "QFT", 0, 0, 0, 0},
        {Gate::InverseQFT, "InverseQFT", 0, 0, 0, 0},
        {Gate::GroverDiffusion, "GroverDiffusion", 0, 0, 0, 0},
        {Gate::PhaseOracle, "PhaseOracle", 0, 0, 0, 0},
        {Gate::BooleanOracle, "BooleanOracle", 0, 0, 0, 0},
        {Gate::Reflection, "Reflection", 0, 0, 0, 0},
        {Gate::Householder, "Householder", 0, 0, 0, 0},
        {Gate::Adder, "Adder", 0, 0, 0, 0},
        {Gate::Subtractor, "Subtractor", 0, 0, 0, 0},
        {Gate::Incrementer, "Incrementer", 0, 0, 0, 0},
        {Gate::Decrementer, "Decrementer", 0, 0, 0, 0},
        {Gate::Comparator, "Comparator", 0, 0, 0, 0},
        {Gate::Carry, "Carry", 4, 0, 0, 0},
        {Gate::InverseCarry, "InverseCarry", 4, 0, 0, 0},
        {Gate::Braid, "Braid", 1, 0, 0, 2},
        {Gate::AnyonBraid, "AnyonBraid", 1, 0, 0, 2},
        {Gate::MajoranaBraid, "MajoranaBraid", 0, 0, 0, 2},
        {Gate::LogicalX, "LogicalX", 3, 0, 0, 0},
        {Gate::LogicalY, "LogicalY", 3, 0, 0, 0},
        {Gate::LogicalZ, "LogicalZ", 3, 0, 0, 0},
        {Gate::LogicalH, "LogicalH", 3, 0, 0, 0},
        {Gate::LogicalS, "LogicalS", 3, 0, 0, 0},
        {Gate::LogicalT, "LogicalT", 3, 0, 0, 0},
        {Gate::LogicalCnot, "LogicalCnot", 6, 0, 0, 0},
    };
    return catalog;
}

const GateDefinition& gateDefinition(Gate gate) {
    const auto& catalog = gateCatalog();
    const auto definition = std::find_if(catalog.begin(), catalog.end(),
        [gate](const GateDefinition& entry) { return entry.gate == gate; });
    if (definition == catalog.end()) {
        throw std::invalid_argument("Unknown gate");
    }
    return *definition;
}

} // namespace qubitica
