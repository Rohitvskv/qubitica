#pragma once
#include "variational.h"

namespace qubitica::algorithms {

// Coin zero steps left and coin one steps right on a cycle of 2^positionBits vertices.
Circuit discreteCycleWalk(std::size_t positionBits, std::size_t start, std::size_t steps);
// First-order product formula for a weighted undirected adjacency Hamiltonian.
Circuit continuousGraphWalk(std::size_t vertices, const std::vector<WeightedEdge>& edges,
                             std::size_t start, double time, std::size_t steps);
// Continuous-time spatial search on a complete graph, initialized uniformly.
Circuit completeGraphWalkSearch(std::size_t positionBits, std::size_t marked, std::size_t steps);

} // namespace qubitica::algorithms
