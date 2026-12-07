#include "pell_regulator.h"
#include "state_vector.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace qubitica::algorithms {
namespace {

using Integer = std::int64_t;
constexpr double grid = 1.0 / 16;
constexpr double epsilon = 1e-10;

struct Bezout { Integer gcd, x, y; };

Bezout bezout(Integer a, Integer b) {
    if (b == 0) {
        return {a, 1, 0};
    }
    const auto next = bezout(b, a % b);
    return {next.gcd, next.y, next.x - (a / b) * next.y};
}

// Normalized ideal Z + ((b + sqrt(discriminant)) / (2a)) Z.
struct Ideal { Integer a, b; double distance; bool negativeNorm = false; };

class Infrastructure {
public:
    explicit Infrastructure(Integer discriminant)
        : discriminant_(discriminant), root_(std::sqrt(static_cast<double>(discriminant))) {}

    Ideal unit() const { return {1, normal(discriminant_, 1), 0}; }

    Ideal successor(Ideal ideal) const {
        const auto a = std::abs(discriminant_ - ideal.b * ideal.b) / (4 * ideal.a);
        return {a, normal(-ideal.b, a),
                ideal.distance + std::log(std::abs(ideal.b + root_) / (2 * ideal.a)), 
                ideal.negativeNorm != (ideal.b * ideal.b < discriminant_)};
    }

    Ideal predecessor(Ideal ideal) const {
        const auto b = normal(-ideal.b, ideal.a);
        const auto a = (discriminant_ - b * b) / (4 * ideal.a);
        return {a, normal(b, a),
                ideal.distance + std::log((root_ - b) / (2 * ideal.a)), !ideal.negativeNorm};
    }

    Ideal atOrBefore(Ideal ideal, double target) const {
        while (ideal.distance > target + epsilon) {
            ideal = predecessor(ideal);
        }
        auto next = successor(ideal);
        while (next.distance <= target + epsilon) {
            ideal = next;
            next = successor(ideal);
        }
        return ideal;
    }

    Ideal multiply(Ideal lhs, Ideal rhs) const {
        const auto ab = bezout(lhs.a, rhs.a);
        const auto all = bezout(ab.gcd, (lhs.b + rhs.b) / 2);
        const auto a = lhs.a * rhs.a / (all.gcd * all.gcd);
        const auto b = (all.x * (ab.x * lhs.a * rhs.b + ab.y * rhs.a * lhs.b) +
                        all.y * (lhs.b * rhs.b + discriminant_) / 2) / all.gcd;
        Ideal result{a, normal(b, a), lhs.distance + rhs.distance - std::log(all.gcd),
                     lhs.negativeNorm != rhs.negativeNorm};
        while (result.b < 0 || result.b + root_ <= 2 * result.a) {
            result = successor(result);
        }
        return result;
    }

private:
    Integer normal(Integer b, Integer a) const {
        const auto upper = a < root_ ? static_cast<Integer>(root_) : a;
        const auto modulus = 2 * a;
        const auto remainder = (upper - b) % modulus;
        return upper - (remainder < 0 ? remainder + modulus : remainder);
    }

    Integer discriminant_;
    double root_;
};

class RegulatorOracle {
public:
    RegulatorOracle(Integer discriminant, std::size_t bits) : infrastructure_(discriminant) {
        powers_.push_back(infrastructure_.atOrBefore(infrastructure_.unit(), grid));
        for (std::size_t bit = 1; bit < bits; ++bit) {
            const auto half = powers_.back();
            powers_.push_back(infrastructure_.atOrBefore(infrastructure_.multiply(half, half),
                                                        (std::size_t{1} << bit) * grid));
        }
    }

    Ideal evaluate(std::size_t input) const {
        auto value = infrastructure_.unit();
        auto remaining = input;
        for (std::size_t bit = 0; remaining != 0; ++bit, remaining >>= 1) {
            if ((remaining & 1) != 0) {
                value = infrastructure_.multiply(value, powers_[bit]);
            }
        }
        return infrastructure_.atOrBefore(value, input * grid);
    }

    auto label(std::size_t input) const {
        const auto ideal = evaluate(input);
        const auto gap = std::max(0.0, input * grid - ideal.distance);
        return std::make_tuple(ideal.a, ideal.b, static_cast<Integer>(std::floor(gap / (2 * grid))));
    }

    Ideal nearbyUnit(std::size_t input) const {
        auto ideal = evaluate(input);
        const auto threshold = input * grid + grid;
        while (ideal.distance <= threshold + epsilon) {
            if (ideal.a == 1 && ideal.distance >= input * grid - grid - epsilon) {
                return ideal;
            }
            ideal = infrastructure_.successor(ideal);
        }
        return infrastructure_.unit();
    }

private:
    Infrastructure infrastructure_;
    std::vector<Ideal> powers_;
};

} // namespace

double hallgrenRegulator(std::uint64_t d, std::size_t inputBits,
                         std::size_t shots, std::uint64_t seed) {
    if (d < 2 || d > 100 || inputBits < 8 || inputBits > 12 || shots < 32 || shots > 2048) {
        throw std::invalid_argument("Hallgren reference requires 2 <= d <= 100, 8–12 input bits and 32–2048 shots");
    }
    const auto root = static_cast<std::uint64_t>(std::sqrt(static_cast<double>(d)));
    if (root * root == d) {
        throw std::invalid_argument("Hallgren radicand must be nonsquare");
    }
    const auto width = std::size_t{1} << inputBits;
    const RegulatorOracle oracle(static_cast<Integer>(4 * d), inputBits);
    using Label = std::tuple<Integer, Integer, Integer>;
    std::map<Label, std::vector<std::size_t>> fibers;
    std::vector<Label> labels;
    labels.reserve(width);
    for (std::size_t i = 0; i < width; ++i) {
        labels.push_back(oracle.label(i));
        fibers[labels.back()].push_back(i);
    }

    // Measuring the oracle register first leaves a uniform superposition over its fiber.
    std::vector<Qubit> wires(inputBits);
    std::iota(wires.begin(), wires.end(), Qubit{0});
    std::map<Label, std::discrete_distribution<std::size_t>> distributions;
    std::vector<std::size_t> samples;
    std::mt19937_64 random(seed);
    std::uniform_int_distribution<std::size_t> select(0, width - 1);
    for (std::size_t shot = 0; shot < shots; ++shot) {
        const auto& label = labels[select(random)];
        auto histogram = distributions.find(label);
        if (histogram == distributions.end()) {
            const auto& fiber = fibers.at(label);
            std::vector<StateVector::Amplitude> amplitudes(width);
            for (const auto index : fiber) {
                amplitudes[index] = 1 / std::sqrt(static_cast<double>(fiber.size()));
            }
            auto state = StateVector::fromAmplitudes(inputBits, std::move(amplitudes));
            state.apply({Gate::QFT, wires});
            std::vector<double> probabilities(width);
            for (std::size_t index = 0; index < width; ++index) {
                probabilities[index] = state.probability(index);
            }
            histogram = distributions.try_emplace(label, probabilities.begin(), probabilities.end()).first;
        }
        samples.push_back(histogram->second(random));
    }

    const auto angle = 2 * std::acos(-1.0) / width;
    for (std::size_t shift = 3; shift <= width / 4; ++shift) {
        double score = 0;
        for (const auto bin : samples) {
            score += std::cos(angle * static_cast<double>(std::min(bin, width - bin)) * shift);
        }
        if (score >= 0.28 * shots) {
            if (auto unit = oracle.nearbyUnit(shift); unit.distance > 0) {
                const auto period = unit.distance;
                // A Fourier peak can occur at a multiple of the fundamental period.
                for (std::size_t divisor = static_cast<std::size_t>(period / 0.48); divisor > 1; --divisor) {
                    const auto target = period / divisor;
                    const auto candidate = oracle.nearbyUnit(static_cast<std::size_t>(std::llround(target / grid)));
                    if (std::abs(candidate.distance - target) <= epsilon) {
                        unit = candidate;
                        break;
                    }
                }
                return unit.negativeNorm ? 2 * unit.distance : unit.distance;
            }
        }
    }
    throw std::runtime_error("Hallgren samples did not resolve the regulator in the Fourier window");
}

} // namespace qubitica::algorithms