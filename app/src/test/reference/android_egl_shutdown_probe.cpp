#include "quantum/shot_engine.h"

#include <iostream>
#include <string>

using namespace qubitica;

int main(int argc, char** argv) {
    if (argc != 5) return 64;
    const std::string engine = argv[1];
    const auto width = std::stoul(argv[2]);
    const auto shots = std::stoul(argv[3]);
    const auto gates = std::stoul(argv[4]);
    ShotOptions options;
    if (engine == "density_matrix") options.backend = SimulationBackend::DensityMatrix;
    else if (engine == "stabilizer") options.backend = SimulationBackend::Stabilizer;
    else if (engine == "mps") options.backend = SimulationBackend::Mps;
    else return 64;

    if (width < 10 || width > 25 || width > backendQubitLimit(options.backend) ||
        gates < width || gates > 2000 || (shots != 256 && shots != 65536)) return 64;

    Circuit circuit{width, 1};
    for (std::size_t i = 0; i < gates - width; ++i) {
        const bool pad = (gates - width) % 2 && i + 1 == gates - width;
        circuit.instructions.push_back({GateOperation{pad ? Gate::Z : Gate::H, {pad ? 0 : (i / 2) % width}}});
    }
    circuit.instructions.push_back({GateOperation{Gate::H, {0}}});
    for (std::size_t i = 1; i < width; ++i)
        circuit.instructions.push_back({GateOperation{Gate::CX, {i}, {i - 1}}});
    circuit.instructions.push_back({Measurement{width - 1, 0}});

    options.shots = shots;
    options.seed = 120184;
    options.preferGpu = true;
    const auto result = runShots(circuit, options);
    if (!result.usedGpu || result.usedVulkan || result.counts.size() != 2) return 1;
    const auto ones = shots == 256 ? 127u : 32835u;
    if (result.counts.at("1") != ones || result.counts.at("0") != shots - ones) return 2;
    std::cout << "GPU_RESULT_VERIFIED" << std::endl;
    // Exit normally so the OS process status also covers EGL teardown.
    return 0;
}

