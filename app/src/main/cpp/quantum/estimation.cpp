#include "estimation.h"
#include "shot_engine.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>

namespace qubitica::algorithms {
namespace {

constexpr std::size_t maxIterations = 128;
const double halfPi = std::acos(-1.0) / 2;

double amplitude(double theta) {
    const auto sine = std::sin(theta);
    return sine * sine;
}

AmplitudeTrial trial(double probability, std::size_t power, std::size_t shots,
                     std::mt19937_64& rng) {
    const auto result = runShots(amplitudeAmplification(probability, power), {shots, rng()});
    const auto found = result.counts.find("1");
    return {power, shots, found == result.counts.end() ? 0 : found->second};
}

} // namespace

std::vector<AmplitudeTrial> sampleAmplitude(double probability,
    const std::vector<std::size_t>& schedule, std::size_t shots, std::uint64_t seed) {
    if (schedule.empty() || shots == 0) {
        throw std::invalid_argument("Amplitude sampling requires shots and an amplification schedule");
    }
    std::mt19937_64 rng(seed);
    std::vector<AmplitudeTrial> output;
    for (const auto power : schedule) {
        if (power > maxIterations) {
            throw std::invalid_argument("Amplification power exceeds 128");
        }
        output.push_back(trial(probability, power, shots, rng));
    }
    return output;
}

double maximumLikelihoodAmplitude(const std::vector<AmplitudeTrial>& trials) {
    if (trials.empty()) {
        throw std::invalid_argument("Amplitude likelihood needs measurement data");
    }
    std::size_t maxPower = 0;
    for (const auto& entry : trials) {
        if (entry.iterations > maxIterations || entry.shots == 0 || entry.successes > entry.shots) {
            throw std::invalid_argument("Invalid measurement data");
        }
        maxPower = std::max(maxPower, entry.iterations);
    }
    const auto logLikelihood = [&](double theta) {
        double value = 0;
        for (const auto& entry : trials) {
            const auto p = std::clamp(amplitude((2 * entry.iterations + 1) * theta), 0.0, 1.0);
            if (entry.successes != 0) {
                value += entry.successes * std::log(p);
            }
            if (entry.successes != entry.shots) {
                value += (entry.shots - entry.successes) * std::log1p(-p);
            }
        }
        return value;
    };
    const auto bins = std::max<std::size_t>(4096, (2 * maxPower + 1) * 64);
    const auto delta = halfPi / static_cast<double>(bins);
    double best = 0;
    double score = logLikelihood(0);
    for (std::size_t i = 1; i <= bins; ++i) {
        const auto candidate = i * delta;
        const auto value = logLikelihood(candidate);
        if (value > score) {
            score = value;
            best = candidate;
        }
    }
    auto left = std::max(0.0, best - delta);
    auto right = std::min(halfPi, best + delta);
    for (unsigned i = 0; i < 52; ++i) {
        const auto a = left + (right - left) / 3;
        const auto b = right - (right - left) / 3;
        if (logLikelihood(a) < logLikelihood(b)) {
            left = a;
        } else {
            right = b;
        }
    }
    const auto refined = (left + right) / 2;
    return amplitude(logLikelihood(refined) > score ? refined : best);
}

AmplitudeInterval iterativeAmplitude(double probability, std::size_t shots, std::size_t rounds,
                                    double failure, std::uint64_t seed) {
    if (!(probability >= 0 && probability <= 1) || !(failure > 0 && failure < 1) ||
        shots == 0 || rounds == 0 || rounds > 64) {
        throw std::invalid_argument("Invalid iterative amplitude estimation settings");
    }
    std::mt19937_64 rng(seed);
    AmplitudeInterval output{};
    double low = 0, high = halfPi;
    const auto radius = std::sqrt((std::log(2.0 * rounds) - std::log(failure)) / (2.0 * shots));
    for (std::size_t round = 0; round < rounds; ++round) {
        std::size_t power = 0;
        std::size_t segment = 0;
        if (round != 0) {
            for (std::size_t candidate = maxIterations; candidate > 0; --candidate) {
                const auto factor = static_cast<double>(2 * candidate + 1);
                const auto first = static_cast<std::size_t>(std::floor(low * factor / halfPi));
                if (high * factor <= (first + 1) * halfPi) {
                    power = candidate;
                    segment = first;
                    break;
                }
            }
        }
        const auto measured = trial(probability, power, shots, rng);
        output.trials.push_back(measured);
        const auto estimate = static_cast<double>(measured.successes) / shots;
        const auto angle = [](double p) { return std::asin(std::sqrt(std::clamp(p, 0.0, 1.0))); };
        const auto a = angle(estimate - radius);
        const auto b = angle(estimate + radius);
        const auto factor = static_cast<double>(2 * power + 1);
        const auto origin = segment * halfPi;
        const auto newLow = (origin + (segment % 2 == 0 ? a : halfPi - b)) / factor;
        const auto newHigh = (origin + (segment % 2 == 0 ? b : halfPi - a)) / factor;
        if (std::max(low, newLow) > std::min(high, newHigh)) {
            // A confidence-bound failure is reported as an inconsistent run.
            throw std::runtime_error("Iterative amplitude confidence intervals did not overlap");
        }
        low = std::max(low, newLow);
        high = std::min(high, newHigh);
    }
    output.lower = amplitude(low);
    output.upper = amplitude(high);
    output.estimate = amplitude((low + high) / 2);
    return output;
}

Circuit expectationAmplification(const std::vector<double>& values, std::size_t power) {
    const auto size = values.size();
    if (size == 0 || size > 32 || (size & (size - 1)) != 0 || power > maxIterations) {
        throw std::invalid_argument("Mean estimation requires a power-of-two table of 1–32 values");
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < size) {
        ++bits;
    }
    Circuit circuit{bits + 1, 1};
    const auto gate = [&](Gate kind, Qubit target, std::vector<Qubit> controls = {},
                          std::vector<double> parameters = {}) {
        circuit.instructions.push_back({GateOperation{kind, {target}, std::move(controls),
                                                       std::move(parameters)}});
    };
    std::vector<Qubit> address;
    for (Qubit q = 0; q < bits; ++q) {
        address.push_back(q);
    }
    std::vector<double> angles;
    for (const auto p : values) {
        if (!(p >= 0 && p <= 1)) {
            throw std::invalid_argument("Mean-estimation values must be in [0, 1]");
        }
        angles.push_back(2 * std::asin(std::sqrt(p)));
    }
    const auto encode = [&](std::size_t index, bool inverse) {
        if (angles[index] == 0) {
            return;
        }
        for (const auto q : address) {
            if (((index >> q) & 1) == 0) {
                gate(Gate::X, q);
            }
        }
        const auto angle = inverse ? -angles[index] : angles[index];
        if (address.empty()) {
            gate(Gate::Ry, bits, {}, {angle});
        } else {
            gate(Gate::MCU, bits, address, {angle, 0, 0, 0});
        }
        for (const auto q : address) {
            if (((index >> q) & 1) == 0) {
                gate(Gate::X, q);
            }
        }
    };
    const auto prepare = [&](bool inverse) {
        if (!inverse) {
            for (const auto q : address) {
                gate(Gate::H, q);
            }
        }
        for (std::size_t i = 0; i < size; ++i) {
            encode(inverse ? size - 1 - i : i, inverse);
        }
        if (inverse) {
            for (const auto q : address) {
                gate(Gate::H, q);
            }
        }
    };
    prepare(false);
    for (std::size_t i = 0; i < power; ++i) {
        gate(Gate::Z, bits);
        prepare(true);
        for (Qubit q = 0; q <= bits; ++q) {
            gate(Gate::X, q);
        }
        if (address.empty()) {
            gate(Gate::Z, bits);
        } else {
            gate(Gate::MCZ, bits, address);
        }
        for (Qubit q = 0; q <= bits; ++q) {
            gate(Gate::X, q);
        }
        prepare(false);
    }
    circuit.instructions.push_back({Measurement{bits, 0}});
    return circuit;
}

double quantumMean(const std::vector<double>& values, std::size_t shots, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<AmplitudeTrial> data;
    for (const std::size_t power : {0, 1, 2, 4, 8}) {
        const auto result = runShots(expectationAmplification(values, power), {shots, rng()});
        const auto found = result.counts.find("1");
        data.push_back({power, shots, found == result.counts.end() ? 0 : found->second});
    }
    return maximumLikelihoodAmplitude(data);
}

double quantumTailRisk(const std::vector<double>& losses, double threshold,
                       std::size_t shots, std::uint64_t seed) {
    if (!std::isfinite(threshold)) {
        throw std::invalid_argument("Tail threshold must be finite");
    }
    std::vector<double> indicators;
    for (const auto loss : losses) {
        if (!std::isfinite(loss)) {
            throw std::invalid_argument("Loss samples must be finite");
        }
        indicators.push_back(loss >= threshold ? 1 : 0);
    }
    return quantumMean(indicators, shots, seed);
}

double quantumCallPrice(const std::vector<double>& prices, double strike, double discount,
                        std::size_t shots, std::uint64_t seed) {
    if (!(strike >= 0) || !std::isfinite(strike) || !(discount > 0) || !std::isfinite(discount)) {
        throw std::invalid_argument("Invalid call strike or discount factor");
    }
    std::vector<double> payoff;
    double scale = 0;
    for (const auto price : prices) {
        if (!(price >= 0) || !std::isfinite(price)) {
            throw std::invalid_argument("Terminal prices must be finite and nonnegative");
        }
        const auto value = std::max(0.0, price - strike);
        payoff.push_back(value);
        scale = std::max(scale, value);
    }
    if (scale > 0) {
        for (auto& value : payoff) {
            value /= scale;
        }
    }
    return discount * scale * quantumMean(payoff, shots, seed);
}

double fasterAmplitude(double probability, std::size_t levels, std::size_t shots,
                       std::uint64_t seed) {
    if (!(probability >= 0 && probability <= 1) || levels == 0 || levels > 8 || shots < 256) {
        throw std::invalid_argument("Faster amplitude reference requires 1–8 levels and at least 256 shots");
    }
    std::mt19937_64 rng(seed);
    const auto pi = 2 * halfPi;
    const auto margin = std::sqrt(2 * std::log(400.0 * levels) / shots);
    const auto cosine = [&](std::size_t power) {
        const auto counts = trial(probability / 16, power, shots, rng);
        return 1 - 2 * static_cast<double>(counts.successes) / counts.shots;
    };
    double theta = 0;
    double offset = 0;
    std::size_t anchor = 0;
    for (std::size_t level = 1; level <= levels; ++level) {
        const auto power = std::size_t{1} << (level - 1);
        const auto frequency = static_cast<double>(4 * power + 2);
        const auto c = cosine(power);
        if (anchor == 0) {
            const auto low = std::acos(std::clamp(c + margin, -1.0, 1.0)) / frequency;
            const auto high = std::acos(std::clamp(c - margin, -1.0, 1.0)) / frequency;
            theta = (low + high) / 2;
            if (4 * power * high >= 3 * pi / 8 && 4 * power * theta > pi / 8) {
                anchor = power;
                offset = 4 * power * theta;
            }
        } else {
            const auto shifted = cosine(power + anchor);
            if (std::abs(std::sin(offset)) < 0.15) {
                throw std::runtime_error("Faster amplitude phase anchor was poorly conditioned");
            }
            const auto sine = (c * std::cos(offset) - shifted) / std::sin(offset);
            const auto principal = std::atan2(sine, c);
            const auto cycles = std::round((frequency * theta - principal) / (2 * pi));
            theta = (principal + 2 * pi * cycles) / frequency;
        }
    }
    return std::clamp(16 * amplitude(std::max(0.0, theta)), 0.0, 1.0);
}

} // namespace qubitica::algorithms
