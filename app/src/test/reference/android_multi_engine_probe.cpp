#include "quantum/shot_engine.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string_view>

using namespace qubitica;

int main(int argc, char** argv) {
    bool allowGlesFallback = false;
    bool allowVulkanFallback = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "allow-gles-fallback" || flag == "allow-fallback") allowGlesFallback = true;
        if (flag == "allow-vulkan-fallback" || flag == "allow-fallback") allowVulkanFallback = true;
        if (flag != "allow-gles-fallback" && flag != "allow-vulkan-fallback" && flag != "allow-fallback") {
            std::cerr << "Unknown fallback option" << std::endl;
            return 64;
        }
    }
    bool allPassed = true;
    const struct { SimulationBackend id; const char* name; unsigned width; }
    engines[]{
        {SimulationBackend::StateVector, "state_vector", 14},
        {SimulationBackend::DensityMatrix, "density_matrix", 4},
        {SimulationBackend::Stabilizer, "stabilizer", 70},
        {SimulationBackend::Mps, "mps", 6}
    };
    std::cout << "engine,acceleration,gpu_used,vulkan_used,seeded_counts_match,max_density_entry_error,status\n";
    for (const auto engine : engines) {
        Circuit circuit{engine.width, engine.width};
        // Three pairs of H gates force the existing GLES dispatch threshold for State Vector.
        for (unsigned layer = 0; layer < 2; ++layer)
            for (unsigned q = 0; q < engine.width; ++q) {
                circuit.instructions.push_back({GateOperation{Gate::H, {q}}});
                circuit.instructions.push_back({GateOperation{Gate::H, {q}}});
            }
        circuit.instructions.push_back({GateOperation{Gate::H, {0}}});
        circuit.instructions.push_back({GateOperation{Gate::CX, {engine.width - 1}, {0}}});
        circuit.instructions.push_back({GateOperation{Gate::S, {engine.width - 1}}});
        circuit.instructions.push_back({GateOperation{Gate::H, {1}}});
        circuit.instructions.push_back({Measurement{0, 0}});
        circuit.instructions.push_back({Measurement{engine.width - 1, engine.width - 1}});
        ShotOptions options;
        options.shots = 128;
        options.seed = 120184;
        options.captureTerminalState = engine.id == SimulationBackend::DensityMatrix;
        options.backend = engine.id;
        if (engine.id == SimulationBackend::DensityMatrix) options.noise.amplitudeDamping = 0.04;
        const auto cpu = runShots(circuit, options);
#ifdef QUBITICA_GPU_TEST_FAULTS
        if (!allowGlesFallback) {
            std::string failure;
            auto injected = options;
            injected.preferGpu = true;
            injected.gpuTestFault = GpuTestFault::ContextLost;
            injected.gpuFailureReason = &failure;
            const auto fallback = runShots(circuit, injected);
            double densityError = 0;
            if (options.captureTerminalState) {
                const auto& a = std::get<DensityMatrix>(cpu.terminalState).elements();
                const auto& b = std::get<DensityMatrix>(fallback.terminalState).elements();
                for (std::size_t i = 0; i < a.size(); ++i)
                    densityError = std::max(densityError, std::abs(a[i] - b[i]));
            }
            const bool valid = !fallback.usedGpu && fallback.counts == cpu.counts && densityError <= 2e-12 &&
                failure.find("Injected OpenGL ES context loss") != std::string::npos;
            allPassed &= valid;
            std::cout << engine.name << ",gles_loss_injected," << fallback.usedGpu << ',' << fallback.usedVulkan
                      << ',' << (fallback.counts == cpu.counts) << ',' << densityError << ','
                      << (valid ? "PASS" : "FAIL_RECOVERY") << std::endl;
        }
        if (!allowVulkanFallback) {
            std::string failure;
            auto injected = options;
            injected.preferVulkan = true;
            injected.vulkanTestFault = VulkanTestFault::DeviceLost;
            injected.gpuFailureReason = &failure;
            const auto fallback = runShots(circuit, injected);
            double densityError = 0;
            if (options.captureTerminalState) {
                const auto& a = std::get<DensityMatrix>(cpu.terminalState).elements();
                const auto& b = std::get<DensityMatrix>(fallback.terminalState).elements();
                for (std::size_t i = 0; i < a.size(); ++i)
                    densityError = std::max(densityError, std::abs(a[i] - b[i]));
            }
            const bool valid = !fallback.usedGpu && fallback.counts == cpu.counts && densityError <= 2e-12 &&
                (engine.id == SimulationBackend::StateVector ||
                 failure.find("injected device loss") != std::string::npos);
            allPassed &= valid;
            std::cout << engine.name << ",vulkan_loss_injected," << fallback.usedGpu << ',' << fallback.usedVulkan
                      << ',' << (fallback.counts == cpu.counts) << ',' << densityError << ','
                      << (valid ? "PASS" : "FAIL_RECOVERY") << std::endl;
        }
#endif
        for (unsigned mode = 0; mode < 3; ++mode) {
            options.preferGpu = mode == 1;
            options.preferVulkan = mode == 2;
            const auto measured = runShots(circuit, options);
            double error = 0;
            if (options.captureTerminalState) {
                const auto& a = std::get<DensityMatrix>(cpu.terminalState).elements();
                const auto& b = std::get<DensityMatrix>(measured.terminalState).elements();
                for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
            }
            const bool fallback = mode != 0 && !measured.usedGpu;
            const bool allowed = mode == 1 ? allowGlesFallback : allowVulkanFallback;
            const char* status = "PASS";
            if (measured.counts != cpu.counts || error > 2e-5) status = "FAIL_ACCURACY";
            else if (fallback) status = allowed ? "EXPECTED_FALLBACK" : "FAIL_UNEXPECTED_FALLBACK";
            else if ((mode == 0 && measured.usedGpu) || measured.usedVulkan != (mode == 2))
                status = "FAIL_WRONG_API";
            if (std::string_view(status).substr(0, 4) == "FAIL") allPassed = false;

            std::cout << engine.name << ',' << (mode == 0 ? "off" : mode == 1 ? "gles" : "vulkan")
                      << ',' << measured.usedGpu << ',' << measured.usedVulkan << ','
                      << (measured.counts == cpu.counts) << ',' << error << ',' << status << std::endl;
        }
    }
    // An ideal density circuit exercises coefficient offsets and batch boundaries.
    Circuit density{5, 5};
    for (unsigned i = 0; i < 41; ++i) {
        const auto wire = static_cast<Qubit>((i / 3) % 5);
        density.instructions.push_back({GateOperation{Gate::Ry, {wire}, {}, {0.137 * (i + 1)}}});
        if (i % 3 == 2)
            density.instructions.push_back({GateOperation{Gate::CX, {(wire + 1) % 5}, {wire}}});
    }
    density.instructions.push_back({Reset{2}});
    density.instructions.push_back({GateOperation{Gate::H, {2}}});
    ShotOptions options;
    options.backend = SimulationBackend::DensityMatrix;
    options.seed = 731;
    options.shots = 256;
    options.captureTerminalState = true;
    const auto reference = runShots(density, options);
    for (unsigned mode = 1; mode < 3; ++mode) {
        options.preferGpu = mode == 1;
        options.preferVulkan = mode == 2;
        const auto actual = runShots(density, options);
        const auto& a = std::get<DensityMatrix>(reference.terminalState).elements();
        const auto& b = std::get<DensityMatrix>(actual.terminalState).elements();
        double error = 0;
        for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
        const bool allowed = mode == 1 ? allowGlesFallback : allowVulkanFallback;
        const bool valid = actual.counts == reference.counts && error <= 2e-5 &&
            (actual.usedGpu ? actual.usedVulkan == (mode == 2) : allowed);
        allPassed &= valid;
        std::cout << "density_batched," << (mode == 1 ? "gles" : "vulkan") << ","
                  << actual.usedGpu << "," << actual.usedVulkan << "," << (actual.counts == reference.counts)
                  << "," << error << "," << (!valid ? "FAIL" : actual.usedGpu ? "PASS" : "EXPECTED_FALLBACK") << std::endl;
    }
    return allPassed ? 0 : 1;
}
