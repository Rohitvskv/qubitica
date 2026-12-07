#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr unsigned Seed = 704924;
constexpr unsigned Buckets = 16;
using Histogram = std::array<std::size_t, Buckets>;

auto ns(Clock::duration duration) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
}

std::vector<double> weights(std::size_t n, const std::string& shape) {
    std::vector<double> values(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (shape == "uniform") values[i] = 1;
        else if (shape == "dense") values[i] = 1 + ((i * 997) % 1009);
        else if (shape == "sparse") values[i] = i % 997 == 0 ? 1 : 0;
        else values[i] = i == 0 ? 32.0 * n : 1;
    }
    return values;
}

struct Measurement {
    Histogram counts{};
    std::int64_t prepareNs{}, drawNs{}, tallyNs{};
    std::size_t extraBytes{};
};

Measurement sample(const std::vector<double>& values, unsigned shots, const std::string& method) {
    Measurement result;
    const auto start = Clock::now();
    const auto n = values.size();
    const auto total = std::accumulate(values.begin(), values.end(), 0.0);
    std::vector<double> table;
    std::vector<std::size_t> other;
    std::size_t temporaryBytes = 0;
    if (method == "cdf") {
        table.resize(n);
        std::partial_sum(values.begin(), values.end(), table.begin());
    } else if (method == "alias") {
        table.resize(n);
        other.resize(n);
        std::vector<std::size_t> low, high;
        low.reserve(n);
        high.reserve(n);
        temporaryBytes = (low.capacity() + high.capacity()) * sizeof(std::size_t);
        for (std::size_t i = 0; i < n; ++i) {
            table[i] = values[i] * n / total;
            (table[i] < 1 ? low : high).push_back(i);
        }
        while (!low.empty() && !high.empty()) {
            const auto under = low.back();
            low.pop_back();
            const auto over = high.back();
            high.pop_back();
            other[under] = over;
            table[over] -= 1 - table[under];
            (table[over] < 1 ? low : high).push_back(over);
        }
        for (const auto i : low) table[i] = 1;
        for (const auto i : high) table[i] = 1;
    }
    const auto prepared = Clock::now();
    std::mt19937_64 random(Seed);
    std::vector<double> draws;
    std::vector<std::size_t> samples;
    if (method == "alias") {
        samples.resize(shots);
        for (auto& sample : samples) {
            const double draw = std::generate_canonical<double, 53>(random) * n;
            const auto index = static_cast<std::size_t>(draw);
            sample = draw - index < table[index] ? index : other[index];
        }
    } else {
        draws.resize(shots);
        for (auto& draw : draws) draw = std::generate_canonical<double, 53>(random) * total;
        if (method == "sorted_scan") std::sort(draws.begin(), draws.end());
    }
    const auto drawn = Clock::now();
    const auto tally = [&](std::size_t index, std::size_t count = 1) {
        result.counts[index * Buckets / n] += count;
    };
    if (method == "sorted_scan") {
        double cumulative = 0;
        auto next = draws.begin();
        for (std::size_t i = 0; i < n && next != draws.end(); ++i) {
            cumulative += values[i];
            auto end = next;
            while (end != draws.end() && *end < cumulative) ++end;
            if (next != end) tally(i, end - next);
            next = end;
        }
    } else if (method == "cdf") {
        for (const auto draw : draws)
            tally(std::upper_bound(table.begin(), table.end(), draw) - table.begin());
    } else {
        for (const auto index : samples) tally(index);
    }
    const auto done = Clock::now();
    const auto tableBytes = table.capacity() * sizeof(double) + other.capacity() * sizeof(std::size_t);
    result.extraBytes = tableBytes + std::max(temporaryBytes,
        draws.capacity() * sizeof(double) + samples.capacity() * sizeof(std::size_t));
    result.prepareNs = ns(prepared - start);
    result.drawNs = ns(drawn - prepared);
    result.tallyNs = ns(done - drawn);
    return result;
}
}

int main() {
    std::cout << "width,distribution,shots,method,trial,seed,prepare_ns,draw_ns,tally_ns,total_ns,peak_extra_bytes,bucket_tv\n";
    for (const unsigned width : {14, 18, 20}) {
        for (const std::string shape : {"uniform", "dense", "sparse", "concentrated"}) {
            const auto values = weights(std::size_t{1} << width, shape);
            std::array<double, Buckets> exact{};
            const auto total = std::accumulate(values.begin(), values.end(), 0.0);
            for (std::size_t i = 0; i < values.size(); ++i)
                exact[i * Buckets / values.size()] += values[i] / total;
            for (const unsigned shots : {1, 1024, 65536}) {
                for (unsigned trial = 0; trial <= 5; ++trial) {
                    Histogram baseline{};
                    for (const std::string method : {"sorted_scan", "cdf", "alias"}) {
                        const auto run = sample(values, shots, method);
                        if (std::accumulate(run.counts.begin(), run.counts.end(), std::size_t{0}) != shots)
                            throw std::runtime_error("Incorrect number of sampled outcomes");
                        if (method == "sorted_scan") baseline = run.counts;
                        if (method == "cdf" && baseline != run.counts)
                            throw std::runtime_error("Seeded CDF and scan disagree");
                        double tv = 0;
                        for (unsigned i = 0; i < Buckets; ++i)
                            tv += std::abs(exact[i] - static_cast<double>(run.counts[i]) / shots);
                        tv /= 2;
                        if (shots == 65536 && tv > 0.03)
                            throw std::runtime_error("Bucket distribution accuracy threshold exceeded");
                        if (trial) std::cout << width << ',' << shape << ',' << shots << ',' << method << ','
                            << trial << ',' << Seed << ',' << run.prepareNs << ',' << run.drawNs << ','
                            << run.tallyNs << ',' << run.prepareNs + run.drawNs + run.tallyNs
                            << ',' << run.extraBytes << ',' << tv << '\n';
                    }
                }
            }
        }
    }
}
