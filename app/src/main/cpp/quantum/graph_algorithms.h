#pragma once
#include "quantum_walks.h"
#include <array>

namespace qubitica::algorithms {

using TransitionMatrix = std::vector<std::vector<double>>;
// Qubit zero starts the source register; the destination register follows.
StateVector szegedyWalk(const TransitionMatrix& stochastic, std::size_t steps);
std::vector<double> quantumPageRank(const TransitionMatrix& adjacency, double damping,
                                   std::size_t averagingSteps);
std::optional<std::array<std::size_t, 3>> triangleSearch(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::size_t shots, std::uint64_t seed);

} // namespace qubitica::algorithms
