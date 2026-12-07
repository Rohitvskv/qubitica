#pragma once

#include "backend.h"
#include "density_matrix.h"
#include "mps.h"
#include "noise_model.h"
#include "state_vector.h"
#include "shot_profile.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <cstdint>
#include <stdexcept>
#include <limits>
#include <map>
#include <string>

namespace qubitica {

class SimulationCancelled : public std::runtime_error {
public:
    SimulationCancelled() : std::runtime_error("Simulation cancelled") {}
};

#ifdef QUBITICA_GPU_TEST_FAULTS
enum class VulkanTestFault { None, Allocation, Submit, InvalidNorm, CancelReadback, DeviceLost, Timeout };
enum class GpuTestFault { None, Context, Shader, Buffer, Fence, Map, InvalidNorm, CancelReadback, ContextLost };
#endif

class SimulationPause {
public:
    void setPaused(bool pause) {
        {
            std::lock_guard lock(mutex_);
            paused_.store(pause, std::memory_order_relaxed);
        }
        if (!pause) wake_.notify_all();
    }

    void wait() {
        if (!paused_.load(std::memory_order_relaxed)) return;
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return !paused_.load(std::memory_order_relaxed); });
    }

private:
    std::atomic_bool paused_{false};
    std::mutex mutex_;
    std::condition_variable wake_;
};

struct ShotOptions {
    std::size_t shots = 1024;
    std::optional<std::uint64_t> seed{};
    // Defaults to the selected backend's own limit.
    std::size_t qubitLimit = std::numeric_limits<std::size_t>::max();
    // Maximum number of nonzero outcomes returned in an exact distribution.
    // Zero disables exact probabilities.
    std::size_t maxExactOutcomes = 4096;
    NoiseModel noise{};
    SimulationBackend backend = SimulationBackend::StateVector;
    MpsOptions mps{};
    const std::atomic_bool* cancellation = nullptr;
    // Opt-in host tuning. Parallel kernels use at most four workers, including the caller.
    unsigned stateVectorThreads = 1;
    std::size_t stateVectorParallelMinQubits = 18;
    bool fuseIdealGatePairs = false;
    bool preferGpu = false;
    bool preferVulkan = false;
    bool captureTerminalState = false;
    // Bounded GPU density batches. One preserves the single-operation transfer pattern.
    unsigned densityGpuBatchSize = 16;
    ShotProfile* profile = nullptr;
    std::string* gpuFailureReason = nullptr;
    // Negative values represent preparation stages. Nonnegative values count completed shots.
    std::atomic_int* progress = nullptr;
    SimulationPause* pause = nullptr;

    void reportProgress(int value) const {
        if (progress) progress->store(value, std::memory_order_relaxed);
    }
#ifdef QUBITICA_GPU_TEST_FAULTS
    GpuTestFault gpuTestFault = GpuTestFault::None;
    bool gpuSeparateMapWait = false;
    VulkanTestFault vulkanTestFault = VulkanTestFault::None;
    bool gpuReuseResources = false;
    bool gpuMappedSampling = false;
    unsigned gpuWorkgroupSize = 128;
#endif
    void checkCancellation() const {
        if (pause) pause->wait();
        if (cancellation && cancellation->load(std::memory_order_relaxed)) throw SimulationCancelled{};
    }
};

struct StabilizerStatistics {
    std::size_t tableauBytes = 0;
    std::size_t randomMeasurements = 0;
    std::size_t deterministicMeasurements = 0;
};

struct ShotResult {
    std::uint64_t seed;
    // Bit zero is the rightmost character. With explicit measurements this
    // is the final classical register. Otherwise it is the sampled qubit register.
    std::map<std::string, std::size_t> counts;
    // Available for supported terminal circuits when the complete distribution fits.
    std::optional<std::map<std::string, double>> exactProbabilities;
    // For MPS runs: maximum bond size and mean cumulative discarded weight per shot.
    std::optional<MpsStatistics> mpsStatistics{};
    std::optional<StabilizerStatistics> stabilizerStatistics{};
    std::size_t peakMpsBytes = 0;
    bool usedGpu = false;
    bool usedVulkan = false;
    std::variant<std::monostate, StateVector, DensityMatrix> terminalState{};
};

void validateShotConfiguration(const Circuit& circuit, const ShotOptions& options);
ShotResult runShots(const Circuit& circuit, const ShotOptions& options = {});

} // namespace qubitica
