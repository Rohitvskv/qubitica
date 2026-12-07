#include "decoders.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

constexpr auto missing = std::numeric_limits<std::size_t>::max();
constexpr auto infinity = std::numeric_limits<double>::infinity();

using Neighbor = std::pair<std::size_t, std::size_t>;

struct Paths {
    std::vector<double> cost;
    std::vector<std::size_t> via;
};

void validateEdges(std::size_t vertices, const std::vector<DecoderEdge>& edges) {
    for (const auto& edge : edges) {
        if (edge.first >= vertices || edge.second >= vertices || edge.first == edge.second ||
            !(edge.weight >= 0) || !std::isfinite(edge.weight)) {
            throw std::invalid_argument("Invalid detector graph edge");
        }
    }
}

Paths shortestPaths(std::size_t start, const std::vector<DecoderEdge>& edges,
                    const std::vector<std::vector<Neighbor>>& adjacency) {
    Paths paths{std::vector<double>(adjacency.size(), infinity),
                std::vector<std::size_t>(adjacency.size(), missing)};
    using QueueItem = std::pair<double, std::size_t>;
    std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> queue;
    paths.cost[start] = 0;
    queue.push({0, start});
    while (!queue.empty()) {
        const auto [distance, node] = queue.top();
        queue.pop();
        if (distance != paths.cost[node]) {
            continue;
        }
        for (const auto& [next, edge] : adjacency[node]) {
            const auto candidate = distance + edges[edge].weight;
            if (candidate < paths.cost[next]) {
                paths.cost[next] = candidate;
                paths.via[next] = edge;
                queue.push({candidate, next});
            }
        }
    }
    return paths;
}

} // namespace

std::vector<bool> graphSyndrome(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                                const std::vector<bool>& faults) {
    if (edges.size() != faults.size()) {
        throw std::invalid_argument("A fault bit is required for each detector edge");
    }
    validateEdges(vertices, edges);
    std::vector<bool> result(vertices);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (faults[i]) {
            result[edges[i].first].flip();
            result[edges[i].second].flip();
        }
    }
    return result;
}

DecoderResult matchingDecode(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                             const std::vector<bool>& syndrome, const std::vector<bool>& boundary) {
    if (syndrome.size() != vertices || (!boundary.empty() && boundary.size() != vertices)) {
        throw std::invalid_argument("Detector graph and syndrome widths differ");
    }
    validateEdges(vertices, edges);
    std::vector<std::size_t> defects;
    std::vector<std::size_t> boundaries;
    for (std::size_t node = 0; node < vertices; ++node) {
        if (!boundary.empty() && boundary[node]) {
            boundaries.push_back(node);
        } else if (syndrome[node]) {
            defects.push_back(node);
        }
    }
    if (defects.size() > 20) {
        throw std::invalid_argument("Exact reference matching supports up to 20 defects");
    }
    DecoderResult result{std::vector<bool>(edges.size()), defects.empty()};
    if (defects.empty() || (boundaries.empty() && defects.size() % 2 != 0)) {
        return result;
    }

    std::vector<std::vector<Neighbor>> adjacency(vertices);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        adjacency[edges[i].first].push_back({edges[i].second, i});
        adjacency[edges[i].second].push_back({edges[i].first, i});
    }
    std::vector<Paths> paths;
    std::vector<std::size_t> closest;
    for (const auto detector : defects) {
        paths.push_back(shortestPaths(detector, edges, adjacency));
        const auto& cost = paths.back().cost;
        const auto nearest = std::min_element(boundaries.begin(), boundaries.end(),
            [&](auto first, auto second) { return cost[first] < cost[second]; });
        closest.push_back(nearest == boundaries.end() ? missing : *nearest);
    }
    const auto size = std::size_t{1} << defects.size();
    std::vector<double> best(size, infinity);
    std::vector<std::size_t> partner(size, missing);
    best[0] = 0;
    for (std::size_t mask = 1; mask < size; ++mask) {
        std::size_t first = 0;
        while (((mask >> first) & 1) == 0) {
            ++first;
        }
        const auto rest = mask ^ (std::size_t{1} << first);
        const auto& cost = paths[first].cost;
        if (closest[first] != missing) {
            best[mask] = best[rest] + cost[closest[first]];
        }
        for (std::size_t second = first + 1; second < defects.size(); ++second) {
            if (((rest >> second) & 1) == 0) {
                continue;
            }
            const auto value = best[rest ^ (std::size_t{1} << second)] + cost[defects[second]];
            if (value < best[mask]) {
                best[mask] = value;
                partner[mask] = second;
            }
        }
    }
    if (!std::isfinite(best.back())) {
        return result;
    }
    for (auto mask = size - 1; mask != 0;) {
        std::size_t first = 0;
        while (((mask >> first) & 1) == 0) {
            ++first;
        }
        const auto second = partner[mask];
        auto node = second == missing ? closest[first] : defects[second];
        while (node != defects[first]) {
            const auto edge = paths[first].via[node];
            result.faults[edge].flip();
            node = edges[edge].first == node ? edges[edge].second : edges[edge].first;
        }
        mask ^= std::size_t{1} << first;
        if (second != missing) {
            mask ^= std::size_t{1} << second;
        }
    }
    result.satisfied = true;
    return result;
}

DecoderResult unionFindDecode(std::size_t vertices, const std::vector<DecoderEdge>& edges,
                              const std::vector<bool>& syndrome, const std::vector<bool>& boundary) {
    if (syndrome.size() != vertices || (!boundary.empty() && boundary.size() != vertices)) {
        throw std::invalid_argument("Detector graph and syndrome widths differ");
    }
    validateEdges(vertices, edges);
    for (const auto& edge : edges) {
        if (edge.weight != 1) {
            throw std::invalid_argument("Union-find growth uses unit edge weights");
        }
    }
    const auto isBoundary = [&](std::size_t node) { return !boundary.empty() && boundary[node]; };
    std::vector<std::size_t> parent(vertices), size(vertices, 1);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    auto parity = syndrome;
    std::vector<bool> touches(vertices);
    for (std::size_t node = 0; node < vertices; ++node) {
        touches[node] = isBoundary(node);
        if (touches[node]) {
            parity[node] = false;
        }
    }
    const auto find = [&](std::size_t node) {
        while (parent[node] != node) {
            parent[node] = parent[parent[node]];
            node = parent[node];
        }
        return node;
    };

    std::vector<unsigned> grown(edges.size());
    std::vector<std::vector<Neighbor>> forest(vertices);
    for (;;) {
        const auto active = [&](std::size_t root) { return parity[root] && !touches[root]; };
        bool progress = false;
        std::vector<std::size_t> joining;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            const auto first = find(edges[i].first);
            const auto second = find(edges[i].second);
            if (first == second || grown[i] >= 2) {
                continue;
            }
            const auto growth = static_cast<unsigned>(active(first)) + active(second);
            if (growth > 0) {
                progress = true;
                grown[i] += growth;
                if (grown[i] >= 2) {
                    joining.push_back(i);
                }
            }
        }
        for (const auto edge : joining) {
            const auto& wire = edges[edge];
            auto first = find(wire.first), second = find(wire.second);
            if (first == second) {
                continue;
            }
            if (size[first] < size[second]) {
                std::swap(first, second);
            }
            parent[second] = first;
            size[first] += size[second];
            parity[first] = parity[first] != parity[second];
            touches[first] = touches[first] || touches[second];
            forest[wire.first].push_back({wire.second, edge});
            forest[wire.second].push_back({wire.first, edge});
        }
        if (!progress) {
            break;
        }
    }

    DecoderResult result{std::vector<bool>(edges.size()), true};
    auto pending = syndrome;
    std::vector<std::size_t> via(vertices, missing), previous(vertices, missing);
    // Process boundary roots first so an odd cluster can drain to a boundary.
    for (const auto boundaryPass : {true, false}) {
        for (std::size_t root = 0; root < vertices; ++root) {
            if (previous[root] != missing || isBoundary(root) != boundaryPass) {
                continue;
            }
            std::vector<std::size_t> order{root};
            previous[root] = root;
            for (std::size_t i = 0; i < order.size(); ++i) {
                for (const auto& [node, edge] : forest[order[i]]) {
                    if (previous[node] == missing) {
                        previous[node] = order[i];
                        via[node] = edge;
                        order.push_back(node);
                    }
                }
            }
            for (auto node = order.rbegin(); node != order.rend(); ++node) {
                if (pending[*node] && !isBoundary(*node)) {
                    if (*node == root) {
                        result.satisfied = false;
                    } else {
                        result.faults[via[*node]] = true;
                        pending[previous[*node]].flip();
                    }
                }
            }
        }
    }
    return result;
}

DecoderResult beliefPropagationDecode(const std::vector<std::vector<std::size_t>>& checks,
    const std::vector<bool>& syndrome, const std::vector<double>& priors, std::size_t iterations) {
    if (checks.size() != syndrome.size() || iterations == 0) {
        throw std::invalid_argument("Belief propagation needs a syndrome and iteration budget");
    }
    std::vector<double> intrinsic;
    for (const auto prior : priors) {
        if (!(prior > 0 && prior < 1)) {
            throw std::invalid_argument("Fault priors must be strictly between zero and one");
        }
        intrinsic.push_back(std::log1p(-prior) - std::log(prior));
    }
    std::vector<std::vector<Neighbor>> incidence(priors.size());
    std::vector<std::vector<double>> variable(checks.size()), message(checks.size());
    for (std::size_t c = 0; c < checks.size(); ++c) {
        for (std::size_t i = 0; i < checks[c].size(); ++i) {
            const auto fault = checks[c][i];
            if (fault >= priors.size() || (!incidence[fault].empty() && incidence[fault].back().first == c)) {
                throw std::invalid_argument("Invalid or duplicate Tanner graph incidence");
            }
            incidence[fault].push_back({c, i});
            variable[c].push_back(intrinsic[fault]);
            message[c].push_back(0);
        }
    }
    DecoderResult result{std::vector<bool>(priors.size()), false};
    for (std::size_t iteration = 0; iteration < iterations; ++iteration) {
        for (std::size_t c = 0; c < checks.size(); ++c) {
            for (std::size_t i = 0; i < checks[c].size(); ++i) {
                double product = syndrome[c] ? -1 : 1;
                for (std::size_t j = 0; j < checks[c].size(); ++j) {
                    if (i != j) {
                        product *= std::tanh(variable[c][j] / 2);
                    }
                }
                message[c][i] = 2 * std::atanh(std::clamp(product, -1 + 1e-15, 1 - 1e-15));
            }
        }
        for (std::size_t f = 0; f < priors.size(); ++f) {
            auto score = intrinsic[f];
            for (const auto& [c, i] : incidence[f]) {
                score += message[c][i];
            }
            result.faults[f] = score < 0;
            for (const auto& [c, i] : incidence[f]) {
                variable[c][i] = score - message[c][i];
            }
        }
        result.satisfied = true;
        for (std::size_t c = 0; c < checks.size(); ++c) {
            bool parity = false;
            for (const auto f : checks[c]) {
                parity ^= result.faults[f];
            }
            result.satisfied &= parity == syndrome[c];
        }
        if (result.satisfied) {
            break;
        }
    }
    return result;
}

ToricLattice toricLattice(std::size_t distance) {
    if (distance < 2 || distance > 32) {
        throw std::invalid_argument("Toric reference lattice supports distances 2–32");
    }
    ToricLattice result{distance, {}, {}, {}, {}};
    const auto node = [&](std::size_t x, std::size_t y) {
        return (x % distance) + (y % distance) * distance;
    };
    for (std::size_t y = 0; y < distance; ++y) {
        for (std::size_t x = 0; x < distance; ++x) {
            const auto v = node(x, y);
            const auto left = node(x + distance - 1, y);
            const auto below = node(x, y + distance - 1);
            const auto right = node(x + 1, y);
            const auto above = node(x, y + 1);
            result.primalEdges.push_back({v, right});
            result.primalEdges.push_back({v, above});
            result.dualEdges.push_back({v, below});
            result.dualEdges.push_back({v, left});
            result.vertexChecks.push_back({{2 * v, Pauli::X}, {2 * v + 1, Pauli::X},
                                           {2 * left, Pauli::X}, {2 * below + 1, Pauli::X}});
            result.faceChecks.push_back({{2 * v, Pauli::Z}, {2 * right + 1, Pauli::Z},
                                         {2 * above, Pauli::Z}, {2 * v + 1, Pauli::Z}});
        }
    }
    return result;
}

std::vector<bool> cssSyndrome(const std::vector<std::vector<std::size_t>>& checks,
                              const std::vector<bool>& faults) {
    std::vector<bool> result;
    for (const auto& check : checks) {
        bool parity = false;
        for (const auto wire : check) {
            if (wire >= faults.size()) {
                throw std::out_of_range("CSS check references a wire outside the code block");
            }
            parity ^= faults[wire];
        }
        result.push_back(parity);
    }
    return result;
}

SurfaceLattice rotatedSurface(std::size_t distance) {
    if (distance < 3 || distance > 31 || distance % 2 == 0) {
        throw std::invalid_argument("Rotated surface code requires an odd distance from 3 to 31");
    }
    SurfaceLattice lattice{{distance * distance, {}, {}}, {}, {}, {}, {}};
    const auto wire = [distance](std::size_t x, std::size_t y) { return x + y * distance; };
    for (std::size_t y = 0; y + 1 < distance; ++y) {
        for (std::size_t x = 0; x + 1 < distance; ++x) {
            auto& group = (x + y) % 2 == 0 ? lattice.checks.x : lattice.checks.z;
            group.push_back({wire(x,y), wire(x+1,y), wire(x,y+1), wire(x+1,y+1)});
        }
    }
    for (std::size_t index = 0; index + 1 < distance; ++index) {
        const auto topBottom = index % 2 == 0 ? distance - 1 : 0;
        const auto leftRight = index % 2 == 0 ? 0 : distance - 1;
        lattice.checks.x.push_back({wire(index, topBottom), wire(index + 1, topBottom)});
        lattice.checks.z.push_back({wire(leftRight, index), wire(leftRight, index + 1)});
    }

    const auto buildGraph = [&](const auto& checks, auto& edges, auto& boundaries) {
        std::vector<std::vector<std::size_t>> incidence(lattice.checks.qubits);
        for (std::size_t check = 0; check < checks.size(); ++check) {
            for (const auto data : checks[check]) {
                incidence[data].push_back(check);
            }
        }
        boundaries.resize(checks.size());
        for (const auto& incident : incidence) {
            if (incident.size() == 2) {
                edges.push_back({incident[0], incident[1]});
            } else if (incident.size() == 1) {
                edges.push_back({incident[0], boundaries.size()});
                boundaries.push_back(true);
            } else {
                throw std::logic_error("Invalid rotated surface-code geometry");
            }
        }
    };
    buildGraph(lattice.checks.z, lattice.xFaults, lattice.xBoundaries);
    buildGraph(lattice.checks.x, lattice.zFaults, lattice.zBoundaries);
    return lattice;
}

CssChecks hypergraphProduct(const std::vector<std::vector<bool>>& parityCheck) {
    const auto rows = parityCheck.size();
    const auto cols = rows == 0 ? 0 : parityCheck.front().size();
    if (rows == 0 || cols == 0 || rows > 64 || cols > 64) {
        throw std::invalid_argument("Hypergraph product requires a nonempty matrix up to 64×64");
    }
    for (const auto& row : parityCheck) {
        if (row.size() != cols || std::none_of(row.begin(), row.end(), [](bool bit) { return bit; })) {
            throw std::invalid_argument("Parity-check rows must share a width and be nonzero");
        }
    }
    const auto block = cols * cols;
    CssChecks checks{block + rows * rows, {}, {}};
    for (std::size_t check = 0; check < rows; ++check) {
        for (std::size_t variable = 0; variable < cols; ++variable) {
            std::vector<std::size_t> x, z;
            for (std::size_t other = 0; other < cols; ++other) {
                if (parityCheck[check][other]) {
                    x.push_back(other * cols + variable);
                    z.push_back(variable * cols + other);
                }
            }
            for (std::size_t other = 0; other < rows; ++other) {
                if (parityCheck[other][variable]) {
                    x.push_back(block + check * rows + other);
                    z.push_back(block + other * rows + check);
                }
            }
            checks.x.push_back(std::move(x));
            checks.z.push_back(std::move(z));
        }
    }
    return checks;
}

} // namespace qubitica::algorithms
