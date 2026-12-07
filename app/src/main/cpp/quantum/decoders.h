#pragma once
#include "algorithms.h"

namespace qubitica::algorithms {

struct DecoderEdge {
    std::size_t first, second;
    double weight = 1;
};
struct DecoderResult {
    std::vector<bool> faults;
    bool satisfied;
};

// Exact subset dynamic programming on the defect metric, up to 20 defects.
DecoderResult matchingDecode(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                             const std::vector<bool>& syndrome,
                             const std::vector<bool>& boundary = {});
DecoderResult unionFindDecode(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                              const std::vector<bool>& syndrome,
                              const std::vector<bool>& boundary = {});
// Binary Tanner graph with independent fault priors. False satisfaction reports
// that the bounded message-passing run did not find a valid correction.
DecoderResult beliefPropagationDecode(const std::vector<std::vector<std::size_t>>& checks,
    const std::vector<bool>& syndrome, const std::vector<double>& priors, std::size_t iterations);

struct ToricLattice {
    std::size_t distance;
    std::vector<std::vector<PauliTerm>> vertexChecks;
    std::vector<std::vector<PauliTerm>> faceChecks;
    std::vector<DecoderEdge> primalEdges;
    std::vector<DecoderEdge> dualEdges;
};
ToricLattice toricLattice(std::size_t distance);
std::vector<bool> graphSyndrome(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                                const std::vector<bool>& faults);

struct CssChecks {
    std::size_t qubits;
    std::vector<std::vector<std::size_t>> x, z;
};
struct SurfaceLattice {
    CssChecks checks;
    // Graphs for X and Z faults, respectively. Edge index equals data-wire index.
    std::vector<DecoderEdge> xFaults, zFaults;
    std::vector<bool> xBoundaries, zBoundaries;
};
SurfaceLattice rotatedSurface(std::size_t distance);
// Hypergraph product of a binary parity-check matrix with itself.
CssChecks hypergraphProduct(const std::vector<std::vector<bool>>& parityCheck);
std::vector<bool> cssSyndrome(const std::vector<std::vector<std::size_t>>& checks,
                              const std::vector<bool>& faults);

} // namespace qubitica::algorithms
