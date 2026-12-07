#include "fault_tolerance.h"

#include <array>
#include <cmath>
#include <stdexcept>

namespace qubitica::algorithms {

MagicDistillation distillMagic15(double error) {
    if (!(error >= 0 && error <= 0.5)) {
        throw std::invalid_argument("Magic-state phase error must be in [0, 1/2]");
    }
    std::array<double,16> weights{};
    for (std::size_t count = 0; count < weights.size(); ++count) {
        weights[count] = std::pow(error, count) * std::pow(1 - error, 15 - count);
    }
    double accepted = 0, faulty = 0;
    for (std::size_t pattern = 0; pattern < (std::size_t{1} << 15); ++pattern) {
        unsigned syndrome = 0, count = 0;
        for (unsigned column = 1; column <= 15; ++column) {
            if ((pattern >> (column - 1)) & 1) {
                syndrome ^= column;
                ++count;
            }
        }
        if (syndrome == 0) {
            accepted += weights[count];
            if (count % 2 != 0) {
                faulty += weights[count];
            }
        }
    }
    return {accepted, faulty / accepted};
}

BaconShorPatch baconShorPatch(std::size_t side) {
    if (side < 3 || side > 31 || side % 2 == 0) {
        throw std::invalid_argument("Bacon–Shor requires an odd square side from 3 through 31");
    }
    BaconShorPatch patch{{side * side, {}, {}}, {}, {}};
    for (std::size_t strip = 0; strip + 1 < side; ++strip) {
        std::vector<std::size_t> x, z;
        for (std::size_t index = 0; index < side; ++index) {
            const auto top = strip * side + index;
            const auto left = index * side + strip;
            patch.xGauge.push_back({top, top + side});
            patch.zGauge.push_back({left, left + 1});
            x.insert(x.end(), {top, top + side});
            z.insert(z.end(), {left, left + 1});
        }
        patch.stabilizers.x.push_back(std::move(x));
        patch.stabilizers.z.push_back(std::move(z));
    }
    return patch;
}

std::vector<PauliTerm> baconShorSingleFaultRecovery(const std::vector<bool>& xSyndrome,
    const std::vector<bool>& zSyndrome) {
    if (xSyndrome.size() != zSyndrome.size() || xSyndrome.size() < 2 ||
        xSyndrome.size() > 30 || xSyndrome.size() % 2 != 0) {
        throw std::invalid_argument("Invalid Bacon–Shor syndrome dimensions");
    }
    const auto side = xSyndrome.size() + 1;
    const auto decode = [side](const std::vector<bool>& syndrome) -> std::optional<std::size_t> {
        for (std::size_t index = 0; index < side; ++index) {
            bool ok = true;
            for (std::size_t check = 0; check + 1 < side; ++check) {
                ok &= syndrome[check] == (check == index || check + 1 == index);
            }
            if (ok) {
                return index;
            }
        }
        for (const auto bit : syndrome) {
            if (bit) {
                throw std::invalid_argument("Syndrome is outside the single-fault reference model");
            }
        }
        return {};
    };
    std::vector<PauliTerm> output;
    if (const auto column = decode(zSyndrome)) {
        output.push_back({*column, Pauli::X});
    }
    if (const auto row = decode(xSyndrome)) {
        output.push_back({*row * side, Pauli::Z});
    }
    return output;
}

CssChecks sevenQubitColorCode() {
    // Three faces of a distance-three triangular color patch, also the Steane CSS geometry.
    const std::vector<std::vector<std::size_t>> faces{{3,4,5,6}, {1,2,5,6}, {0,2,4,6}};
    return {7, faces, faces};
}

Circuit verifiedCatSyndrome(Circuit preparation, const std::vector<PauliTerm>& check,
                            std::optional<std::size_t> catBitFlip) {
    if (preparation.qubits == 0 || preparation.qubits > 12 || preparation.classicalBits != 0 ||
        check.size() < 2 || check.size() > 8 || (catBitFlip && *catBitFlip >= check.size())) {
        throw std::invalid_argument("Invalid verification circuit width, weight, or injected fault");
    }
    const auto data = preparation.qubits;
    std::vector<bool> used(data);
    for (const auto& op : check) {
        if (op.qubit >= data || used[op.qubit] ||
            (op.pauli != Pauli::X && op.pauli != Pauli::Y && op.pauli != Pauli::Z)) {
            throw std::invalid_argument("Cat check requires distinct valid data wires");
        }
        used[op.qubit] = true;
    }
    for (const auto& instruction : preparation.instructions) {
        if (instruction.condition || !std::holds_alternative<GateOperation>(instruction.operation)) {
            throw std::invalid_argument("Cat data preparation must be unitary");
        }
        validateStateVectorGate(std::get<GateOperation>(instruction.operation), data);
    }
    const auto weight = check.size();
    const auto flag = data + weight;
    const auto reject = flag + 1;
    preparation.qubits = reject + 1;
    preparation.classicalBits = 2 * weight;
    const auto append = [&](Gate kind, Qubit target, std::vector<Qubit> controls = {}) {
        preparation.instructions.push_back({GateOperation{kind, {target}, std::move(controls)}});
    };
    append(Gate::H, data);
    for (Qubit k = 1; k < weight; ++k) {
        append(Gate::CX, data + k, {data});
    }
    if (catBitFlip) {
        append(Gate::X, data + *catBitFlip);
    }
    for (Qubit k = 1; k < weight; ++k) {
        append(Gate::CX, flag, {data + k - 1});
        append(Gate::CX, flag, {data + k});
        preparation.instructions.push_back({Measurement{flag, k - 1}});
        preparation.instructions.push_back({Reset{flag}});
        preparation.instructions.push_back({Reset{reject}, Condition{k - 1, true}});
        preparation.instructions.push_back({GateOperation{Gate::X, {reject}}, Condition{k - 1, true}});
    }
    preparation.instructions.push_back({Measurement{reject, weight - 1}});
    for (Qubit k = 0; k < weight; ++k) {
        const auto& op = check[k];
        const auto control = op.pauli == Pauli::X ? Gate::CX : op.pauli == Pauli::Y ? Gate::CY : Gate::CZ;
        preparation.instructions.push_back(
            {GateOperation{control, {op.qubit}, {data + k}}, Condition{weight - 1, false}});
        append(Gate::H, data + k);
        preparation.instructions.push_back({Measurement{data + k, weight + k}});
    }
    return preparation;
}

Circuit latticeSurgeryCnot(double tc, double pc, double tt, double pt, bool verify) {
    for (const auto angle : {tc, pc, tt, pt}) {
        if (!std::isfinite(angle)) {
            throw std::invalid_argument("Logical patch state angles must be finite");
        }
    }
    Circuit circuit{4, 5};
    const auto gate = [&](Gate type, Qubit target, std::vector<Qubit> controls = {},
                          std::vector<double> angles = {}, std::optional<Condition> condition = {}) {
        circuit.instructions.push_back({GateOperation{type, {target}, std::move(controls),
                                                       std::move(angles)}, condition});
    };
    gate(Gate::U, 0, {}, {tc, pc, 0});
    gate(Gate::U, 1, {}, {tt, pt, 0});
    gate(Gate::H, 2);
    gate(Gate::CX, 3, {0});
    gate(Gate::CX, 3, {2});
    circuit.instructions.push_back({Measurement{3,0}});
    circuit.instructions.push_back({Reset{3}});
    gate(Gate::H, 3);
    gate(Gate::CX, 2, {3});
    gate(Gate::CX, 1, {3});
    gate(Gate::H, 3);
    circuit.instructions.push_back({Measurement{3,1}});
    circuit.instructions.push_back({Measurement{2,2}});
    gate(Gate::Z, 0, {}, {}, Condition{1,true});
    gate(Gate::X, 1, {}, {}, Condition{0,true});
    gate(Gate::X, 1, {}, {}, Condition{2,true});
    if (verify) {
        gate(Gate::CX, 1, {0});
        gate(Gate::U, 0, {}, {-tc, 0, -pc});
        gate(Gate::U, 1, {}, {-tt, 0, -pt});
    }
    circuit.instructions.push_back({Measurement{0,3}});
    circuit.instructions.push_back({Measurement{1,4}});
    return circuit;
}

SurfaceBraid surfaceCodeBraid(const std::vector<LatticePoint>& path, LatticePoint fixed,
    SurfaceDefect movingType, SurfaceDefect fixedType) {
    if (path.size() < 5 || path.size() > 4097 ||
        path.front().x != path.back().x || path.front().y != path.back().y) {
        throw std::invalid_argument("A surface braid needs a closed lattice path of 4 to 4096 steps");
    }
    int winding = 0;
    for (std::size_t index = 1; index < path.size(); ++index) {
        const auto a = path[index - 1];
        const auto b = path[index];
        const auto dx = static_cast<long long>(b.x) - a.x;
        const auto dy = static_cast<long long>(b.y) - a.y;
        if (std::abs(dx) + std::abs(dy) != 1 || (a.x == fixed.x && a.y == fixed.y)) {
            throw std::invalid_argument("Braid steps must be adjacent and avoid the fixed defect");
        }
        if (a.x > fixed.x && dx == 0) {
            if (a.y <= fixed.y && b.y > fixed.y) {
                ++winding;
            }
            if (b.y <= fixed.y && a.y > fixed.y) {
                --winding;
            }
        }
    }
    Circuit logical{2, 0};
    if (movingType != fixedType && winding % 2 != 0) {
        // The circuit orders its logical Z-cut register before the X-cut register.
        logical.instructions.push_back({GateOperation{Gate::CX, {1}, {0}}});
    }
    return {winding, std::move(logical)};
}

namespace {
using Checks = std::vector<std::vector<PauliTerm>>;

void scheduleRounds(PhysicalSurfaceSchedule& schedule, SurfaceStage stage,
                    const Checks& checks, std::size_t repetitions) {
    auto& circuit = schedule.circuit;
    const auto ancilla = circuit.qubits - 1;
    for (std::size_t repetition = 0; repetition < repetitions; ++repetition) {
        schedule.rounds.push_back({stage, circuit.classicalBits, checks});
        for (const auto& check : checks) {
            circuit.instructions.push_back({Reset{ancilla}});
            circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
            for (const auto& term : check) {
                const auto gate = term.pauli == Pauli::X ? Gate::CX : Gate::CZ;
                circuit.instructions.push_back({GateOperation{gate, {term.qubit}, {ancilla}}});
            }
            circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
            circuit.instructions.push_back({Measurement{ancilla, circuit.classicalBits++}});
        }
    }
}

Checks commutingGenerators(const Checks& checks, const Checks& zSeam, std::size_t qubits) {
    struct Pivot {
        std::size_t syndrome = 0;
        std::vector<bool> support;
    };
    std::vector<Pivot> pivots(zSeam.size());
    Checks result;
    for (const auto& check : checks) {
        if (check.front().pauli == Pauli::Z) {
            result.push_back(check);
            continue;
        }
        Pivot row{0, std::vector<bool>(qubits)};
        for (const auto& term : check) {
            row.support[term.qubit] = true;
        }
        for (std::size_t bit = 0; bit < zSeam.size(); ++bit) {
            if (row.support[zSeam[bit][0].qubit] != row.support[zSeam[bit][1].qubit]) {
                row.syndrome |= std::size_t{1} << bit;
            }
        }
        for (std::size_t bit = 0; bit < pivots.size() && row.syndrome; ++bit) {
            if (((row.syndrome >> bit) & 1) == 0) {
                continue;
            }
            if (pivots[bit].syndrome == 0) {
                pivots[bit] = std::move(row);
                break;
            }
            row.syndrome ^= pivots[bit].syndrome;
            for (std::size_t wire = 0; wire < qubits; ++wire) {
                row.support[wire] = row.support[wire] != pivots[bit].support[wire];
            }
        }
        if (row.syndrome == 0) {
            std::vector<PauliTerm> generator;
            for (std::size_t wire = 0; wire < qubits; ++wire) {
                if (row.support[wire]) {
                    generator.push_back({wire, Pauli::X});
                }
            }
            result.push_back(std::move(generator));
        }
    }
    return result;
}
} // namespace

PhysicalSurfaceSchedule surfaceSurgerySchedule(std::size_t distance) {
    if (distance > 7) {
        throw std::invalid_argument("Surface surgery reference supports odd distances 3–7");
    }
    const auto patch = rotatedSurface(distance).checks;
    PhysicalSurfaceSchedule schedule{{2 * patch.qubits + 1, 0}, {}};
    Checks separate, seam;
    for (const auto offset : {std::size_t{0}, patch.qubits}) {
        for (const auto axis : {Pauli::X, Pauli::Z}) {
            for (const auto& support : axis == Pauli::X ? patch.x : patch.z) {
                std::vector<PauliTerm> check;
                for (const auto wire : support) {
                    check.push_back({offset + wire, axis});
                }
                separate.push_back(std::move(check));
            }
        }
    }
    for (Qubit column = 0; column < distance; ++column) {
        seam.push_back({{patch.qubits - distance + column, Pauli::Z},
                        {patch.qubits + column, Pauli::Z}});
    }
    auto merged = commutingGenerators(separate, seam, 2 * patch.qubits);
    merged.insert(merged.end(), seam.begin(), seam.end());
    scheduleRounds(schedule, SurfaceStage::Separate, separate, distance);
    scheduleRounds(schedule, SurfaceStage::Seam, merged, distance);
    scheduleRounds(schedule, SurfaceStage::Split, separate, distance);
    return schedule;
}

PhysicalSurfaceSchedule surfaceBraidSchedule(std::size_t distance,
    const std::vector<LatticePoint>& path, LatticePoint movingPartner,
    LatticePoint fixed, LatticePoint fixedPartner, SurfaceDefect movingType) {
    if (distance < 3 || distance > 7 || path.size() > 33) {
        throw std::invalid_argument("Defect schedule supports grid widths 3–7 and up to 32 steps");
    }
    const auto fixedType = movingType == SurfaceDefect::ZCut ? SurfaceDefect::XCut : SurfaceDefect::ZCut;
    surfaceCodeBraid(path, fixed, movingType, fixedType);
    const auto node = [distance](LatticePoint point) {
        if (point.x < 0 || point.y < 0 || static_cast<std::size_t>(point.x) >= distance ||
            static_cast<std::size_t>(point.y) >= distance) {
            throw std::invalid_argument("Defect coordinates must lie inside the grid");
        }
        return static_cast<std::size_t>(point.x) + distance * static_cast<std::size_t>(point.y);
    };
    const auto lattice = toricLattice(distance);
    const auto& moving = movingType == SurfaceDefect::ZCut ? lattice.faceChecks : lattice.vertexChecks;
    const auto& stationary = movingType == SurfaceDefect::ZCut ? lattice.vertexChecks : lattice.faceChecks;
    const auto fixedNode = node(fixed);
    const auto movingPartnerNode = node(movingPartner);
    const auto fixedPartnerNode = node(fixedPartner);
    if (movingPartnerNode == fixedNode || fixedPartnerNode == fixedNode ||
        movingPartnerNode == fixedPartnerNode) {
        throw std::invalid_argument("Defect partners and fixed defect must be distinct");
    }
    for (const auto point : path) {
        const auto wire = node(point);
        if (wire == movingPartnerNode || wire == fixedPartnerNode) {
            throw std::invalid_argument("Moving defect path intersects a partner");
        }
    }
    const auto active = [&](std::size_t first, std::size_t second) {
        Checks checks;
        for (std::size_t i = 0; i < moving.size(); ++i) {
            if (i != first && i != second && i != movingPartnerNode) {
                checks.push_back(moving[i]);
            }
            if (i != fixedNode && i != fixedPartnerNode) {
                checks.push_back(stationary[i]);
            }
        }
        return checks;
    };
    PhysicalSurfaceSchedule schedule{{2 * distance * distance + 1, 0}, {}};
    scheduleRounds(schedule, SurfaceStage::Separate, active(node(path.front()), node(path.front())), distance);
    for (std::size_t i = 1; i < path.size(); ++i) {
        const auto old = node(path[i - 1]);
        const auto next = node(path[i]);
        auto expanded = active(old, next);
        bool found = false;
        for (const auto& a : moving[old]) {
            for (const auto& b : moving[next]) {
                if (a.qubit == b.qubit) {
                    expanded.push_back({{a.qubit, a.pauli == Pauli::Z ? Pauli::X : Pauli::Z}});
                    found = true;
                }
            }
        }
        if (!found) {
            throw std::logic_error("Adjacent defect checks must share a data edge");
        }
        scheduleRounds(schedule, SurfaceStage::ExpandDefect, expanded, distance);
        scheduleRounds(schedule, SurfaceStage::ShrinkDefect, active(next, next), distance);
    }
    return schedule;
}

} // namespace qubitica::algorithms
