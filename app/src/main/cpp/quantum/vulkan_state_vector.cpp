#include "engine_compute.h"
#include <cstring>
#include <cstdlib>
#include "quantum/vulkan_state_vector.h"
#include "quantum/shot_engine.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <complex>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace qubitica {
namespace {
using Clock = std::chrono::steady_clock;
using Amplitudes = std::vector<StateVector::Amplitude>;
using Operation = std::array<uint32_t, 6>;
constexpr unsigned batchSize = 128;
constexpr unsigned localSize = 128;
constexpr uint32_t coefficientsPerGate = 16;

void require(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + ": " + std::to_string(result));
}

struct ComputeDevice {
    VkPhysicalDevice device;
    uint32_t family;
    uint32_t timestampBits;
    VkPhysicalDeviceProperties properties;
};

std::optional<ComputeDevice> chooseDevice(VkInstance instance, uint32_t amplitudeCount) {
    uint32_t count = 0;
    require(vkEnumeratePhysicalDevices(instance, &count, nullptr), "enumerate device count");
    if (!count) return std::nullopt;
    std::vector<VkPhysicalDevice> devices(count);
    require(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "enumerate devices");
    devices.resize(count);
    const VkDeviceSize bytes = (amplitudeCount + batchSize * coefficientsPerGate) * 2 * sizeof(float);
    for (auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        const auto& limits = properties.limits;
        if (properties.apiVersion < VK_API_VERSION_1_0 || limits.maxStorageBufferRange < bytes ||
            limits.maxPushConstantsSize < sizeof(Operation) || limits.maxComputeWorkGroupInvocations < localSize ||
            limits.maxComputeWorkGroupSize[0] < localSize ||
            limits.maxComputeWorkGroupCount[0] < (amplitudeCount / 2 + localSize - 1) / localSize)
            continue;
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(device, &memory);
        bool coherent = false;
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            const auto& type = memory.memoryTypes[i];
            coherent |= (type.propertyFlags & flags) == flags && memory.memoryHeaps[type.heapIndex].size >= bytes;
        }
        if (!coherent) continue;
        uint32_t familiesCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &familiesCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familiesCount);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &familiesCount, families.data());
        for (uint32_t i = 0; i < familiesCount; ++i) {
            if (families[i].queueCount && (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT))
                return ComputeDevice{device, i, families[i].timestampValidBits, properties};
        }
    }
    return std::nullopt;
}
struct Vulkan {
    VkInstance instance = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineCache cache = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkCommandPool commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkQueryPool timestamps = VK_NULL_HANDLE;
    uint32_t timestampBits = 0;
    double timestampPeriod = 0;
    float* weights = nullptr;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkDeviceSize allocation = 0;
    bool inFlight = false;
    bool runScoped = false;
    bool retainedUntilExit = false;

    bool retired() {
        if (!inFlight) return true;
        const auto status = vkGetFenceStatus(device, fence);
        if (status == VK_SUCCESS || status == VK_ERROR_DEVICE_LOST) inFlight = false;
        return !inFlight;
    }

    ~Vulkan() {
        if (device) {
            if (runScoped && inFlight) return;
            // A hung command stays owned by the driver until process teardown.
            if (!retired()) return;
            if (weights) vkUnmapMemory(device, memory);
            vkDestroyFence(device, fence, nullptr);
            vkDestroyQueryPool(device, timestamps, nullptr);
            vkDestroyCommandPool(device, commands, nullptr);
            vkDestroyPipeline(device, pipeline, nullptr);
            vkDestroyPipelineCache(device, cache, nullptr);
            vkDestroyShaderModule(device, module, nullptr);
            vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
            vkDestroyDescriptorPool(device, pool, nullptr);
            vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
            vkDestroyBuffer(device, buffer, nullptr);
            vkFreeMemory(device, memory, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void open(uint32_t count, bool engineKernel = false) {
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        application.pApplicationName = "Qubitica";
        application.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instanceInfo.pApplicationInfo = &application;
#ifdef QUBITICA_VULKAN_VALIDATION
        const char* validation = "VK_LAYER_KHRONOS_validation";
        uint32_t layerCount = 0;
        if (vkEnumerateInstanceLayerProperties(&layerCount, nullptr) == VK_SUCCESS && layerCount > 0) {
            std::vector<VkLayerProperties> layers(layerCount);
            if (vkEnumerateInstanceLayerProperties(&layerCount, layers.data()) == VK_SUCCESS &&
                std::any_of(layers.begin(), layers.end(), [validation](const auto& layer) {
                    return std::strcmp(layer.layerName, validation) == 0;
                })) {
                instanceInfo.enabledLayerCount = 1;
                instanceInfo.ppEnabledLayerNames = &validation;
            }
        }
#endif
        require(vkCreateInstance(&instanceInfo, nullptr, &instance), "instance");
        const auto selected = chooseDevice(instance, count);
        if (!selected) throw std::runtime_error("No compatible Vulkan compute queue and memory type");
        const auto physical = selected->device;
        // The emulator transport can shut down before static C++ destructors.
        runScoped = selected->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ||
                    std::strstr(selected->properties.deviceName, "SwiftShader") != nullptr ||
                    std::strstr(selected->properties.deviceName, "GFXStream") != nullptr ||
                    std::strstr(selected->properties.deviceName, "Goldfish") != nullptr;
        timestampBits = selected->timestampBits;
        timestampPeriod = selected->properties.limits.timestampPeriod;
        const auto familyIndex = selected->family;
        const float priority = 1;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = familyIndex;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        require(vkCreateDevice(physical, &deviceInfo, nullptr, &device), "logical device");
        vkGetDeviceQueue(device, familyIndex, 0, &queue);

        const VkDeviceSize bytes = (count + batchSize * coefficientsPerGate) * 2 * sizeof(float);
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = bytes;
        bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        require(vkCreateBuffer(device, &bufferInfo, nullptr, &buffer), "storage buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        allocation = requirements.size;
        VkPhysicalDeviceMemoryProperties props{};
        vkGetPhysicalDeviceMemoryProperties(physical, &props);
        const auto memoryFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        uint32_t type = 0;
        while (type < props.memoryTypeCount && (!(requirements.memoryTypeBits & (1u << type)) ||
            (props.memoryTypes[type].propertyFlags & memoryFlags) != memoryFlags)) ++type;
        if (type == props.memoryTypeCount) throw std::runtime_error("No coherent host-visible storage memory");
        VkMemoryAllocateInfo allocationInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocationInfo.allocationSize = allocation;
        allocationInfo.memoryTypeIndex = type;
        require(vkAllocateMemory(device, &allocationInfo, nullptr, &memory), "storage allocation");
        require(vkBindBufferMemory(device, buffer, memory, 0), "bind storage");
        void* mapped = nullptr;
        require(vkMapMemory(device, memory, 0, bytes, 0, &mapped), "map storage");
        weights = static_cast<float*>(mapped);

        VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo setLayoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        setLayoutInfo.bindingCount = 1;
        setLayoutInfo.pBindings = &binding;
        require(vkCreateDescriptorSetLayout(device, &setLayoutInfo, nullptr, &setLayout), "descriptor layout");
        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        require(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "descriptor pool");
        VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setInfo.descriptorPool = pool;
        setInfo.descriptorSetCount = 1;
        setInfo.pSetLayouts = &setLayout;

        require(vkAllocateDescriptorSets(device, &setInfo, &set), "descriptor set");
        VkDescriptorBufferInfo storage{buffer, 0, bytes};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &storage;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Operation)};
        VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipelineLayoutInfo.setLayoutCount = 1;
        pipelineLayoutInfo.pSetLayouts = &setLayout;
        pipelineLayoutInfo.pushConstantRangeCount = 1;
        pipelineLayoutInfo.pPushConstantRanges = &range;
        require(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout), "pipeline layout");
        static constexpr uint32_t spirv[]{
#include "vulkan_state_spirv.inc"
        };
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        static constexpr uint32_t engineSpirv[]{
#include "vulkan_engine_spirv.inc"
        };
        moduleInfo.codeSize = engineKernel ? sizeof(engineSpirv) : sizeof(spirv);
        moduleInfo.pCode = engineKernel ? engineSpirv : spirv;
        require(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "shader module");
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module = module;
        pipelineInfo.stage.pName = "main";
        pipelineInfo.layout = pipelineLayout;
        VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        require(vkCreatePipelineCache(device, &cacheInfo, nullptr, &cache), "pipeline cache");
        require(vkCreateComputePipelines(device, cache, 1, &pipelineInfo, nullptr, &pipeline), "pipeline");

        VkCommandPoolCreateInfo commandPoolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        commandPoolInfo.queueFamilyIndex = familyIndex;
        require(vkCreateCommandPool(device, &commandPoolInfo, nullptr, &commands), "command pool");
        VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commandInfo.commandPool = commands;
        commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commandInfo.commandBufferCount = 1;
        require(vkAllocateCommandBuffers(device, &commandInfo, &command), "command buffer");
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        require(vkCreateFence(device, &fenceInfo, nullptr, &fence), "submission fence");
    }

    void execute(const std::vector<Operation>& gates, std::size_t first, std::size_t end,
                 const ShotOptions& options) {
        auto* profile = options.profile;
        ProfileClock stage(profile != nullptr);
        require(vkResetCommandPool(device, commands, 0), "reset command pool");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        require(vkBeginCommandBuffer(command, &begin), "begin command buffer");
        if (profile && !timestamps && timestampBits && timestampPeriod > 0) {
            VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            info.queryCount = 2;
            if (vkCreateQueryPool(device, &info, nullptr, &timestamps) != VK_SUCCESS)
                timestamps = VK_NULL_HANDLE;
        }
        const bool timing = profile && timestamps;
        if (timing) {
            vkCmdResetQueryPool(command, timestamps, 0, 2);
            vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps, 0);
        }
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, nullptr);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        for (auto i = first; i < end; ++i) {
            const auto& gate = gates[i];
            vkCmdPushConstants(command, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Operation), gate.data());
            vkCmdDispatch(command, (gate[4] + localSize - 1) / localSize, 1, 1);
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 0, 1, &barrier, 0, nullptr, 0, nullptr);
        }
        barrier.dstAccessMask |= VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &barrier, 0, nullptr, 0, nullptr);
        if (timing) vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps, 1);
        require(vkEndCommandBuffer(command), "record dispatch");
        if (profile) {
            std::uint64_t recorded = 0;
            stage.mark(recorded);
            profile->dispatch += recorded;
            profile->computeDispatches += end - first;
        }
        require(vkResetFences(device, 1, &fence), "reset fence");
        options.checkCancellation();
        VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submission.commandBufferCount = 1;
        submission.pCommandBuffers = &command;
#ifdef QUBITICA_GPU_TEST_FAULTS
        if (options.vulkanTestFault == VulkanTestFault::Submit) throw std::runtime_error("Injected submit failure");
        if (options.vulkanTestFault == VulkanTestFault::DeviceLost) require(VK_ERROR_DEVICE_LOST, "injected device loss");
#endif
        require(vkQueueSubmit(queue, 1, &submission, fence), "dispatch");
        inFlight = true;
#ifdef QUBITICA_GPU_TEST_FAULTS
        if (options.vulkanTestFault == VulkanTestFault::Timeout) require(VK_TIMEOUT, "injected fence timeout");
#endif
        const auto wait = vkWaitForFences(device, 1, &fence, VK_TRUE, 5000000000ull);
        if (wait == VK_SUCCESS || wait == VK_ERROR_DEVICE_LOST) inFlight = false;
        require(wait, "dispatch fence");
        if (profile) {
            std::uint64_t waited = 0;
            stage.mark(waited);
            profile->fenceWaitNs += waited;
        }
        if (timing) {
            std::array<uint64_t, 2> ticks{};
            if (vkGetQueryPoolResults(device, timestamps, 0, 2, sizeof(ticks), ticks.data(), sizeof(uint64_t),
                                      VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                const auto mask = timestampBits >= 64 ? UINT64_MAX : (uint64_t{1} << timestampBits) - 1;
                profile->gpuTimeNs += static_cast<uint64_t>(((ticks[1] - ticks[0]) & mask) * timestampPeriod);
            } else {
                profile->gpuTimerValid = false;
            }
        } else if (profile) {
            profile->gpuTimerValid = false;
        }
        options.checkCancellation();
    }
};

std::mutex sessionLock;
std::unique_ptr<Vulkan> session;
std::unique_ptr<Vulkan> quarantined;
uint32_t sessionCount = 0;

} // namespace

struct VulkanEngineSession : Vulkan {
    std::size_t capacity = 0;
};

class VulkanStateVector {
public:
    static std::optional<StateVector> run(const Circuit& circuit, std::size_t prefix, const ShotOptions& options) {
        using Kernel = StateVector::PreparedGate::Kernel;
        if (circuit.qubits < 2 || circuit.qubits > 20 || prefix == 0 || prefix > circuit.instructions.size())
            return std::nullopt;
        const uint32_t count = 1u << circuit.qubits;
        std::vector<Operation> gates;
        std::vector<std::array<StateVector::Amplitude, 16>> matrices;
        gates.reserve(prefix);
        matrices.reserve(prefix);
        for (std::size_t i = 0; i < prefix; ++i) {
            options.checkCancellation();
            const auto* gate = std::get_if<GateOperation>(&circuit.instructions[i].operation);
            if (!gate || circuit.instructions[i].condition) return std::nullopt;
            auto prepared = StateVector::prepare(*gate, circuit.qubits);
            if (prepared.kernel == Kernel::Complex) return std::nullopt;
            if (prepared.kernel == Kernel::Identity) continue;
            constexpr unsigned maxFusedGates = 8;
            unsigned fusedGates = 1;
            for (; fusedGates < maxFusedGates && i + 1 < prefix; ++fusedGates) {
                const auto& following = circuit.instructions[i + 1];
                const auto* next = std::get_if<GateOperation>(&following.operation);
                if (!next || following.condition) break;
                const auto second = StateVector::prepare(*next, circuit.qubits);
                auto pair = StateVector::fusePair(prepared, second);
                if (!pair) break;
                prepared = std::move(*pair);
                ++i;
            }
            uint32_t specialization = 0;
            switch (fusedGates > 1 ? Gate::I : gate->gate) {
                case Gate::X: case Gate::CX: specialization = 1; break;
                case Gate::H: case Gate::CH: case Gate::CCH: specialization = 2; break;
                case Gate::T: case Gate::CT: specialization = 3; break;
                case Gate::Z: case Gate::CZ: case Gate::CCZ: case Gate::MCZ: specialization = 4; break;
                case Gate::S: case Gate::CS: specialization = 5; break;
                default: break;
            }
            gates.push_back({static_cast<uint32_t>(prepared.target), static_cast<uint32_t>(prepared.other),
                             static_cast<uint32_t>(prepared.controls),
                             count + (static_cast<uint32_t>(gates.size()) % batchSize) * coefficientsPerGate,
                             count / (prepared.other ? 4u : 2u), specialization});
            matrices.push_back(prepared.matrix);
        }
        if (gates.empty()) return std::nullopt;

        std::unique_lock<std::mutex> lock(sessionLock, std::try_to_lock);
        if (!lock) return std::nullopt;
        struct Cleanup {
            ~Cleanup() {
                if (session && session->runScoped && !session->retainedUntilExit && session->retired())
                    session.reset();
            }
        } cleanup;
        if (quarantined) {
            if (!quarantined->retired()) return std::nullopt;
            quarantined.reset();
        }
        try {
#ifdef QUBITICA_GPU_TEST_FAULTS
            if (options.vulkanTestFault == VulkanTestFault::Allocation) throw std::bad_alloc{};
#endif
            const bool resize = session && (session->retainedUntilExit ? sessionCount < count : sessionCount != count);
            if (!session || resize) {
                session.reset();
                auto next = std::make_unique<Vulkan>();
                next->open(count);
                if (next->runScoped) {
                    // Register after Vulkan initialization so this runs before driver teardown.
                    static const bool cleanupRegistered = std::atexit([] {
                        std::scoped_lock lock(sessionLock);
                        if (session && session->retired()) session.reset();
                        if (quarantined && quarantined->retired()) quarantined.reset();
                    }) == 0;
                    next->retainedUntilExit = cleanupRegistered;
                }
                options.checkCancellation();
                session = std::move(next);
                sessionCount = count;
            }
            auto& gpu = *session;
            if (options.profile) options.profile->gpuTimerValid = true;
            std::fill_n(gpu.weights, 2 * count, 0.0f);
            gpu.weights[0] = 1;
            for (std::size_t first = 0; first < gates.size(); first += batchSize) {
                options.checkCancellation();
                const auto end = std::min(first + batchSize, gates.size());
                for (auto i = first; i < end; ++i) {
                    auto* destination = gpu.weights + 2 * gates[i][3];
                    for (const auto& value : matrices[i]) {
                        *destination++ = static_cast<float>(value.real());
                        *destination++ = static_cast<float>(value.imag());
                    }
                }
                gpu.execute(gates, first, end, options);
            }
            ProfileClock readback(options.profile != nullptr);
            std::vector<StateVector::Amplitude> amplitudes(count);
            double norm = 0;
            for (uint32_t i = 0; i < count; ++i) {
                if ((i & 16383u) == 0) options.checkCancellation();
                amplitudes[i] = {gpu.weights[2 * i], gpu.weights[2 * i + 1]};
                norm += std::norm(amplitudes[i]);
            }
#ifdef QUBITICA_GPU_TEST_FAULTS
            if (options.vulkanTestFault == VulkanTestFault::InvalidNorm)
                norm = std::numeric_limits<double>::quiet_NaN();
            if (options.vulkanTestFault == VulkanTestFault::CancelReadback) throw SimulationCancelled{};
#endif
            if (options.profile) {
                readback.mark(options.profile->readback);
                options.profile->rawGpuNorm = norm;
                options.profile->gpuBufferBytes = gpu.allocation;
            }
            if (!(std::abs(norm - 1) < 1e-3)) {
                session.reset();
                return std::nullopt;
            }
            const auto scale = 1 / std::sqrt(norm);
            for (auto& amplitude : amplitudes) amplitude *= scale;
            if (options.profile) readback.mark(options.profile->normalize);
            options.checkCancellation();
            return StateVector::fromAmplitudes(circuit.qubits, std::move(amplitudes));
        } catch (const SimulationCancelled&) {
            throw;
        } catch (const std::runtime_error& error) {
            if (options.gpuFailureReason) *options.gpuFailureReason = std::string("Vulkan failed during ") + error.what();
            if (session && !session->retired()) quarantined = std::move(session);
            else session.reset();
            options.checkCancellation();
            return std::nullopt;
        } catch (const std::bad_alloc&) {
            session.reset();
            return std::nullopt;
        }
    }
};

std::optional<StateVector> tryVulkanStateVector(const Circuit& circuit, std::size_t prefix,
                                              const ShotOptions& options) {
    return VulkanStateVector::run(circuit, prefix, options);
}

std::string vulkanCapabilityStatus() {
    VkInstance instance = VK_NULL_HANDLE;
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "Qubitica";
    application.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &application;
    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS)
        return "Vulkan loader or instance unavailable";
    struct InstanceGuard {
        VkInstance value;
        ~InstanceGuard() { vkDestroyInstance(value, nullptr); }
    } guard{instance};
    const auto selected = chooseDevice(instance, 8);
    if (!selected) return "No compatible Vulkan compute queue and memory type";
    return std::string("Vulkan compute available · ") + selected->properties.deviceName;
}

bool dispatchVulkanEngine(std::vector<std::uint32_t>& words, const std::vector<EngineDispatch>& commands,
                          const ShotOptions& options, std::shared_ptr<VulkanEngineSession>& runSession) {
    constexpr std::size_t capacity = 2 * (1u << 20) + 1024;
    constexpr std::size_t minimumCapacity = 1024;
    static std::mutex lock;
    static std::shared_ptr<VulkanEngineSession> cached;
    static std::shared_ptr<VulkanEngineSession> pending;
    std::unique_lock<std::mutex> owned(lock, std::try_to_lock);
    if (!owned || words.size() > capacity) return false;
    if (pending) {
        if (!pending->retired()) return false;
        pending.reset();
    }
    auto* owner = runSession ? &runSession : &cached;
    if (*owner && !(*owner)->retired()) return false;
    try {
        options.checkCancellation();
        auto* profile = options.profile;
        ProfileClock profileClock(profile != nullptr);
        if (!*owner || (*owner)->capacity < words.size()) {
            auto required = minimumCapacity;
            while (required < words.size()) required *= 2;
            required = std::min(required, capacity);
            owner->reset();
            auto next = std::make_shared<VulkanEngineSession>();
            next->open(static_cast<uint32_t>((required + 1) / 2), true);
            next->capacity = required;
            if (next->runScoped) {
                // Keep one shared engine workspace. Each dispatch replaces all input words
                // before it submits commands, including when the caller changes engine.
                static const bool cleanupRegistered = std::atexit([] {
                    std::scoped_lock owned(lock);
                    if (cached && cached->retired()) cached.reset();
                    if (pending && pending->retired()) pending.reset();
                }) == 0;
                next->retainedUntilExit = cleanupRegistered;
            }
            owner = next->runScoped && !next->retainedUntilExit ? &runSession : &cached;
            *owner = std::move(next);
        }
        const auto& compute = *owner;
        if (profile) profileClock.add(profile->sharedGpuSetup);
        std::memcpy(compute->weights, words.data(), words.size() * sizeof(words[0]));
        if (profile) profileClock.add(profile->sharedGpuUpload);
        ShotProfile batch;
        ShotOptions execution;
        execution.profile = profile ? &batch : nullptr;
        batch.gpuTimerValid = profile != nullptr;
        execution.cancellation = options.cancellation;
        execution.pause = options.pause;
#ifdef QUBITICA_GPU_TEST_FAULTS
        execution.vulkanTestFault = options.vulkanTestFault;
#endif
        compute->execute(commands, 0, commands.size(), execution);
        ProfileClock readbackClock(profile != nullptr);
        std::memcpy(words.data(), compute->weights, words.size() * sizeof(words[0]));
        if (profile) {
            readbackClock.add(profile->sharedGpuReadback);
            profile->sharedGpuTimerValid = (!profile->sharedGpuBatches || profile->sharedGpuTimerValid) &&
                                           batch.gpuTimerValid;
            ++profile->sharedGpuBatches;
            profile->sharedGpuDispatch += batch.dispatch;
            profile->sharedGpuFence += batch.fenceWaitNs;
            profile->sharedGpuTime += batch.gpuTimeNs;
            profile->computeDispatches += batch.computeDispatches;
            profile->gpuBufferBytes = compute->allocation;
        }
        return true;
    } catch (const SimulationCancelled&) {
        throw;
    } catch (const std::exception& error) {
        if (options.gpuFailureReason) *options.gpuFailureReason = std::string("Vulkan failed during ") + error.what();
        if (*owner && (*owner)->retired()) owner->reset();
        else if (*owner) pending = std::move(*owner);
        options.checkCancellation();
        return false;
    }
}

} // namespace qubitica