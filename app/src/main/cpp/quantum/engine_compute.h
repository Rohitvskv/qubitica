#pragma once
#include <array>
#include <cstdint>
#include <complex>
#include <memory>
#include <vector>

namespace qubitica {

struct ShotOptions;
struct ShotResult;
struct GpuSession;
struct VulkanEngineSession;
using EngineDispatch = std::array<std::uint32_t, 6>;

bool dispatchGlesEngine(std::vector<std::uint32_t>& words, const std::vector<EngineDispatch>& commands,
                        const ShotOptions& options, std::shared_ptr<GpuSession>& session);
bool dispatchVulkanEngine(std::vector<std::uint32_t>& words, const std::vector<EngineDispatch>& commands,
                          const ShotOptions& options, std::shared_ptr<VulkanEngineSession>& runSession);

class EngineCompute {
public:
    EngineCompute(const ShotOptions& options, ShotResult& result) : options_(options), result_(result) {}
    bool enabled() const;
    bool dispatch(std::vector<std::uint32_t>& words, const std::vector<EngineDispatch>& commands) const;
    static void appendComplex(std::vector<std::uint32_t>& words, std::complex<double> value);
    static std::complex<double> readComplex(const std::vector<std::uint32_t>& words, std::size_t index);
    bool transformTensor(std::vector<std::complex<double>>& entries,
                         const std::vector<std::complex<double>>& matrix,
                         std::size_t dimension, std::size_t right) const;
    // Only the current simulation owns this storage, including across GPU fallbacks.
    std::vector<std::uint32_t>& packingBuffer() const {
        packed_.clear();
        return packed_;
    }
    void recordSuccess() const;
    bool rejectBatch(const char* reason) const;
private:
    const ShotOptions& options_;
    ShotResult& result_;
    mutable std::vector<std::uint32_t> packed_;
    mutable std::shared_ptr<GpuSession> glesSession_;
    mutable std::shared_ptr<VulkanEngineSession> vulkanSession_;
};

} // namespace qubitica
