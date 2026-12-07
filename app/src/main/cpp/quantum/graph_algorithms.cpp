#include "graph_algorithms.h"
#include "shot_engine.h"

#include <cmath>
#include <numeric>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

std::size_t registerBits(std::size_t size) {
    std::size_t bits = 1;
    while ((std::size_t{1} << bits) < size) {
        ++bits;
    }
    return bits;
}

void validateMatrix(const TransitionMatrix& matrix) {
    if (matrix.size() < 2 || matrix.size() > 64) {
        throw std::invalid_argument("Quantum graph reference supports 2–64 vertices");
    }
    for (const auto& row : matrix) {
        if (row.size() != matrix.size()) {
            throw std::invalid_argument("Graph matrix must be square");
        }
        for (const auto value : row) {
            if (!(value >= 0) || !std::isfinite(value)) {
                throw std::invalid_argument("Graph weights must be finite and nonnegative");
            }
        }
    }
}

class Walk {
public:
    explicit Walk(const TransitionMatrix& stochastic)
        : n_(stochastic.size()), bits_(registerBits(n_)), stride_(std::size_t{1} << bits_),
          roots_(stochastic), state_(stride_ * stride_) {
        validateMatrix(stochastic);
        const auto scale = 1 / std::sqrt(static_cast<double>(n_));
        for (std::size_t x = 0; x < n_; ++x) {
            const auto sum = std::accumulate(roots_[x].begin(), roots_[x].end(), 0.0);
            if (std::abs(sum - 1) > 1e-12) {
                throw std::invalid_argument("Each transition row must sum to one");
            }
            for (std::size_t y = 0; y < n_; ++y) {
                roots_[x][y] = std::sqrt(roots_[x][y] / sum);
                state_[x + stride_ * y] = scale * roots_[x][y];
            }
        }
    }

    void step() {
        reflectAndSwap();
        reflectAndSwap();
    }

    void addDestinationMarginal(std::vector<double>& distribution) const {
        for (std::size_t y = 0; y < n_; ++y) {
            for (std::size_t x = 0; x < n_; ++x) {
                distribution[y] += std::norm(state_[x + stride_ * y]);
            }
        }
    }

    StateVector finish() && {
        // Repeated reflections can introduce harmless floating-point norm drift.
        double norm = 0;
        for (const auto value : state_) {
            norm += std::norm(value);
        }
        for (auto& value : state_) {
            value /= std::sqrt(norm);
        }
        return StateVector::fromAmplitudes(2 * bits_, std::move(state_));
    }

private:
    void reflectAndSwap() {
        for (std::size_t x = 0; x < n_; ++x) {
            StateVector::Amplitude projection{};
            for (std::size_t y = 0; y < n_; ++y) {
                projection += roots_[x][y] * state_[x + stride_ * y];
            }
            for (std::size_t y = 0; y < n_; ++y) {
                auto& value = state_[x + stride_ * y];
                value = 2.0 * roots_[x][y] * projection - value;
            }
        }
        for (std::size_t x = 0; x < n_; ++x) {
            for (std::size_t y = 0; y < x; ++y) {
                std::swap(state_[x + stride_ * y], state_[y + stride_ * x]);
            }
        }
    }

    std::size_t n_;
    std::size_t bits_;
    std::size_t stride_;
    TransitionMatrix roots_;
    std::vector<StateVector::Amplitude> state_;
};

} // namespace

StateVector szegedyWalk(const TransitionMatrix& matrix, std::size_t steps) {
    validateMatrix(matrix);
    if (steps > 10000) {
        throw std::invalid_argument("Szegedy walk supports up to 10,000 steps");
    }
    Walk walk(matrix);
    for (std::size_t i = 0; i < steps; ++i) {
        walk.step();
    }
    return std::move(walk).finish();
}

std::vector<double> quantumPageRank(const TransitionMatrix& adjacency, double damping,
                                   std::size_t steps) {
    validateMatrix(adjacency);
    if (!(damping >= 0 && damping < 1) || steps == 0 || steps > 10000) {
        throw std::invalid_argument("Invalid PageRank damping or averaging window");
    }
    auto matrix = adjacency;
    const auto uniform = 1.0 / matrix.size();
    for (auto& row : matrix) {
        const auto total = std::accumulate(row.begin(), row.end(), 0.0);
        if (!std::isfinite(total)) {
            throw std::invalid_argument("Graph row weight overflows");
        }
        for (auto& value : row) {
            value = damping * (total > 0 ? value / total : uniform) + (1 - damping) * uniform;
        }
    }
    Walk walk(matrix);
    std::vector<double> result(matrix.size());
    for (std::size_t step = 0; step < steps; ++step) {
        walk.addDestinationMarginal(result);
        if (step + 1 < steps) {
            walk.step();
        }
    }
    for (auto& value : result) {
        value /= steps;
    }
    return result;
}

std::optional<std::array<std::size_t, 3>> triangleSearch(std::size_t vertices,
    const std::vector<WeightedEdge>& edges, std::size_t shots, std::uint64_t seed) {
    if (vertices < 3 || vertices > 16 || shots == 0) {
        throw std::invalid_argument("Triangle search requires 3–16 vertices and positive shots");
    }
    std::vector<std::vector<bool>> adjacent(vertices, std::vector<bool>(vertices));
    for (const auto& edge : edges) {
        if (edge.first >= vertices || edge.second >= vertices || edge.first == edge.second) {
            throw std::invalid_argument("Invalid triangle-search graph edge");
        }
        adjacent[edge.first][edge.second] = adjacent[edge.second][edge.first] = true;
    }
    std::vector<std::array<std::size_t, 3>> candidates;
    std::vector<std::size_t> marked;
    for (std::size_t a = 0; a < vertices; ++a) {
        for (std::size_t b = a + 1; b < vertices; ++b) {
            for (std::size_t c = b + 1; c < vertices; ++c) {
                if (adjacent[a][b] && adjacent[b][c] && adjacent[c][a]) {
                    marked.push_back(candidates.size());
                }
                candidates.push_back({a, b, c});
            }
        }
    }
    const auto result = runShots(grover(registerBits(candidates.size()), marked), {shots, seed});
    for (const auto& [label, count] : result.counts) {
        if (count == 0) {
            continue;
        }
        const auto index = std::stoul(label, nullptr, 2);
        if (index < candidates.size()) {
            const auto [a, b, c] = candidates[index];
            if (adjacent[a][b] && adjacent[b][c] && adjacent[c][a]) {
                return candidates[index];
            }
        }
    }
    return {};
}

} // namespace qubitica::algorithms
