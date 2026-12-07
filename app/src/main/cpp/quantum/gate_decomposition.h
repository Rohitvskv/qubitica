#pragma once

#include "circuit.h"

#include <cmath>

namespace qubitica::detail {

template<typename Apply>
void applyFourier(const GateOperation& operation, const Apply& apply) {
    const auto& wires = operation.targets;
    const auto pi = std::acos(-1.0);
    const auto reverseWires = [&] {
        for (std::size_t index = 0; index < wires.size() / 2; ++index) {
            apply(GateOperation{Gate::Swap, {wires[index], wires[wires.size() - 1 - index]}});
        }
    };
    if (operation.gate == Gate::QFT) {
        for (std::size_t high = wires.size(); high-- > 0;) {
            apply(GateOperation{Gate::H, {wires[high]}});
            for (std::size_t low = 0; low < high; ++low) {
                apply(GateOperation{Gate::CP, {wires[high]}, {wires[low]},
                                    {std::ldexp(pi, -static_cast<int>(high - low))}});
            }
        }
        reverseWires();
    } else {
        reverseWires();
        for (std::size_t high = 0; high < wires.size(); ++high) {
            for (std::size_t low = 0; low < high; ++low) {
                apply(GateOperation{Gate::CP, {wires[high]}, {wires[low]},
                                    {-std::ldexp(pi, -static_cast<int>(high - low))}});
            }
            apply(GateOperation{Gate::H, {wires[high]}});
        }
    }
}

} // namespace qubitica::detail
