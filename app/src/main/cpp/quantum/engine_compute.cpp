#include "engine_compute.h"
#include "shot_engine.h"
#include <cstring>
#include <cmath>

namespace qubitica {

bool EngineCompute::enabled() const {
#ifdef QUBITICA_ANDROID_VULKAN
    if (options_.preferVulkan) return true;
#endif
#ifdef QUBITICA_ANDROID_ACCELERATION
    if (options_.preferGpu && !options_.preferVulkan) return true;
#endif
    return false;
}

bool EngineCompute::rejectBatch(const char* reason) const {
    if (options_.gpuFailureReason && options_.gpuFailureReason->empty())
        *options_.gpuFailureReason = reason;
    return false;
}

bool EngineCompute::dispatch(std::vector<std::uint32_t>& words,
                             const std::vector<EngineDispatch>& commands) const {
    if (words.empty() || words.size() > 2 * (1u << 20) + 1024 || commands.empty())
        return rejectBatch("A compute batch exceeded the supported GPU buffer limits.");
#ifdef QUBITICA_ANDROID_VULKAN
    if (options_.preferVulkan) {
        const bool completed = dispatchVulkanEngine(words, commands, options_, vulkanSession_);
        return completed || rejectBatch("A Vulkan compute batch could not complete.");
    }
#endif
#ifdef QUBITICA_ANDROID_ACCELERATION
    if (options_.preferGpu && !options_.preferVulkan) {
        const bool completed = dispatchGlesEngine(words, commands, options_, glesSession_);
        return completed || rejectBatch("An OpenGL ES compute batch could not complete.");
    }
#endif
    return false;
}

void EngineCompute::recordSuccess() const {
    result_.usedGpu = true;
    result_.usedVulkan = options_.preferVulkan;
}

void EngineCompute::appendComplex(std::vector<std::uint32_t>& words, std::complex<double> value) {
    const std::array<float, 2> components{static_cast<float>(value.real()), static_cast<float>(value.imag())};
    std::array<std::uint32_t, 2> packed{};
    static_assert(sizeof(packed) == sizeof(components));
    std::memcpy(packed.data(), components.data(), sizeof(packed));
    words.insert(words.end(), packed.begin(), packed.end());
}

std::complex<double> EngineCompute::readComplex(const std::vector<std::uint32_t>& words, std::size_t index) {
    std::array<float, 2> components{};
    std::memcpy(components.data(), words.data() + 2 * index, sizeof(components));
    return {components[0], components[1]};
}

bool EngineCompute::transformTensor(std::vector<std::complex<double>>& entries,
                                    const std::vector<std::complex<double>>& matrix,
                                    std::size_t dimension, std::size_t right) const {
    if (!enabled()) return false;
    if (entries.size() > (1u << 18))
        return rejectBatch("An MPS tensor exceeded the supported GPU buffer limits.");
    const auto count = static_cast<std::uint32_t>(entries.size());
    auto& words = packingBuffer();
    words.reserve(4 * count + 2 * matrix.size());
    for (const auto value : entries) appendComplex(words, value);
    words.resize(4 * count);
    for (const auto value : matrix) appendComplex(words, value);
    if (!dispatch(words, {{0, static_cast<uint32_t>(dimension), static_cast<uint32_t>(right),
                           count, count, 2 * count}})) return false;
    double inputNorm = 0;
    double outputNorm = 0;
    for (std::size_t i = 0; i < count; ++i) {
        inputNorm += std::norm(entries[i]);
        outputNorm += std::norm(readComplex(words, count + i));
    }
    if (!(std::abs(inputNorm - outputNorm) <= 2e-5 * inputNorm))
        return rejectBatch("The GPU tensor did not preserve its norm.");
    for (std::size_t i = 0; i < count; ++i) entries[i] = readComplex(words, count + i);
    recordSuccess();
    return true;
}

} // namespace qubitica