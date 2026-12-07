#include "quantum/vulkan_state_vector.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <iostream>
#include <random>

using namespace qubitica;

GateOperation catalogProbe(const GateDefinition& definition, bool cliffordParameters) {
    const auto pi = std::acos(-1.0);
    const auto gate = definition.gate;
    auto targets = definition.targets;
    if (targets == 0) {
        targets = gate == Gate::QFT || gate == Gate::InverseQFT ? 5 :
            gate == Gate::Adder || gate == Gate::Subtractor ? 4 : 3;
    }
    const auto controls = !cliffordParameters && definition.maximumControls > definition.minimumControls
        ? 3 : definition.minimumControls;
    GateOperation probe{gate, {}, {}, std::vector<double>(definition.parameters,
                                                         cliffordParameters ? pi / 2 : 0.37)};
    for (auto wire = targets; wire-- > 0;) {
        probe.targets.push_back(wire);
    }
    for (std::size_t index = 0; index < controls; ++index) {
        probe.controls.push_back(targets + index);
    }
    if (gate == Gate::Braid || gate == Gate::AnyonBraid) {
        probe.parameters = {2, 1};
    } else if (gate == Gate::MajoranaBraid) {
        probe.parameters = {1, -1};
    } else if (cliffordParameters && (gate == Gate::CP || gate == Gate::MCP ||
                                  gate == Gate::CRx || gate == Gate::CRy || gate == Gate::CRz)) {
        probe.parameters = {pi};
    } else if (gate == Gate::PhaseOracle || gate == Gate::BooleanOracle) {
        probe.markedInputs = {0, 3};
    } else if (gate == Gate::Reflection || gate == Gate::Householder) {
        probe.reflectionAxis.resize(std::size_t{1} << targets);
        probe.reflectionAxis[1] = std::sqrt(0.5);
        probe.reflectionAxis[3] = StateVector::Amplitude{0, std::sqrt(0.5)};
    }
    return probe;
}

int catalog() {
    std::cout << "gate,status,amplitude_error\n";
    for (const auto& definition : gateCatalog()) {
        Circuit circuit{6, 6};
        for (unsigned q = 0; q < 6; ++q) {
            circuit.instructions.push_back({GateOperation{Gate::H, {q}}});
            circuit.instructions.push_back({GateOperation{Gate::T, {q}}});
        }
        circuit.instructions.push_back({catalogProbe(definition, false)});
        ShotOptions options;
        options.seed = 8531;
        options.captureTerminalState = true;
        const auto cpu = runShots(circuit, options);
        options.preferVulkan = true;
        const auto gpu = runShots(circuit, options);
        const auto& a = std::get<StateVector>(cpu.terminalState).amplitudes();
        const auto& b = std::get<StateVector>(gpu.terminalState).amplitudes();
        double error = 0;
        for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
        std::cout << definition.name << ',' << (gpu.usedVulkan ? "vulkan" : "cpu_fallback")
                  << ',' << error << std::endl;
        if (!(error < 2e-5) || (!gpu.usedVulkan && gpu.counts != cpu.counts)) return 6;
    }
    return 0;
}

int benchmark() {
    using Clock = std::chrono::steady_clock;
    std::cout << "width,gates,shots,trial,backend,elapsed_ns,seed\n";
    for (const unsigned width : {14u, 20u}) {
        Circuit circuit{width, width};
        for (unsigned layer = 0; layer < 4; ++layer) {
            for (unsigned q = 0; q < width; ++q) {
                circuit.instructions.push_back({GateOperation{Gate::H, {q}}});
                circuit.instructions.push_back({GateOperation{Gate::T, {q}}});
            }
            for (unsigned q = 1; q < width; q += 2)
                circuit.instructions.push_back({GateOperation{Gate::CX, {(q + layer) % width}, {(q + layer - 1) % width}}});
        }
        const char* names[] = {"cpu", "gles", "gles_reuse", "vulkan"};
        for (int trial = -3; trial < 30; ++trial) {
            for (unsigned slot = 0; slot < 4; ++slot) {
                const auto mode = (slot + trial + 3) % 4;
                ShotOptions options;
                options.shots = 32;
                options.seed = 26;
                options.stateVectorThreads = 4;
                options.preferGpu = mode == 1 || mode == 2;
                options.preferVulkan = mode == 3;
#ifdef QUBITICA_GPU_TEST_FAULTS
                options.gpuReuseResources = mode == 2;
#endif
                const auto start = Clock::now();
                const auto result = runShots(circuit, options);
                const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
                if (result.usedVulkan != options.preferVulkan || result.usedGpu != (mode != 0)) return 7;
                std::cout << width << ',' << circuit.instructions.size() << ",32," << trial << ',' << names[mode]
                          << ',' << elapsed.count() << ",26" << std::endl;
            }
        }
    }
    return 0;
}
int recovery() {
#ifdef QUBITICA_GPU_TEST_FAULTS
    Circuit circuit{8, 8, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {7}, {0}}}}};
    ShotOptions options;
    options.seed = 7316;
    const auto cpu = runShots(circuit, options);
    options.preferVulkan = true;
    for (const auto fault : {VulkanTestFault::Allocation, VulkanTestFault::Submit, VulkanTestFault::InvalidNorm, VulkanTestFault::DeviceLost}) {
        options.vulkanTestFault = fault;
        const auto fallback = runShots(circuit, options);
        if (fallback.usedVulkan || fallback.counts != cpu.counts) return 8;
        options.vulkanTestFault = VulkanTestFault::None;
        if (!runShots(circuit, options).usedVulkan) return 9;
        std::cout << "Injected failure, seeded CPU fallback and fresh Vulkan replay passed " << int(fault) << '\n';
    }
    options.vulkanTestFault = VulkanTestFault::CancelReadback;
    try {
        (void) runShots(circuit, options);
        return 10;
    } catch (const SimulationCancelled&) {
        options.vulkanTestFault = VulkanTestFault::None;
        if (!runShots(circuit, options).usedVulkan) return 11;
        std::cout << "Injected readback cancellation and recovery passed\n";
    }
    return 0;
#else
    return 12;
#endif
}
Circuit legacyFixture(unsigned width, unsigned depth, bool randomized) {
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

int fusion() {
    Circuit circuit{8, 8};
    for (unsigned wire = 0; wire < 8; ++wire) {
        for (unsigned index = 0; index < 8; ++index) {
            const auto gate = index % 2 ? Gate::Rx : Gate::Ry;
            circuit.instructions.push_back({GateOperation{gate, {wire}, {}, {0.137 * (wire + index + 1)}}});
        }
    }
    ShotOptions options;
    options.seed = 811;
    options.captureTerminalState = true;
    const auto cpu = runShots(circuit, options);
    ShotProfile profile;
    options.preferVulkan = true;
    options.profile = &profile;
    const auto gpu = runShots(circuit, options);
    if (!gpu.usedVulkan || profile.computeDispatches != 8) return 1;
    const auto& a = std::get<StateVector>(cpu.terminalState).amplitudes();
    const auto& b = std::get<StateVector>(gpu.terminalState).amplitudes();
    double error = 0;
    for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
    std::cout << "gates,dispatches,max_amplitude_error\n"
              << circuit.instructions.size() << "," << profile.computeDispatches << "," << error << std::endl;
    return error <= 2e-5 ? 0 : 2;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "fusion") return fusion();
    if (argc > 1 && std::string(argv[1]) == "recovery") return recovery();
    if (argc > 1 && std::string(argv[1]) == "catalog") return catalog();
    if (argc > 1 && std::string(argv[1]) == "benchmark") return benchmark();
    const bool legacy = argc > 1 && std::string(argv[1]) == "legacy";
    std::cerr << vulkanCapabilityStatus() << '\n';
    std::cout.precision(16);
    std::cout << "width,depth,seed,amplitude_error,tv,fidelity,raw_norm,buffer_bytes,record_ns,submit_fence_ns,readback_ns,normalize_ns,timestamp_valid,gpu_timestamp_ns\n";
    for (const unsigned width : {3u, 8u, 14u, 20u}) {
        for (const unsigned depth : {100u, 500u, 2000u}) {
            if (width == 20 && depth == 500) continue;
            if (legacy && (width != 20 || depth != 2000)) continue;
            Circuit circuit{width, width};
            const auto seed = 704923 + width + depth;
            std::mt19937 rng(seed);
            for (unsigned q = 0; q < width; ++q) circuit.instructions.push_back({GateOperation{Gate::H, {q}}});
            const Gate types[]{Gate::H, Gate::T, Gate::S, Gate::X, Gate::Z, Gate::CX, Gate::CZ,
                               Gate::Ry, Gate::RXX, Gate::ISwap, Gate::CCX};
            while (circuit.instructions.size() < depth) {
                const auto a = rng() % width;
                const auto b = (a + 1 + rng() % (width - 1)) % width;
                const auto c = (b + 1) % width == a ? (b + 2) % width : (b + 1) % width;
                GateOperation gate{types[rng() % 11], {a}};
                switch (gate.gate) {
                    case Gate::CCX: gate.controls.push_back(c); [[fallthrough]];
                    case Gate::CX: case Gate::CZ: gate.controls.push_back(b); break;
                    case Gate::ISwap: gate.targets.push_back(b); break;
                    case Gate::RXX: gate.targets.push_back(b); [[fallthrough]];
                    case Gate::Ry: gate.parameters.push_back(0.03 * int(rng() % 121) - 1.8); break;
                    default: break;
                }
                circuit.instructions.push_back({gate});
            }
            if (legacy) circuit = legacyFixture(width, depth, true);
            ShotOptions options;
            options.seed = seed;
            options.shots = 32;
            options.captureTerminalState = true;
            const auto cpu = runShots(circuit, options);
            options.preferVulkan = true;
            ShotProfile profile;
            options.profile = &profile;
            const auto gpu = runShots(circuit, options);
            options.profile = nullptr;
            if (!gpu.usedVulkan) return 2;
            const auto replay = runShots(circuit, options);
            if (!replay.usedVulkan || replay.counts != gpu.counts) return 3;
            const auto& a = std::get<StateVector>(cpu.terminalState).amplitudes();
            const auto& b = std::get<StateVector>(gpu.terminalState).amplitudes();
            StateVector::Amplitude inner{};
            double tv = 0, error = 0;
            for (std::size_t i = 0; i < a.size(); ++i) {
                inner += std::conj(a[i]) * b[i];
                tv += std::abs(std::norm(a[i]) - std::norm(b[i]));
            }
            const auto phase = inner / std::abs(inner);
            for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] * phase - b[i]));
            std::cout << width << ',' << depth << ',' << seed << ',' << error << ',' << tv / 2
                      << ',' << std::norm(inner) << ',' << profile.rawGpuNorm << ',' << profile.gpuBufferBytes
                      << ',' << profile.dispatch << ',' << profile.fenceWaitNs << ',' << profile.readback
                      << ',' << profile.normalize << ',' << profile.gpuTimerValid << ',' << profile.gpuTimeNs << std::endl;
            if (!(error < 2e-5 && tv / 2 < 2e-5)) return 4;
        }
    }
    Circuit dynamic{3, 3, {{Measurement{0, 0}}, {GateOperation{Gate::X, {1}}, Condition{0, false}}, {Measurement{1, 1}}}};
    ShotOptions options;
    options.preferVulkan = true;
    const auto result = runShots(dynamic, options);
    if (result.usedVulkan || result.counts.count("010") != 1) return 5;
}
