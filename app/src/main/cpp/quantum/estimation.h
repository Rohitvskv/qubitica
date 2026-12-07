#pragma once
#include "algorithms.h"

namespace qubitica::algorithms {

struct AmplitudeTrial {
    std::size_t iterations;
    std::size_t shots;
    std::size_t successes;
};

double maximumLikelihoodAmplitude(const std::vector<AmplitudeTrial>& trials);
std::vector<AmplitudeTrial> sampleAmplitude(double probability,
    const std::vector<std::size_t>& schedule, std::size_t shots, std::uint64_t seed);

struct AmplitudeInterval {
    double estimate, lower, upper;
    std::vector<AmplitudeTrial> trials;
};

// Adaptively selects unaliased Grover powers using a Hoeffding confidence interval.
AmplitudeInterval iterativeAmplitude(double probability, std::size_t shotsPerRound,
    std::size_t rounds, double failureProbability, std::uint64_t seed);

Circuit expectationAmplification(const std::vector<double>& normalizedValues, std::size_t power);
double quantumMean(const std::vector<double>& normalizedValues, std::size_t shots, std::uint64_t seed);
double quantumTailRisk(const std::vector<double>& losses, double threshold,
                       std::size_t shots, std::uint64_t seed);
double quantumCallPrice(const std::vector<double>& terminalPrices, double strike, double discount,
                        std::size_t shots, std::uint64_t seed);

double fasterAmplitude(double probability, std::size_t levels, std::size_t shotsPerTrial,
                       std::uint64_t seed);

} // namespace qubitica::algorithms
