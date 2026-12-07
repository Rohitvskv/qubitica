#include "quantum/gpu_state_vector.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <fstream>
#include <future>
#include <thread>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace qubitica;

namespace {
using Clock = std::chrono::steady_clock;
auto nanos(Clock::duration duration) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
}

Circuit fixture(unsigned width, unsigned depth, bool randomized) {
    Circuit circuit{width, width};
    std::mt19937 random(704923 + width + depth);
    const auto append = [&](Gate gate, Qubit target, Qubit control) {
        if (gate == Gate::CX || gate == Gate::CZ)
            circuit.instructions.push_back({GateOperation{gate, {target}, {control}}});
        else
            circuit.instructions.push_back({GateOperation{gate, {target}}});
    };
    if (!randomized) {
        for (unsigned layer = 0; layer < 4; ++layer) {
            for (Qubit q = 0; q < width; ++q) {
                append(Gate::H, q, 0);
                append(Gate::T, q, 0);
            }
            for (Qubit q = 1; q < width; q += 2)
                append(Gate::CX, (q + layer) % width, (q + layer - 1) % width);
        }
        return circuit;
    }
    for (Qubit q = 0; q < width; ++q) append(Gate::H, q, 0);
    for (Qubit q = 1; q < width; ++q) append(Gate::CZ, q, q - 1);
    const Gate gates[]{Gate::H, Gate::T, Gate::S, Gate::X, Gate::Z, Gate::CX, Gate::CZ};
    while (circuit.instructions.size() < depth) {
        const auto q = random() % width;
        append(gates[random() % 7], q, (q + 1 + random() % (width - 1)) % width);
    }
    return circuit;
}

long peakRssKiB() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
        if (line.rfind("VmHWM:", 0) == 0) return std::stol(line.substr(6));
    return -1;
}

void profile(unsigned width, unsigned trials, unsigned shots, unsigned workers, bool fusion, bool gpu, bool splitWait = false) {
    if (width < 14 || width > 20 || trials == 0 || trials > 50 || shots == 0 || shots > 100000)
        throw std::invalid_argument("Profile fixture dimensions out of range");
    const auto start = Clock::now();
    const auto circuit = fixture(width, 0, false);
    const auto preparation = nanos(Clock::now() - start);
    std::cout << "width,shots,trial,phase,backend,workers,fusion,prepare_ns,translation_ns,egl_and_limits_ns,"
                 "shader_ns,buffer_setup_ns,allocation_upload_ns,dispatch_cpu_ns,gpu_timer_ns,pre_map_fence_ns,map_wait_ns,"
                 "readback_ns,normalize_ns,output_mapping_ns,probability_total_ns,draw_allocation_ns,"
                 "rng_ns,sort_ns,scan_histogram_ns,app_response_ns,native_total_ns,buffer_bytes,ssbo_limit_bytes,process_peak_rss_kib\n";
    for (unsigned trial = 0; trial < trials + 6; ++trial) {
        ShotProfile stages;
        ShotOptions options;
        options.profile = &stages;
#ifdef QUBITICA_GPU_TEST_FAULTS
        options.gpuSeparateMapWait = splitWait;
#endif
        options.shots = shots;
        options.seed = 26;
        options.preferGpu = gpu;
        options.maxExactOutcomes = 256;
        options.stateVectorThreads = workers;
        options.stateVectorParallelMinQubits = 0;
        options.fuseIdealGatePairs = fusion;
        const auto begin = Clock::now();
        const auto result = runShots(circuit, options);
        const auto end = Clock::now();
        if (result.usedGpu != gpu) throw std::runtime_error("Requested backend did not dispatch");
        std::size_t count = 0;
        for (const auto& [label, value] : result.counts) count += value;
        if (count != shots) throw std::runtime_error("Shot count mismatch");
        if (trial > 0 && trial < 6) continue;
        std::cout << width << ',' << shots << ',' << trial << ',' << (trial == 0 ? "first" : "steady")
            << ',' << (gpu ? "gpu" : "cpu") << ',' << workers << ',' << fusion << ',' << preparation
            << ',' << stages.translation << ',' << stages.context << ',' << stages.shader
            << ',' << stages.bufferSetup << ',' << stages.allocationUpload << ',' << stages.dispatch << ',';
        if (stages.gpuTimerValid) std::cout << stages.gpuTimeNs;
        std::cout << ',' << stages.preMapFenceNs << ',' << stages.mapWait << ',' << stages.readback << ',' << stages.normalize
            << ',' << stages.outputMapping << ',' << stages.probabilityTotal << ',' << stages.drawAllocation
            << ',' << stages.rng << ',' << stages.sort << ',' << stages.scanHistogram
            << ",," << nanos(end - begin) << ',' << stages.gpuBufferBytes << ',' << stages.ssboLimitBytes
            << ',' << peakRssKiB() << '\n';
    }
}

#ifdef QUBITICA_GPU_TEST_FAULTS
void checkFailures() {
    Circuit circuit{14, 14};
    circuit.instructions.push_back({GateOperation{Gate::H, {0}}});
    circuit.instructions.push_back({GateOperation{Gate::CX, {13}, {0}}});
    while (circuit.instructions.size() < 530)
        circuit.instructions.push_back({GateOperation{Gate::Z, {13}}});

    ShotOptions options;
    options.seed = 704927;
    options.shots = 4096;
    const auto reference = runShots(circuit, options);
    options.preferGpu = true;
    if (!runShots(circuit, options).usedGpu) throw std::runtime_error("Baseline GLES execution unavailable");
    const std::pair<GpuTestFault, const char*> faults[]{
        {GpuTestFault::Context, "context_initialization"},
        {GpuTestFault::Shader, "shader_compile"},
        {GpuTestFault::Buffer, "invalid_buffer_size"},
        {GpuTestFault::Fence, "fence_failure_branch"},
        {GpuTestFault::Map, "map_failure_branch"},
        {GpuTestFault::InvalidNorm, "nonfinite_norm"},
        {GpuTestFault::CancelReadback, "cancel_while_mapped"}
    };
    std::cout << "fault,trial,expected_result,status\n";
    for (unsigned trial = 1; trial <= 3; ++trial) {
        for (const auto& [fault, label] : faults) {
            options.gpuTestFault = fault;
            bool passed = false;
            try {
                const auto result = runShots(circuit, options);
                passed = fault != GpuTestFault::CancelReadback && !result.usedGpu &&
                    result.counts == reference.counts && result.exactProbabilities == reference.exactProbabilities;
            } catch (const SimulationCancelled&) {
                passed = fault == GpuTestFault::CancelReadback;
            }
            const auto expected = fault == GpuTestFault::CancelReadback ? "cancelled" : "cpu_exact_replay";
            std::cout << label << ',' << trial << ',' << expected << ',' << (passed ? "PASS" : "FAIL") << '\n';
            if (!passed) throw std::runtime_error("Wrong failure result");
            options.gpuTestFault = GpuTestFault::None;
            const auto retry = runShots(circuit, options);
            if (!retry.usedGpu || retry.counts != reference.counts) throw std::runtime_error("GPU recovery failed");
        }
    }
}
#endif

void cancelGpuRun() {
    const auto circuit = fixture(20, 2000, true);
    std::atomic_bool cancelled{false};
    std::promise<void> entered;
    auto started = entered.get_future();
    auto task = std::async(std::launch::async, [&] {
        ShotOptions options;
        options.shots = 32;
        options.seed = 26;
        options.preferGpu = true;
        options.cancellation = &cancelled;
        entered.set_value();
        return runShots(circuit, options);
    });
    started.wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    cancelled.store(true, std::memory_order_relaxed);
    try {
        task.get();
        throw std::runtime_error("Long GPU run completed without cancellation");
    } catch (const SimulationCancelled&) {
        std::cout << "Long GPU-preferred run cancelled\n";
    }
    ShotOptions options;
    options.shots = 32;
    options.seed = 26;
    options.preferGpu = true;
    const auto restarted = runShots(fixture(20, 0, false), options);
    if (!restarted.usedGpu || restarted.counts.empty())
        throw std::runtime_error("GPU restart failed after cancellation");
    std::cout << "GPU restart passed\n";
}

void endurance(unsigned seconds) {
    if (seconds == 0 || seconds > 1800) throw std::invalid_argument("Duration must be 1–1800 seconds");
    const auto circuit = fixture(20, 0, false);
    ShotOptions options;
    options.shots = 32;
    options.seed = 26;
    options.preferGpu = true;
    options.maxExactOutcomes = 256;
    std::cout << "elapsed_s,runs_in_window,mean_ns,min_ns,max_ns,rss_kib,peak_rss_kib" << std::endl;
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::seconds(seconds);
    auto last = start;
    std::uint64_t total = 0, minimum = std::numeric_limits<std::uint64_t>::max(), maximum = 0;
    unsigned runs = 0;
    while (Clock::now() < deadline) {
        const auto begin = Clock::now();
        const auto result = runShots(circuit, options);
        const auto now = Clock::now();
        if (!result.usedGpu || result.counts.empty()) throw std::runtime_error("Endurance run lost GPU dispatch");
        const auto elapsed = static_cast<std::uint64_t>(nanos(now - begin));
        total += elapsed;
        minimum = std::min(minimum, elapsed);
        maximum = std::max(maximum, elapsed);
        ++runs;
        if (now - last >= std::chrono::seconds(30) || now >= deadline) {
            std::ifstream status("/proc/self/status");
            std::string line;
            long rss = -1, peak = -1;
            while (std::getline(status, line)) {
                if (line.rfind("VmRSS:", 0) == 0) rss = std::stol(line.substr(6));
                if (line.rfind("VmHWM:", 0) == 0) peak = std::stol(line.substr(6));
            }
            std::cout << std::chrono::duration<double>(now - start).count() << ',' << runs << ','
                      << total / runs << ',' << minimum << ',' << maximum << ',' << rss << ',' << peak << std::endl;
            last = now;
            runs = 0;
            total = maximum = 0;
            minimum = std::numeric_limits<std::uint64_t>::max();
        }
    }
}

void accuracy(unsigned width, unsigned depth, unsigned prefix, std::optional<std::size_t> batch) {
    if (width < 14 || width > 20 || prefix < 2 * width - 1 || prefix > depth || depth > 10'000)
        throw std::invalid_argument("Accuracy fixture dimensions out of range");
    auto circuit = fixture(width, depth, true);
    circuit.instructions.resize(prefix);
    ShotOptions options;
    options.seed = 704923 + width + depth;
    ShotProfile stages;
    options.profile = &stages;
    validateShotConfiguration(circuit, options);
    const auto start = Clock::now();
    const auto gpu = tryGpuStateVector(circuit, circuit.instructions.size(), options, batch);
    const auto elapsed = nanos(Clock::now() - start);
    if (!gpu) throw std::runtime_error("GPU did not dispatch");
    const auto cpu = simulateStateVector(circuit);
    const auto& a = gpu->amplitudes();
    const auto& b = cpu.amplitudes();
    StateVector::Amplitude overlap{};
    double norm = 0, referenceNorm = 0, tv = 0, error = 0;
    std::size_t nonfinite = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!std::isfinite(a[i].real()) || !std::isfinite(a[i].imag())) ++nonfinite;
        overlap += std::conj(b[i]) * a[i];
        norm += std::norm(a[i]);
        referenceNorm += std::norm(b[i]);
        tv += std::abs(std::norm(a[i]) - std::norm(b[i]));
    }
    const auto phase = std::abs(overlap) > 0 ? overlap / std::abs(overlap) : StateVector::Amplitude{1};
    for (std::size_t i = 0; i < a.size(); ++i)
        error = std::max(error, std::abs(a[i] - phase * b[i]));
    const auto fidelity = std::norm(overlap) / (norm * referenceNorm);
    std::cout << "width,gates,fixture_gates,batch,seed,fidelity,max_phase_aligned_amplitude_error,norm_error,tv,nonfinite,raw_norm,gpu_total_ns,dispatch_and_fences_ns,explicit_fence_ns,map_wait_ns,copy_ns,driver_timer_ns\n"
              << std::setprecision(17) << width << ',' << prefix << ',' << depth << ',' << (batch ? std::to_string(*batch) : "auto") << ',' << *options.seed << ',' << fidelity
              << ',' << error << ',' << std::abs(norm - 1) << ',' << tv / 2 << ',' << nonfinite << ',' << stages.rawGpuNorm << ',' << elapsed
              << ',' << stages.dispatch << ',' << stages.fenceWaitNs << ',' << stages.mapWait
              << ',' << stages.readback << ',';
    if (stages.gpuTimerValid) std::cout << stages.gpuTimeNs;
    std::cout << '\n';
    if (nonfinite || !std::isfinite(fidelity) || fidelity < 0.999999 || tv / 2 > 1e-4 ||
        error > 1e-4 || std::abs(norm - 1) > 1e-8)
        throw std::runtime_error("Full-width accuracy threshold exceeded");
}
}

#ifdef QUBITICA_GPU_TEST_FAULTS
void qualification(unsigned width, unsigned trials, unsigned shots, bool workgroups = false) {
    if (width < 14 || width > 20 || !trials || trials > 50 || !shots || shots > 65536)
        throw std::invalid_argument("Invalid qualification dimensions");
    const auto circuit = fixture(width, 0, false);
    const auto different = fixture(width, 71, true);
    ShotOptions options;
    options.preferGpu = true;
    options.seed = 26;
    options.shots = shots;
    options.maxExactOutcomes = 256;
    std::cout << "width,shots,trial,mode,elapsed_ns,egl_ns,shader_ns,upload_ns,map_ns,raw_norm,matched\n";
    const char* labels[]{"baseline", "reuse", "mapped", "combined"};
    const char* groupLabels[]{"group128", "group64", "group256"};
    const unsigned groupSizes[]{128, 64, 256};
    const unsigned modes = workgroups ? 3 : 4;
    // The first uncached execution is recorded separately from steady trials.
    std::optional<ShotResult> reference;
    for (unsigned trial = 0; trial < trials + 5; ++trial) {
        for (unsigned k = 0; k < modes; ++k) {
            const unsigned mode = (trial + k) % modes;
            options.gpuReuseResources = !workgroups && (mode & 1) != 0;
            options.gpuMappedSampling = !workgroups && (mode & 2) != 0;
            options.gpuWorkgroupSize = workgroups ? groupSizes[mode] : 128;
            ShotProfile profile;
            options.profile = &profile;
            const auto start = Clock::now();
            const auto result = runShots(circuit, options);
            const auto elapsed = nanos(Clock::now() - start);
            if (!result.usedGpu) throw std::runtime_error("GLES candidate did not dispatch");
            if (!reference) reference = result;
            if (reference->counts != result.counts ||
                reference->exactProbabilities != result.exactProbabilities)
                throw std::runtime_error("Candidate changed seeded outcomes or exact probabilities");
            std::cout << width << ',' << shots << ',' << static_cast<int>(trial) - 4 << ','
                      << (workgroups ? groupLabels[mode] : labels[mode]) << ',' << elapsed << ',' << profile.context << ','
                      << profile.shader << ',' << profile.allocationUpload << ',' << profile.mapWait
                      << ',' << std::setprecision(17) << profile.rawGpuNorm << ",true\n";
        }
    }

    options.profile = nullptr;
    options.gpuWorkgroupSize = 128;
    options.gpuReuseResources = false;
    options.gpuMappedSampling = false;
    const auto differentBaseline = runShots(different, options);
    if (!differentBaseline.usedGpu) throw std::runtime_error("Isolation fixture did not dispatch");
    options.gpuReuseResources = true;
    options.gpuMappedSampling = true;
    const auto changed = runShots(different, options);
    const auto repeated = runShots(circuit, options);
    if (!changed.usedGpu || !repeated.usedGpu || changed.counts != differentBaseline.counts ||
        repeated.counts != reference->counts)
        throw std::runtime_error("Reused resources leaked state across circuits");
    options.gpuTestFault = GpuTestFault::CancelReadback;
    bool cancelled = false;
    try {
        runShots(circuit, options);
    } catch (const SimulationCancelled&) {
        cancelled = true;
    }
    if (!cancelled) throw std::runtime_error("Mapped candidate ignored cancellation");
    options.gpuTestFault = GpuTestFault::InvalidNorm;
    const auto rejected = runShots(circuit, options);
    options.gpuWorkgroupSize = 128;
    options.gpuReuseResources = false;
    options.gpuMappedSampling = false;
    options.gpuTestFault = GpuTestFault::None;
    options.preferGpu = false;
    const auto cpu = runShots(circuit, options);
    if (rejected.usedGpu || rejected.counts != cpu.counts)
        throw std::runtime_error("Rejected candidate did not replay CPU seed");
    options.preferGpu = true;
    options.gpuReuseResources = true;
    options.gpuMappedSampling = true;
    const auto recovered = runShots(circuit, options);
    if (!recovered.usedGpu || recovered.counts != reference->counts)
        throw std::runtime_error("Reused GPU failed to recover");
    std::cerr << "Cross-circuit isolation, cancellation, seeded CPU fallback and GPU recovery passed\n";
}
#endif

int main(int argc, char** argv) {
    try {
        if ((argc == 4 || argc == 6) && std::string(argv[1]) == "accuracy") {
            const auto depth = std::stoul(argv[3]);
            accuracy(std::stoul(argv[2]), depth, argc == 6 ? std::stoul(argv[4]) : depth,
                     argc == 6 && std::string(argv[5]) != "auto"
                         ? std::optional<std::size_t>(std::stoul(argv[5])) : std::nullopt);
        }
#ifdef QUBITICA_GPU_TEST_FAULTS
        else if (argc == 5 && std::string(argv[1]) == "workgroups")
            qualification(std::stoul(argv[2]), std::stoul(argv[3]), std::stoul(argv[4]), true);
        else if (argc == 5 && std::string(argv[1]) == "qualification")
            qualification(std::stoul(argv[2]), std::stoul(argv[3]), std::stoul(argv[4]));
        else if (argc == 2 && std::string(argv[1]) == "faults")
            checkFailures();
#endif
        else if (argc == 2 && std::string(argv[1]) == "cancel")
            cancelGpuRun();
        else if (argc == 3 && std::string(argv[1]) == "endurance")
            endurance(std::stoul(argv[2]));
        else if (argc == 8 && (std::string(argv[1]) == "profile" || std::string(argv[1]) == "split-profile"))
            profile(std::stoul(argv[2]), std::stoul(argv[3]), std::stoul(argv[4]),
                    std::stoul(argv[5]), std::stoi(argv[6]) != 0, std::stoi(argv[7]) != 0,
                    std::string(argv[1]) == "split-profile");
        else return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
