#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace qubitica {

struct ShotProfile {
    std::uint64_t translation{}, context{}, shader{}, bufferSetup{}, allocationUpload{};
    std::uint64_t dispatch{}, mapWait{}, readback{}, normalize{};
    std::uint64_t outputMapping{}, probabilityTotal{}, drawAllocation{}, rng{}, sort{}, scanHistogram{};
    std::uint64_t gpuBufferBytes{}, ssboLimitBytes{};
    std::uint64_t gpuTimeNs{};
    std::uint64_t computeDispatches{};
    std::uint64_t sharedGpuBatches{}, sharedGpuUpload{}, sharedGpuReadback{};
    std::uint64_t sharedGpuSetup{}, sharedGpuFence{}, sharedGpuDispatch{}, sharedGpuTime{};
    bool sharedGpuTimerValid{};
    bool gpuTimerValid{};
    double rawGpuNorm{};
    std::uint64_t fenceWaitNs{};
    std::uint64_t preMapFenceNs{};
};

class ProfileClock {
public:
    explicit ProfileClock(bool enabled) : enabled_(enabled) { if (enabled_) start_ = Clock::now(); }
    void mark(std::uint64_t& result) {
        if (!enabled_) return;
        const auto now = Clock::now();
        result = std::chrono::duration_cast<std::chrono::nanoseconds>(now - start_).count();
        start_ = now;
    }
    void add(std::uint64_t& result) {
        std::uint64_t elapsed = 0;
        mark(elapsed);
        result += elapsed;
    }
private:
    using Clock = std::chrono::steady_clock;
    bool enabled_;
    Clock::time_point start_{};
};

} // namespace qubitica
