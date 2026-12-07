#pragma once
#include "graph_algorithms.h"

namespace qubitica::algorithms {

using Collision = std::pair<std::size_t, std::size_t>;
std::optional<Collision> johnsonDistinctness(const std::vector<std::int64_t>& items,
    std::size_t subsetSize, std::size_t attempts, std::uint64_t seed);
std::optional<Collision> collisionSearch(const std::vector<std::int64_t>& items,
    std::size_t attempts, std::uint64_t seed);

// Coined flip-flop search on a simple undirected graph with a uniform directed-edge start.
std::optional<std::size_t> walkMarkedVertex(std::size_t vertices, const std::vector<WeightedEdge>& edges,
    const std::vector<bool>& marked, std::size_t attempts, std::uint64_t seed);
std::size_t walkOptimize(const std::vector<double>& scores, const std::vector<WeightedEdge>& edges,
    std::size_t attempts, std::uint64_t seed);

std::vector<std::size_t> quantumComponents(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::uint64_t seed);
std::vector<WeightedEdge> quantumSpanningForest(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::size_t budget, std::uint64_t seed);
std::vector<double> quantumShortestPaths(std::size_t vertices, const std::vector<WeightedEdge>& edges,
    std::size_t source, std::size_t budget, std::uint64_t seed);

struct PellSolution { std::uint64_t x, y; };
// Compile a bounded Pell predicate into a Grover search and verify the minimum.
std::optional<PellSolution> boundedPellSearch(std::uint64_t d, std::size_t maxY,
    std::size_t queryBudget, std::uint64_t seed);

struct PellPeriodResult {
    std::size_t period;
    PellSolution solution;
};
// Fourier sampling of a bounded, compiled continued-fraction orbit for sqrt(d).
PellPeriodResult fourierPell(std::uint64_t d, std::size_t shots, std::uint64_t seed);

} // namespace qubitica::algorithms
