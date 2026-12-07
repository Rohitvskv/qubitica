#pragma once

#include "quantum/shot_engine.h"

namespace qubitica {

std::optional<StateVector> tryVulkanStateVector(const Circuit& circuit, std::size_t prefix,
                                              const ShotOptions& options);
std::string vulkanCapabilityStatus();

} // namespace qubitica
