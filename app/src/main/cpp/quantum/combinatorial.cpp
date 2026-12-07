#include "combinatorial.h"
#include "shot_engine.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

using Rng = std::mt19937_64;
constexpr auto infinity = std::numeric_limits<double>::infinity();

void validateGraph(std::size_t vertices, const std::vector<WeightedEdge>& edges) {
    if (vertices == 0 || vertices > 256) {
        throw std::invalid_argument("Reference graph supports 1–256 vertices");
    }
    for (const auto& edge : edges) {
        if (edge.first >= vertices || edge.second >= vertices || edge.first == edge.second ||
            !std::isfinite(edge.weight)) {
            throw std::invalid_argument("Invalid graph edge");
        }
    }
}

std::size_t bitsFor(std::size_t size) {
    std::size_t bits = 1;
    while ((std::size_t{1} << bits) < size) {
        ++bits;
    }
    return bits;
}

std::optional<std::size_t> groverWitness(std::size_t size, const std::vector<std::size_t>& marks,
                                         std::size_t shots, Rng& random) {
    const auto sample = runShots(grover(bitsFor(size), marks), {shots, random()});
    for (const auto& [label, count] : sample.counts) {
        if (count > 0) {
            const auto index = std::stoul(label, nullptr, 2);
            if (std::find(marks.begin(), marks.end(), index) != marks.end()) {
                return index;
            }
        }
    }
    return {};
}

std::vector<std::vector<std::size_t>> adjacency(std::size_t size, const std::vector<WeightedEdge>& edges) {
    std::vector<std::vector<std::size_t>> result(size);
    for (const auto& edge : edges) {
        result[edge.first].push_back(edge.second);
        result[edge.second].push_back(edge.first);
    }
    for (auto& row : result) {
        std::sort(row.begin(), row.end());
        row.erase(std::unique(row.begin(), row.end()), row.end());
    }
    return result;
}

std::optional<std::size_t> sampleWalk(const std::vector<std::vector<std::size_t>>& graph,
    const std::vector<bool>& marked, std::size_t attempts, Rng& rng) {
    const auto size = graph.size();
    std::size_t arcCount = 0;
    for (const auto& row : graph) {
        arcCount += row.size();
    }
    if (arcCount == 0) {
        for (std::size_t attempt = 0; attempt < attempts; ++attempt) {
            const auto node = rng() % size;
            if (marked[node]) {
                return node;
            }
        }
        return {};
    }
    // Reserve a self arc for an isolated vertex so it can also be sampled.
    std::vector<std::vector<std::size_t>> neighbors = graph;
    for (std::size_t node = 0; node < size; ++node) {
        if (neighbors[node].empty()) {
            neighbors[node].push_back(node);
            ++arcCount;
        }
    }
    const auto amplitude = 1 / std::sqrt(static_cast<double>(arcCount));
    std::vector<std::size_t> offsets(size + 1);
    std::vector<std::size_t> reverse(arcCount), origin(arcCount);
    for (std::size_t node = 0; node < size; ++node) {
        offsets[node + 1] = offsets[node] + neighbors[node].size();
    }
    for (std::size_t node = 0; node < size; ++node) {
        for (std::size_t i = 0; i < neighbors[node].size(); ++i) {
            const auto next = neighbors[node][i];
            const auto peer = std::lower_bound(neighbors[next].begin(), neighbors[next].end(), node);
            reverse[offsets[node] + i] = offsets[next] + (peer - neighbors[next].begin());
            origin[offsets[node] + i] = node;
        }
    }
    std::vector<double> state(arcCount, amplitude), temporary(arcCount);
    const auto limit = static_cast<std::size_t>(std::ceil(4 * std::sqrt(static_cast<double>(size))));
    for (std::size_t step = 0; step <= limit; ++step) {
        std::vector<double> weights(arcCount);
        for (std::size_t i = 0; i < arcCount; ++i) {
            weights[i] = state[i] * state[i];
        }
        std::discrete_distribution<std::size_t> distribution(weights.begin(), weights.end());
        const auto samples = attempts / (limit + 1) + (step < attempts % (limit + 1));
        for (std::size_t draw = 0; draw < samples; ++draw) {
            const auto vertex = origin[distribution(rng)];
            if (marked[vertex]) {
                return vertex;
            }
        }
        for (std::size_t node = 0; node < size; ++node) {
            double mean = 0;
            if (!marked[node]) {
                mean = std::accumulate(state.begin() + offsets[node], state.begin() + offsets[node + 1],
                                       0.0) / neighbors[node].size();
            }
            for (auto arc = offsets[node]; arc < offsets[node + 1]; ++arc) {
                temporary[reverse[arc]] = 2 * mean - state[arc];
            }
        }
        state.swap(temporary);
    }
    return {};
}

std::size_t population(std::size_t bits) {
    std::size_t total = 0;
    while (bits != 0) {
        bits &= bits - 1;
        ++total;
    }
    return total;
}

} // namespace

std::optional<Collision> johnsonDistinctness(const std::vector<std::int64_t>& items,
    std::size_t subset, std::size_t attempts, std::uint64_t seed) {
    if (items.size() < 2 || items.size() > 10 || subset < 2 ||
        subset > items.size() || attempts == 0) {
        throw std::invalid_argument("Johnson walk requires 2–10 items and a valid subset size");
    }
    std::vector<std::size_t> subsets;
    std::vector<std::optional<Collision>> witness;
    for (std::size_t mask = 0; mask < (std::size_t{1} << items.size()); ++mask) {
        if (population(mask) != subset) {
            continue;
        }
        subsets.push_back(mask);
        std::map<std::int64_t, std::size_t> within;
        std::optional<Collision> hit;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if ((mask >> i) & 1) {
                const auto [position, inserted] = within.emplace(items[i], i);
                if (!inserted) {
                    hit = Collision{position->second, i};
                    break;
                }
            }
        }
        witness.push_back(hit);
    }
    std::vector<std::vector<std::size_t>> graph(subsets.size());
    std::vector<bool> marked;
    for (std::size_t left = 0; left < subsets.size(); ++left) {
        marked.push_back(witness[left].has_value());
        for (std::size_t right = left + 1; right < subsets.size(); ++right) {
            if (population(subsets[left] ^ subsets[right]) == 2) {
                graph[left].push_back(right);
                graph[right].push_back(left);
            }
        }
    }
    Rng rng(seed);
    const auto found = sampleWalk(graph, marked, attempts, rng);
    return found ? witness[*found] : std::nullopt;
}

std::optional<Collision> collisionSearch(const std::vector<std::int64_t>& items,
    std::size_t attempts, std::uint64_t seed) {
    if (items.size() < 2 || items.size() > 1024 || attempts == 0) {
        throw std::invalid_argument("Collision reference requires 2–1024 items and positive attempts");
    }
    Rng rng(seed);
    std::vector<std::size_t> order(items.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const auto sampleSize = static_cast<std::size_t>(std::ceil(std::cbrt(items.size())));
    for (std::size_t attempt = 0; attempt < attempts; ++attempt) {
        std::shuffle(order.begin(), order.end(), rng);
        std::map<std::int64_t, std::size_t> sample;
        for (std::size_t index = 0; index < sampleSize; ++index) {
            const auto i = order[index];
            const auto [original, inserted] = sample.emplace(items[i], i);
            if (!inserted) {
                return Collision{original->second, i};
            }
        }
        std::vector<std::size_t> matched;
        for (std::size_t index = sampleSize; index < order.size(); ++index) {
            if (sample.count(items[order[index]]) != 0) {
                matched.push_back(order[index]);
            }
        }
        const auto witness = groverWitness(items.size(), matched, 1, rng);
        if (witness) {
            return Collision{sample.at(items[*witness]), *witness};
        }
    }
    return {};
}

std::optional<std::size_t> walkMarkedVertex(std::size_t vertices, const std::vector<WeightedEdge>& edges,
    const std::vector<bool>& marked, std::size_t attempts, std::uint64_t seed) {
    validateGraph(vertices, edges);
    if (marked.size() != vertices || attempts == 0) {
        throw std::invalid_argument("Graph walk needs one mark per vertex and positive attempts");
    }
    Rng rng(seed);
    return sampleWalk(adjacency(vertices, edges), marked, attempts, rng);
}

std::size_t walkOptimize(const std::vector<double>& scores, const std::vector<WeightedEdge>& edges,
    std::size_t attempts, std::uint64_t seed) {
    validateGraph(scores.size(), edges);
    if (attempts == 0 || !std::all_of(scores.begin(), scores.end(),
                                      [](double score) { return std::isfinite(score); })) {
        throw std::invalid_argument("Walk optimization requires finite scores and attempts");
    }
    const auto graph = adjacency(scores.size(), edges);
    Rng rng(seed);
    auto best = static_cast<std::size_t>(rng() % scores.size());
    for (std::size_t iteration = 0; iteration < scores.size(); ++iteration) {
        std::vector<bool> better;
        for (const auto score : scores) {
            better.push_back(score > scores[best]);
        }
        const auto next = sampleWalk(graph, better, attempts, rng);
        if (!next) {
            break;
        }
        best = *next;
    }
    return best;
}

std::vector<std::size_t> quantumComponents(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::uint64_t seed) {
    validateGraph(vertices, edges);
    const auto graph = adjacency(vertices, edges);
    std::vector<std::size_t> labels(vertices, vertices);
    Rng rng(seed);
    for (std::size_t start = 0; start < vertices; ++start) {
        if (labels[start] != vertices) {
            continue;
        }
        std::vector<std::size_t> pending{start};
        labels[start] = start;
        for (std::size_t index = 0; index < pending.size(); ++index) {
            for (;;) {
                std::vector<std::size_t> marked;
                for (const auto neighbor : graph[pending[index]]) {
                    if (labels[neighbor] == vertices) {
                        marked.push_back(neighbor);
                    }
                }
                if (marked.empty()) {
                    break;
                }
                const auto hit = groverWitness(vertices, marked, 32, rng);
                if (!hit) {
                    throw std::runtime_error("Quantum connectivity exhausted its witness samples");
                }
                labels[*hit] = start;
                pending.push_back(*hit);
            }
        }
    }
    return labels;
}

std::vector<WeightedEdge> quantumSpanningForest(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::size_t budget, std::uint64_t seed) {
    validateGraph(vertices, edges);
    if (budget == 0 || edges.size() > 1024) {
        throw std::invalid_argument("Spanning reference needs a positive budget and at most 1024 edges");
    }
    Rng random(seed);
    std::vector<std::size_t> groups(vertices);
    std::iota(groups.begin(), groups.end(), std::size_t{0});
    std::vector<WeightedEdge> output;
    for (;;) {
        std::vector<double> costs;
        std::vector<std::size_t> candidates;
        for (std::size_t index = 0; index < edges.size(); ++index) {
            const auto& edge = edges[index];
            if (groups[edge.first] != groups[edge.second]) {
                costs.push_back(edge.weight);
                candidates.push_back(index);
            }
        }
        if (costs.empty()) {
            return output;
        }
        const auto selected = quantumExtremum(costs, Extremum::Minimum, budget, random());
        if (std::any_of(costs.begin(), costs.end(), [&](double cost) { return cost < selected.value; })) {
            throw std::runtime_error("Quantum minimum search did not certify the spanning edge");
        }
        const auto edge = edges[candidates[selected.index]];
        const auto first = groups[edge.first], second = groups[edge.second];
        std::replace(groups.begin(), groups.end(), second, first);
        output.push_back(edge);
    }
}

std::vector<double> quantumShortestPaths(std::size_t vertices, const std::vector<WeightedEdge>& edges,
    std::size_t source, std::size_t budget, std::uint64_t seed) {
    validateGraph(vertices, edges);
    if (source >= vertices || budget == 0 ||
        std::any_of(edges.begin(), edges.end(), [](const auto& edge) { return edge.weight < 0; })) {
        throw std::invalid_argument("Shortest paths requires nonnegative edges, a source, and a budget");
    }
    Rng random(seed);
    std::vector<double> distance(vertices, infinity);
    std::vector<bool> visited(vertices);
    distance[source] = 0;
    for (;;) {
        std::vector<std::size_t> candidates;
        std::vector<double> costs;
        for (std::size_t vertex = 0; vertex < vertices; ++vertex) {
            if (!visited[vertex] && std::isfinite(distance[vertex])) {
                candidates.push_back(vertex);
                costs.push_back(distance[vertex]);
            }
        }
        if (candidates.empty()) {
            return distance;
        }
        const auto selected = quantumExtremum(costs, Extremum::Minimum, budget, random());
        if (std::any_of(costs.begin(), costs.end(), [&](double cost) { return cost < selected.value; })) {
            throw std::runtime_error("Quantum minimum search did not certify the next shortest path");
        }
        const auto vertex = candidates[selected.index];
        visited[vertex] = true;
        for (const auto& edge : edges) {
            if (edge.first == vertex || edge.second == vertex) {
                const auto to = edge.first == vertex ? edge.second : edge.first;
                const auto candidate = distance[vertex] + edge.weight;
                if (!std::isfinite(candidate)) {
                    throw std::overflow_error("Graph distance exceeds double range");
                }
                distance[to] = std::min(distance[to], candidate);
            }
        }
    }
}

std::optional<PellSolution> boundedPellSearch(std::uint64_t d, std::size_t maxY,
    std::size_t queryBudget, std::uint64_t seed) {
    if (d < 2 || d > 10000 || maxY == 0 || maxY > 1024 || queryBudget == 0) {
        throw std::invalid_argument("Pell reference requires 2 <= d <= 10000, 1 <= maxY <= 1024 and a positive query budget");
    }
    const auto root = [](std::uint64_t value) {
        return static_cast<std::uint64_t>(std::llround(std::sqrt(static_cast<double>(value))));
    };
    if (root(d) * root(d) == d) {
        throw std::invalid_argument("Pell d must be nonsquare");
    }
    std::vector<double> costs(maxY, static_cast<double>(maxY + 1));
    for (std::size_t y = 1; y <= maxY; ++y) {
        const auto square = d * y * y + 1;
        const auto x = root(square);
        if (x * x == square) {
            costs[y - 1] = static_cast<double>(y);
        }
    }
    const auto selected = quantumExtremum(costs, Extremum::Minimum, queryBudget, seed);
    const auto verified = *std::min_element(costs.begin(), costs.end());
    if (selected.value != verified) {
        throw std::runtime_error("Pell search exhausted its query budget");
    }
    if (selected.value > static_cast<double>(maxY)) {
        return {};
    }
    const auto y = static_cast<std::uint64_t>(selected.index + 1);
    return PellSolution{root(d * y * y + 1), y};
}

PellPeriodResult fourierPell(std::uint64_t d, std::size_t shots, std::uint64_t seed) {
    if (d < 2 || d > 100 || shots < 32 || shots > 100000) {
        throw std::invalid_argument("Fourier Pell supports 2 <= d <= 100 and 32–100000 shots");
    }
    const auto a0 = static_cast<std::uint64_t>(std::sqrt(static_cast<double>(d)));
    if (a0 * a0 == d) {
        throw std::invalid_argument("Pell d must be nonsquare");
    }
    constexpr std::size_t bits = 8;
    constexpr std::size_t width = 1 << bits;
    std::vector<std::size_t> labels;
    std::vector<std::uint64_t> factors{a0};
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::size_t> index;
    std::uint64_t m = 0, divisor = 1, a = a0;
    for (std::size_t i = 0; i < width; ++i) {
        m = divisor * a - m;
        divisor = (d - m * m) / divisor;
        a = (a0 + m) / divisor;
        const auto label = index.emplace(std::make_pair(m, divisor), index.size()).first->second;
        labels.push_back(label);
        factors.push_back(a);
    }
    const auto labelBits = bitsFor(index.size());
    std::vector<StateVector::Amplitude> amplitudes(width << labelBits);
    for (std::size_t i = 0; i < width; ++i) {
        amplitudes[i + width * labels[i]] = 1 / std::sqrt(static_cast<double>(width));
    }
    auto state = StateVector::fromAmplitudes(bits + labelBits, std::move(amplitudes));
    std::vector<Qubit> wires(bits);
    std::iota(wires.begin(), wires.end(), Qubit{0});
    state.apply({Gate::QFT, wires});
    std::vector<double> probabilities(width);
    for (std::size_t basis = 0; basis < state.amplitudes().size(); ++basis) {
        probabilities[basis % width] += state.probability(basis);
    }
    std::discrete_distribution<std::size_t> sample(probabilities.begin(), probabilities.end());
    Rng rng(seed);
    std::vector<std::size_t> counts(width);
    for (std::size_t i = 0; i < shots; ++i) {
        ++counts[sample(rng)];
    }
    const auto turn = 2 * std::acos(-1.0);
    for (std::size_t period = 1; period <= width / 8; ++period) {
        double correlation = 0;
        for (std::size_t bin = 0; bin < width; ++bin) {
            correlation += counts[bin] * std::cos(turn * period * bin / width);
        }
        if (correlation < 0.65 * shots || labels[period] != labels.front()) {
            continue;
        }
        const auto firstRepeat = std::find(labels.begin() + 1, labels.begin() + period, labels.front());
        if (firstRepeat != labels.begin() + period) {
            continue;
        }
        const auto terms = period % 2 == 0 ? period : 2 * period;
        std::uint64_t x = 1, previousX = 0, y = 0, previousY = 1;
        const auto next = [](std::uint64_t current, std::uint64_t previous, std::uint64_t factor) {
            if (factor && current > (std::numeric_limits<std::uint64_t>::max() - previous) / factor) {
                throw std::overflow_error("Pell solution exceeds 64 bits");
            }
            return factor * current + previous;
        };
        for (std::size_t i = 0; i < terms; ++i) {
            const auto nx = next(x, previousX, factors[i]);
            const auto ny = next(y, previousY, factors[i]);
            previousX = x;
            previousY = y;
            x = nx;
            y = ny;
        }
        return {period, {x, y}};
    }
    throw std::runtime_error("Fourier samples did not resolve the Pell period");
}

} // namespace qubitica::algorithms
