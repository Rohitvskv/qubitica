#pragma once
#include "shot_engine.h"
#include <functional>

namespace qubitica {
using MappedGpuConsumer = std::function<void(const float*, std::size_t, double)>;
bool visitMappedGpuState(const Circuit& circuit, std::size_t prefix, const ShotOptions& options,
                         const MappedGpuConsumer& consume);
std::optional<StateVector> tryGpuStateVector(const Circuit& circuit, std::size_t prefix,
                                             const ShotOptions& options,
                                             std::optional<std::size_t> diagnosticBatch = std::nullopt);
}

