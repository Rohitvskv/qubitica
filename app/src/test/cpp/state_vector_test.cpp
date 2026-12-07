#include "quantum/pell_regulator.h"
#include "quantum/state_vector.h"
#include "quantum/algorithms.h"
#include "quantum/variational.h"
#include "quantum/error_correction.h"
#include "quantum/quantum_walks.h"
#include "quantum/estimation.h"
#include "quantum/protocols.h"
#include "quantum/linear_systems.h"
#include "quantum/decoders.h"
#include "quantum/graph_algorithms.h"
#include "quantum/spectral.h"
#include "quantum/combinatorial.h"
#include "quantum/fault_tolerance.h"
#include "quantum/encoded_gates.h"
#include "quantum/fock_state.h"
#include "quantum/shot_engine.h"
#include "quantum/stabilizer.h"
#include "quantum/density_matrix.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <set>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace qubitica;

namespace {

void expectNear(StateVector::Amplitude actual, StateVector::Amplitude expected) {
    if (!(std::abs(actual - expected) < 1e-12)) {
        throw std::runtime_error("Unexpected amplitude or probability");
    }
}

template <typename Exception, typename Action>
void expectFailure(Action action) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error("Expected invalid operation to be rejected");
}

void testEntanglement() {
    Circuit circuit{2, 0, {{GateOperation{Gate::H, {0}}},
                          {GateOperation{Gate::CX, {1}, {0}}}}};
    const auto bell = simulateStateVector(circuit);
    expectNear(bell.amplitudes()[0], std::sqrt(0.5));
    expectNear(bell.amplitudes()[3], std::sqrt(0.5));
    expectNear(bell.probability(0), 0.5);
    expectNear(bell.probability(1), 0);
    expectNear(bell.probability(2), 0);
    expectNear(bell.probability(3), 0.5);

    circuit.qubits = 3;
    circuit.instructions.push_back({GateOperation{Gate::CX, {2}, {1}}});
    const auto ghz = simulateStateVector(circuit);
    for (std::size_t index = 0; index < 8; ++index) {
        expectNear(ghz.probability(index), index == 0 || index == 7 ? 0.5 : 0);
    }
}

void testGateKernels() {
    const auto pi = std::acos(-1.0);
    const StateVector::Amplitude i{0, 1};
    StateVector state(4);
    state.apply({Gate::Y, {1}});
    expectNear(state.amplitudes()[2], i);
    state.apply({Gate::S, {1}});
    expectNear(state.amplitudes()[2], -1);
    state.apply({Gate::Sdg, {1}});
    state.apply({Gate::T, {1}});
    expectNear(state.amplitudes()[2], i * std::polar(1.0, pi / 4));
    state.apply({Gate::Tdg, {1}});
    state.apply({Gate::Z, {1}});
    expectNear(state.amplitudes()[2], -i);
    state.apply({Gate::Swap, {1, 3}});
    state.apply({Gate::CCX, {0}, {1, 3}}); // One control is clear.
    expectNear(state.amplitudes()[8], -i);
    state.apply({Gate::X, {1}});
    state.apply({Gate::CCX, {0}, {1, 3}});
    expectNear(state.amplitudes()[11], -i);
    state.apply({Gate::CZ, {0}, {3}});
    expectNear(state.amplitudes()[11], i);
    state.apply({Gate::MCX, {2}, {0, 1, 3}});
    expectNear(state.amplitudes()[15], i);
    state.apply({Gate::CSwap, {0, 2}, {3}});
    expectNear(state.amplitudes()[15], i);
    state.apply({Gate::X, {0}});
    state.apply({Gate::CSwap, {0, 2}, {3}});
    expectNear(state.amplitudes()[11], i);
}

void testParameterizedGates() {
    const auto pi = std::acos(-1.0);
    StateVector state(1);
    state.apply({Gate::Rx, {0}, {}, {pi}});
    expectNear(state.amplitudes()[1], {0, -1});
    state.apply({Gate::Rx, {0}, {}, {-pi}});
    expectNear(state.amplitudes()[0], 1);
    state.apply({Gate::Ry, {0}, {}, {pi / 2}});
    state.apply({Gate::Rz, {0}, {}, {pi}});
    expectNear(state.amplitudes()[0], {0, -std::sqrt(0.5)});
    expectNear(state.amplitudes()[1], {0, std::sqrt(0.5)});

    StateVector universal(1);
    universal.apply({Gate::U, {0}, {}, {pi / 2, 0, pi}});
    universal.apply({Gate::H, {0}});
    expectNear(universal.amplitudes()[0], 1);
    expectNear(universal.amplitudes()[1], 0);
    universal.apply({Gate::U3, {0}, {}, {pi, 0, pi}});
    universal.apply({Gate::P, {0}, {}, {pi / 2}});
    expectNear(universal.amplitudes()[1], {0, 1});
}

void testCatalogNormalization() {
    for (const auto& gate : gateCatalog()) {
        if (gate.targets == 0) {
            continue; // Register operations have input-specific tests below.
        }
        StateVector state(6);
        for (Qubit qubit = 0; qubit < 6; ++qubit) {
            state.apply({Gate::H, {qubit}});
            state.apply({Gate::P, {qubit}, {}, {0.3 * (qubit + 1)}});
        }
        GateOperation operation{gate.gate, {}, {}, std::vector<double>(gate.parameters, 0.37)};
        for (Qubit target = 0; target < gate.targets; ++target) {
            operation.targets.push_back(target);
        }
        for (Qubit control = 0; control < gate.minimumControls; ++control) {
            operation.controls.push_back(gate.targets + control);
        }
        if (gate.gate == Gate::Braid || gate.gate == Gate::AnyonBraid) {
            operation.parameters = {2, 1};
        }
        state.apply(operation);
        double total = 0;
        for (std::size_t index = 0; index < state.amplitudes().size(); ++index) {
            total += state.probability(index);
        }
        expectNear(total, 1);
    }
}

void testExtendedFixedGates() {
    const auto pi = std::acos(-1.0);
    const StateVector::Amplitude i{0, 1};
    const auto h = std::sqrt(0.5);
    StateVector state(2);
    state.apply({Gate::SqrtY, {0}});
    state.apply({Gate::SqrtY, {0}});
    expectNear(state.amplitudes()[1], i);
    state.apply({Gate::SqrtISwap, {0, 1}});
    state.apply({Gate::SqrtISwap, {0, 1}});
    expectNear(state.amplitudes()[2], -1);
    state.apply({Gate::FSim, {0, 1}, {}, {pi / 2, 0}});
    expectNear(state.amplitudes()[1], i);
    state.apply({Gate::CU, {1}, {0}, {0, 0, 0, pi / 2}});
    expectNear(state.amplitudes()[1], -1);

    StateVector rxx(2);
    rxx.apply({Gate::RXX, {0, 1}, {}, {pi / 2}});
    expectNear(rxx.amplitudes()[0], h);
    expectNear(rxx.amplitudes()[3], -i * h);
    rxx.apply({Gate::RXX, {0, 1}, {}, {-pi / 2}});
    expectNear(rxx.amplitudes()[0], 1);
    rxx.apply({Gate::ECR, {0, 1}});
    expectNear(rxx.amplitudes()[1], h);
    expectNear(rxx.amplitudes()[3], -i * h);

    StateVector relativePhase(3);
    relativePhase.apply({Gate::X, {0}});
    relativePhase.apply({Gate::X, {2}});
    relativePhase.apply({Gate::Margolus, {0, 1, 2}});
    expectNear(relativePhase.amplitudes()[5], -1);
}

void testRegisterGates() {
    const auto pi = std::acos(-1.0);
    StateVector fourier(3);
    fourier.apply({Gate::X, {2}});
    fourier.apply({Gate::QFT, {2, 0, 1}});
    for (std::size_t index = 0; index < 8; ++index) {
        const auto local = ((index & 4) >> 2) | ((index & 3) << 1);
        expectNear(fourier.amplitudes()[index],
                   std::polar(std::sqrt(0.125), pi * static_cast<double>(local) / 4));
    }
    fourier.apply({Gate::InverseQFT, {2, 0, 1}});
    expectNear(fourier.amplitudes()[4], 1);

    StateVector oracle(2);
    oracle.apply({Gate::H, {0}});
    oracle.apply({Gate::H, {1}});
    oracle.apply({Gate::PhaseOracle, {0, 1}, {}, {}, {2}});
    oracle.apply({Gate::GroverDiffusion, {0, 1}});
    expectNear(oracle.amplitudes()[2], 1);
    oracle.apply({Gate::BooleanOracle, {1, 0}, {}, {}, {1}});
    expectNear(oracle.amplitudes()[3], 1);
    oracle.apply({Gate::Householder, {0, 1}, {}, {}, {}, {0, 0, 0, 1}});
    expectNear(oracle.amplitudes()[3], -1);
    oracle.apply({Gate::Reflection, {0, 1}, {}, {}, {}, {0, 0, 0, 1}});
    expectNear(oracle.amplitudes()[3], -1);

    StateVector arithmetic(5);
    arithmetic.apply({Gate::X, {0}});
    arithmetic.apply({Gate::X, {1}});
    arithmetic.apply({Gate::Incrementer, {2, 3}});
    arithmetic.apply({Gate::Adder, {0, 1, 2, 3}});
    expectNear(arithmetic.amplitudes()[3], 1);
    arithmetic.apply({Gate::Subtractor, {0, 1, 2, 3}});
    arithmetic.apply({Gate::Decrementer, {2, 3}});
    arithmetic.apply({Gate::Comparator, {0, 1, 2, 3, 4}});
    expectNear(arithmetic.amplitudes()[19], 1);
    arithmetic.apply({Gate::Carry, {0, 1, 2, 3}});
    expectNear(arithmetic.amplitudes()[31], 1);
    arithmetic.apply({Gate::InverseCarry, {0, 1, 2, 3}});
    expectNear(arithmetic.amplitudes()[19], 1);
    expectFailure<std::invalid_argument>([&] {
        arithmetic.apply({Gate::BooleanOracle, {0, 1}, {}, {}, {2}});
    });
}

void testEncodedOperations() {
    const auto h = std::sqrt(0.5);
    const auto pi = std::acos(-1.0);
    const auto t = std::polar(1.0, pi / 4);
    StateVector logical(6);
    logical.apply({Gate::LogicalH, {0, 1, 2}});
    logical.apply({Gate::LogicalCnot, {0, 1, 2, 3, 4, 5}});
    expectNear(logical.amplitudes()[0], h);
    expectNear(logical.amplitudes()[63], h);
    logical.apply({Gate::LogicalT, {3, 4, 5}});
    expectNear(logical.amplitudes()[63], h * t);

    StateVector syndrome(3);
    syndrome.apply({Gate::X, {0}});
    extractSyndrome(syndrome, {{0, Pauli::Z}, {1, Pauli::Z}}, 2);
    expectNear(syndrome.probability(5), 1);
    applyStabilizer(syndrome, {{0, Pauli::Z}, {1, Pauli::Z}});
    expectNear(syndrome.amplitudes()[5], -1);

    for (const auto outcome : {false, true}) {
        StateVector magic(2);
        magic.apply({Gate::H, {0}});
        magic.apply({Gate::H, {1}});
        magic.apply({Gate::T, {1}});
        expectNear(injectMagicT(magic, 0, 1, outcome), 0.5);
        const auto offset = outcome ? 2 : 0;
        expectNear(magic.amplitudes()[offset + 1] / magic.amplitudes()[offset], t);
    }

    StateVector fusion(4);
    fusion.apply({Gate::H, {0}});
    fusion.apply({Gate::CX, {1}, {0}});
    fusion.apply({Gate::H, {2}});
    fusion.apply({Gate::CX, {3}, {2}});
    expectNear(fuseBell(fusion, 1, 2, false, false), 0.25);
    expectNear(fusion.amplitudes()[0], h);
    expectNear(fusion.amplitudes()[9], h);

    StateVector braid(1);
    braid.apply({Gate::Braid, {0}, {}, {1, 1}});
    expectNear(braid.amplitudes()[0], std::polar(1.0, -4 * pi / 5));
    braid.apply({Gate::Braid, {0}, {}, {1, -1}});
    braid.apply({Gate::AnyonBraid, {0}, {}, {2, 1}});
    braid.apply({Gate::AnyonBraid, {0}, {}, {2, -1}});
    expectNear(braid.amplitudes()[0], 1);

    StateVector majorana(2);
    majorana.apply({Gate::MajoranaBraid, {0, 1}, {}, {1, 1}});
    expectNear(majorana.amplitudes()[0], h);
    expectNear(majorana.amplitudes()[3], StateVector::Amplitude{0, h});
    majorana.apply({Gate::MajoranaBraid, {0, 1}, {}, {1, -1}});
    expectNear(majorana.amplitudes()[0], 1);
}

void testFockOperations() {
    const auto pi = std::acos(-1.0);
    FockState beam(2, 4);
    beam.prepareNumberState({1, 0});
    beam.apply({FockGate::BeamSplitter, {0, 1}, pi / 4});
    expectNear(beam.amplitudes()[1], std::sqrt(0.5));
    expectNear(beam.amplitudes()[4], std::sqrt(0.5));
    beam.apply({FockGate::BeamSplitter, {0, 1}, -pi / 4});
    expectNear(beam.amplitudes()[1], 1);

    FockState photon(1, 12);
    expectNear(photon.apply({FockGate::PhotonSubtraction, {0}}), 0);
    expectNear(photon.apply({FockGate::PhotonAddition, {0}}), 1);
    photon.apply({FockGate::Parity, {0}});
    photon.apply({FockGate::Kerr, {0}, pi / 4});
    photon.apply({FockGate::Rotation, {0}, -pi / 4});
    expectNear(photon.amplitudes()[1], -1);
    expectNear(photon.apply({FockGate::PhotonSubtraction, {0}}), 1);
    expectNear(photon.amplitudes()[0], -1);

    FockState coherent(1, 12);
    coherent.apply({FockGate::Displacement, {0}, 0.25});
    expectNear(coherent.amplitudes()[0], std::exp(-0.25 * 0.25 / 2));
    expectNear(coherent.amplitudes()[1], 0.25 * coherent.amplitudes()[0]);

    FockState squeezed(1, 20);
    squeezed.apply({FockGate::Squeezing, {0}, 0.15});
    expectNear(squeezed.amplitudes()[0], 1 / std::sqrt(std::cosh(0.15)));
    expectNear(squeezed.amplitudes()[2],
               -squeezed.amplitudes()[0] * std::tanh(0.15) / std::sqrt(2.0));

    FockState twoMode(2, 12);
    twoMode.apply({FockGate::TwoModeSqueezing, {0, 1}, 0.15});
    expectNear(twoMode.amplitudes()[0], 1 / std::cosh(0.15));
    expectNear(twoMode.amplitudes()[13], std::tanh(0.15) * twoMode.amplitudes()[0]);

    for (const auto gate : {FockGate::ControlledZ, FockGate::Sum, FockGate::CubicPhase}) {
        FockState state(2, 6);
        state.prepareNumberState({1, 1});
        const std::vector<std::size_t> modes = gate == FockGate::CubicPhase
            ? std::vector<std::size_t>{0} : std::vector<std::size_t>{0, 1};
        state.apply({gate, modes, 0.1});
        double norm = 0;
        for (const auto value : state.amplitudes()) {
            norm += std::norm(value);
        }
        expectNear(norm, 1);
        state.apply({gate, modes, -0.1});
        expectNear(state.amplitudes()[7], 1);
    }
}

void testTerminalShots() {
    const ShotOptions options{4096, 2026};
    Circuit bell{2, 2, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
                        {Measurement{0, 0}}, {Measurement{1, 1}}}};
    const auto result = runShots(bell, options);
    if (result.counts.size() != 2 || result.seed != 2026 ||
        result.counts.at("00") + result.counts.at("11") != options.shots ||
        result.counts.at("00") < 1800 || result.counts.at("00") > 2300 ||
        runShots(bell, options).counts != result.counts) {
        throw std::runtime_error("Bell shot distribution or seed did not match expectations");
    }
    expectNear(result.exactProbabilities.value().at("00"), 0.5);
    expectNear(result.exactProbabilities.value().at("11"), 0.5);

    Circuit mapped{2, 4, {{GateOperation{Gate::X, {0}}}, {GateOperation{Gate::H, {1}}},
                         {Measurement{1, 3}}, {Measurement{0, 3}}, {Measurement{0, 1}}}};
    const auto marginal = runShots(mapped, {73, 54, 2, 1});
    if (marginal.counts.size() != 1 || marginal.counts.at("1010") != 73) {
        throw std::runtime_error("Terminal register mapping or overwrite failed");
    }
    expectNear(marginal.exactProbabilities.value().at("1010"), 1);

    const auto capped = runShots(bell, {4096, 2026, 2, 1});
    const auto disabled = runShots(bell, {4096, 2026, 2, 0});
    if (capped.exactProbabilities || disabled.exactProbabilities ||
        capped.counts != result.counts || disabled.counts != result.counts) {
        throw std::runtime_error("Exact probability limit interfered with shot sampling");
    }

    const auto implicit = runShots({3, 1, {{GateOperation{Gate::X, {1}}}}}, {100000, 0});
    if (implicit.counts.size() != 1 || implicit.counts.at("010") != 100000 || implicit.seed != 0) {
        throw std::runtime_error("Implicit sampling or large deterministic shot run failed");
    }
}

void testTrajectoryShots() {
    Circuit feedForward{2, 3, {{GateOperation{Gate::H, {0}}}, {Measurement{0, 0}},
        {GateOperation{Gate::X, {1}}, Condition{0, true}}, {Measurement{1, 1}},
        {Reset{0}, Condition{0, true}}, {Measurement{0, 2}}}};
    const ShotOptions options{1024, 1};
    const auto shots = runShots(feedForward, options);
    if (shots.exactProbabilities || shots.counts.size() != 2 ||
        shots.counts.at("000") + shots.counts.at("011") != options.shots ||
        runShots(feedForward, options).counts != shots.counts) {
        throw std::runtime_error("Feed-forward, reset, or seeded trajectory sampling failed");
    }

    Circuit entangled{2, 3, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {Measurement{0, 0}}, {Measurement{0, 1}}, {Reset{0}}, {Measurement{1, 2}},
        {Measurement{0, 1}, Condition{0, false}}}};
    const auto repeated = runShots(entangled, options);
    if (repeated.counts.size() != 2 ||
        repeated.counts.at("000") + repeated.counts.at("111") != options.shots) {
        throw std::runtime_error("Collapse, conditional measurement, or reset failed");
    }

    const auto reset = runShots({1, 0, {{GateOperation{Gate::X, {0}}}, {Reset{0}}}}, options);
    if (reset.counts.size() != 1 || reset.counts.at("0") != options.shots) {
        throw std::runtime_error("Implicit measurement after reset failed");
    }
}

void testShotValidation() {
    expectFailure<std::invalid_argument>([] { runShots({1, 0}, {0, 0}); });
    expectFailure<std::invalid_argument>([] { runShots({2, 0}, {1, 0, 1}); });
    expectFailure<std::out_of_range>([] { runShots({1, 0, {{Measurement{0, 0}}}}); });
    expectFailure<std::out_of_range>([] { runShots({1, 1, {{Measurement{1, 0}}}}); });
    expectFailure<std::out_of_range>([] { runShots({1, 0, {{Reset{1}}}}); });
    expectFailure<std::out_of_range>([] {
        runShots({1, 1, {{GateOperation{Gate::X, {0}}, Condition{1, false}}}});
    });
    expectFailure<std::invalid_argument>([] {
        runShots({1, 1, {{GateOperation{Gate::Rx, {0}}, Condition{0, true}}}});
    });
    expectFailure<std::invalid_argument>([] {
        runShots({1, 1, {{GateOperation{Gate::PhaseOracle, {0}, {}, {}, {2}}, Condition{0, true}}}});
    });

    StateVector state(2);
    state.apply({Gate::H, {0}});
    if (!state.measure(0, 0.75) || !state.measure(0, 0)) {
        throw std::runtime_error("Repeated collapse did not preserve the measured outcome");
    }
    expectNear(state.amplitudes()[1], 1);
    expectFailure<std::invalid_argument>([&] { state.measure(0, 1); });
}

void expectFrequency(const ShotResult& result, const std::string& outcome, double expected,
                     std::size_t shots) {
    std::size_t total = 0;
    for (const auto& entry : result.counts) {
        total += entry.second;
    }
    if (total != shots) {
        throw std::runtime_error("Noisy counts did not sum to requested shots");
    }
    const auto entry = result.counts.find(outcome);
    const auto count = entry == result.counts.end() ? 0 : entry->second;
    const auto frequency = static_cast<double>(count) / shots;
    const auto tolerance = expected == 0 || expected == 1 ? 0 : 0.018;
    if (std::abs(frequency - expected) > tolerance) {
        throw std::runtime_error("Noise frequency did not match analytical probability");
    }
}

void testGateNoise() {
    const Circuit identity{1, 0, {{GateOperation{Gate::I, {0}}}}};
    const Circuit excited{1, 0, {{GateOperation{Gate::X, {0}}}}};
    const Circuit interference{1, 0, {{GateOperation{Gate::H, {0}}},
                                     {GateOperation{Gate::H, {0}}}}};
    ShotOptions options{20000, 104};
    options.noise.bitFlip = 0.3;
    auto result = runShots(identity, options);
    expectFrequency(result, "1", 0.3, options.shots);
    if (result.exactProbabilities || runShots(identity, options).counts != result.counts) {
        throw std::runtime_error("Noisy runs did not preserve seed or result semantics");
    }

    options.noise = {};
    options.noise.phaseFlip = 0.3;
    expectFrequency(runShots(interference, options), "1", 0.3, options.shots);

    options.noise = {};
    options.noise.depolarizing = 0.4;
    expectFrequency(runShots(identity, options), "1", 0.2, options.shots);

    options.noise = {};
    options.noise.amplitudeDamping = 0.25;
    expectFrequency(runShots(excited, options), "1", 0.75, options.shots);
    expectFrequency(runShots(identity, options), "1", 0, options.shots);

    options.noise = {};
    options.noise.phaseDamping = 0.64;
    expectFrequency(runShots(interference, options), "1", (1 - std::sqrt(1 - 0.64)) / 2,
                    options.shots);
    expectFrequency(runShots(excited, options), "1", 1, options.shots);

    options.noise = {};
    options.noise.bitFlip = 1;
    const Circuit controlled{3, 0, {{GateOperation{Gate::CX, {0}, {1}}}}};
    expectFrequency(runShots(controlled, options), "011", 1, options.shots);
    options.noise.amplitudeDamping = 1;
    expectFrequency(runShots(identity, options), "0", 1, options.shots);
}

void testReadoutNoise() {
    const Circuit idle{1, 0};
    const Circuit excited{1, 0, {{GateOperation{Gate::X, {0}}}}};
    ShotOptions options{20000, 24};
    options.noise.readoutZeroToOne = 0.15;
    options.noise.readoutOneToZero = 0.35;
    expectFrequency(runShots(idle, options), "1", 0.15, options.shots);
    expectFrequency(runShots(excited, options), "0", 0.35, options.shots);

    const Circuit bell{2, 2, {{GateOperation{Gate::H, {0}}},
        {GateOperation{Gate::CX, {1}, {0}}}, {Measurement{0, 1}}, {Measurement{1, 0}}}};
    options.noise.readoutZeroToOne = 0.1;
    options.noise.readoutOneToZero = 0.2;
    const auto terminal = runShots(bell, options);
    const auto& exact = terminal.exactProbabilities.value();
    expectNear(exact.at("00"), 0.425);
    expectNear(exact.at("01"), 0.125);
    expectNear(exact.at("10"), 0.125);
    expectNear(exact.at("11"), 0.325);
    expectFrequency(terminal, "00", 0.425, options.shots);
    if (terminal.counts != runShots(bell, options).counts)
        throw std::runtime_error("Seeded terminal readout is not reproducible");

    options.noise.readoutZeroToOne = 1;
    options.noise.readoutOneToZero = 1;
    const Circuit feedForward{2, 3, {{Measurement{0, 0}},
        {GateOperation{Gate::X, {1}}, Condition{0, true}},
        {Measurement{0, 1}}, {Measurement{1, 2}}}};
    expectFrequency(runShots(feedForward, options), "011", 1, options.shots);

    const Circuit reset{1, 1, {{GateOperation{Gate::X, {0}}}, {Reset{0}}, {Measurement{0, 0}}}};
    expectFrequency(runShots(reset, options), "1", 1, options.shots);
}

void testNoiseBoundaries() {
    const Circuit circuit{2, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}}}};
    const auto ideal = runShots(circuit, {1024, 0});
    const auto explicitZero = runShots(circuit, {1024, 0, 2, 4096, {}});
    if (ideal.counts != explicitZero.counts || ideal.exactProbabilities != explicitZero.exactProbabilities) {
        throw std::runtime_error("Zero noise changed the ideal sample stream");
    }
    for (const auto invalid : {-0.1, 1.01, std::numeric_limits<double>::infinity(),
                              std::numeric_limits<double>::quiet_NaN()}) {
        ShotOptions options{8, 0};
        options.noise.amplitudeDamping = invalid;
        expectFailure<std::invalid_argument>([&] { runShots(circuit, options); });
        options.noise.amplitudeDamping = 0;
        options.noise.readoutOneToZero = invalid;
        expectFailure<std::invalid_argument>([&] { runShots(circuit, options); });
    }

    auto state = simulateStateVector(circuit);
    state.damp(1, Damping::Amplitude, 0.5, 0);
    expectNear(state.amplitudes()[1], 1);
    state = simulateStateVector(circuit);
    state.damp(1, Damping::Amplitude, 0.5, 0.9);
    expectNear(state.amplitudes()[0], std::sqrt(2.0 / 3));
    expectNear(state.amplitudes()[3], std::sqrt(1.0 / 3));
    state = simulateStateVector(circuit);
    state.damp(1, Damping::Phase, 1, 0);
    expectNear(state.amplitudes()[3], 1);
}

void testStabilizerAgainstStateVector() {
    const auto halfPi = std::acos(-1.0) / 2;
    const std::vector<GateOperation> gates{
        {Gate::I, {0}}, {Gate::H, {0}}, {Gate::S, {1}}, {Gate::Sdg, {2}},
        {Gate::X, {0}}, {Gate::Y, {1}}, {Gate::Z, {2}}, {Gate::CX, {2}, {0}},
        {Gate::CY, {1}, {2}}, {Gate::CZ, {0}, {1}}, {Gate::Swap, {1, 0}},
        {Gate::FSwap, {2, 1}}, {Gate::ISwap, {0, 2}}, {Gate::ISwapdg, {1, 0}},
        {Gate::SX, {0}}, {Gate::SXdg, {1}}, {Gate::SqrtY, {2}}, {Gate::SqrtYdg, {0}},
        {Gate::Rx, {0}, {}, {halfPi}}, {Gate::Ry, {1}, {}, {-halfPi}},
        {Gate::Rz, {2}, {}, {3 * halfPi}}, {Gate::P, {2}, {}, {halfPi}},
        {Gate::U, {0}, {}, {halfPi, -halfPi, 2 * halfPi}},
        {Gate::U2, {1}, {}, {halfPi, -halfPi}},
        {Gate::U3, {2}, {}, {halfPi, halfPi, -halfPi}},
        {Gate::CP, {2}, {0}, {2 * halfPi}},
        {Gate::XX, {0, 1}}, {Gate::YY, {2, 1}}, {Gate::XY, {1, 2}}, {Gate::ZZ, {2, 0}},
        {Gate::RXX, {2, 0}, {}, {halfPi}}, {Gate::RYY, {1, 0}, {}, {-halfPi}},
        {Gate::RZZ, {0, 1}, {}, {halfPi}}, {Gate::RXY, {2, 1}, {}, {halfPi}},
        {Gate::MS, {0, 1}, {}, {-halfPi}}, {Gate::CR, {2, 0}, {}, {halfPi}},
        {Gate::ECR, {0, 1}}, {Gate::ECR, {2, 0}}
    };
    std::mt19937 random(2404);
    for (std::size_t run = 0; run < 256; ++run) {
        StateVector vector(3);
        StabilizerState tableau(3);
        for (std::size_t step = 0; step < 36; ++step) {
            const auto& gate = gates[random() % gates.size()];
            vector.apply(gate);
            tableau.apply(gate);
            if (step % 4 == 3) {
                const auto qubit = random() % 3;
                const double draw = random() % 2 == 0 ? 0.125 : 0.875;
                if (vector.measure(qubit, draw) != tableau.measure(qubit, draw)) {
                    throw std::runtime_error("Stabilizer and state-vector trajectories disagree");
                }
            }
        }
        for (Qubit qubit = 0; qubit < 3; ++qubit) {
            if (vector.measure(qubit, 0.25) != tableau.measure(qubit, 0.25)) {
                throw std::runtime_error("Stabilizer and state-vector final measurements disagree");
            }
        }
    }

    StabilizerState words(130);
    words.apply({Gate::H, {63}});
    words.apply({Gate::CX, {64}, {63}});
    words.apply({Gate::CX, {129}, {64}});
    if (!words.measure(129, 0.75) || !words.measure(63, 0.25) || !words.measure(64, 0.25)) {
        throw std::runtime_error("Cross-word stabilizer collapse failed");
    }
    words.clear();
    if (words.measure(129, 0.75)) {
        throw std::runtime_error("Stabilizer clear did not reset the register");
    }
}

void testStabilizerShots() {
    ShotOptions options{2048, 9001};
    options.backend = SimulationBackend::Stabilizer;
    const Circuit feedForward{2, 3, {{GateOperation{Gate::H, {0}}}, {Measurement{0, 0}},
        {GateOperation{Gate::X, {1}}, Condition{0, true}}, {Measurement{1, 1}},
        {Reset{0}}, {Measurement{0, 2}}}};
    const auto result = runShots(feedForward, options);
    const auto ones = result.counts.at("011");
    if (ones < 900 || ones > 1150 || ones + result.counts.at("000") != options.shots) {
        throw std::runtime_error("Stabilizer feed-forward distribution is incorrect");
    }
    if (result.counts.size() != 2 || result.counts.count("000") != 1 ||
        result.exactProbabilities || result.counts != runShots(feedForward, options).counts) {
        throw std::runtime_error("Stabilizer shot execution or repeatability failed");
    }

    const Circuit noisy{1, 1, {{GateOperation{Gate::I, {0}}}, {Measurement{0, 0}}}};
    options.shots = 20000;
    options.noise.bitFlip = 0.25;
    options.noise.phaseFlip = 0.1;
    options.noise.depolarizing = 0.2;
    options.noise.readoutZeroToOne = 0.1;
    options.noise.readoutOneToZero = 0.2;
    const auto noisyResult = runShots(noisy, options);
    expectFrequency(noisyResult, "1", 0.31, options.shots);
    auto vectorOptions = options;
    vectorOptions.backend = SimulationBackend::StateVector;
    if (noisyResult.counts != runShots(noisy, vectorOptions).counts) {
        throw std::runtime_error("Pauli and readout noise disagree between backends");
    }

    options.noise = {};
    expectFailure<std::invalid_argument>([&] {
        runShots({1, 0, {{GateOperation{Gate::T, {0}}}}}, options);
    });
    expectFailure<std::invalid_argument>([&] {
        runShots({1, 0, {{GateOperation{Gate::Rx, {0}, {}, {0.3}}}}}, options);
    });
    expectFailure<std::invalid_argument>([&] {
        runShots({2, 0, {{GateOperation{Gate::CP, {1}, {0}, {std::acos(-1.0) / 2}}}}}, options);
    });
    expectFailure<std::invalid_argument>([&] { runShots({StabilizerState::maxQubits + 1, 0}, options); });
    options.noise.phaseDamping = 0.1;
    expectFailure<std::invalid_argument>([&] { runShots(noisy, options); });
    options.noise.phaseDamping = 0;
    options.noise.amplitudeDamping = 0.1;
    expectFailure<std::invalid_argument>([&] { runShots(noisy, options); });
}

void testLargeStabilizer() {
    constexpr std::size_t width = 1024;
    Circuit ghz{width, 0, {{GateOperation{Gate::H, {0}}}}};
    for (Qubit qubit = 1; qubit < width; ++qubit) {
        ghz.instructions.push_back({GateOperation{Gate::CX, {qubit}, {qubit - 1}}});
    }
    ShotOptions options{32, 45};
    options.backend = SimulationBackend::Stabilizer;
    const auto start = std::chrono::steady_clock::now();
    const auto result = runShots(ghz, options);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    const std::string zero(width, '0'), one(width, '1');
    if (result.counts.size() != 2 || result.counts.at(zero) + result.counts.at(one) != options.shots) {
        throw std::runtime_error("Large stabilizer GHZ samples lost their correlation");
    }
    std::cout << width << "-qubit GHZ, " << options.shots << " shots: " << elapsed.count()
              << " ms, " << StabilizerState(width).storageBytes() << " bytes per tableau\n";
}

void testDensityUnitaryAndPartialTrace() {
    const Circuit circuit{3, 0, {{GateOperation{Gate::H, {0}}},
        {GateOperation{Gate::CU, {2}, {0}, {0.5, 0.3, -0.7, 0.2}}},
        {GateOperation{Gate::FSim, {1, 2}, {}, {0.4, 0.8}}},
        {GateOperation{Gate::QFT, {2, 0, 1}}}}};
    const auto pure = DensityMatrix::fromPureState(simulateStateVector(circuit));
    const auto density = simulateDensityMatrix(circuit);
    for (std::size_t row = 0; row < density.dimension(); ++row) {
        for (std::size_t col = 0; col < density.dimension(); ++col) {
            expectNear(density.element(row, col), pure.element(row, col));
        }
    }
    const auto reordered = density.reduced({2, 0});
    const auto index = [](std::size_t local) { return ((local & 1) << 2) | ((local >> 1) & 1); };
    for (std::size_t row = 0; row < reordered.dimension(); ++row) {
        for (std::size_t col = 0; col < reordered.dimension(); ++col) {
            expectNear(reordered.element(row, col), pure.element(index(row), index(col)) +
                                                   pure.element(index(row) | 2, index(col) | 2));
        }
    }
    expectNear(density.reduced({}).element(0, 0), 1);

    auto bell = simulateDensityMatrix({2, 0, {{GateOperation{Gate::H, {0}}},
                                              {GateOperation{Gate::CX, {1}, {0}}}}});
    const auto marginal = bell.reduced({0});
    expectNear(marginal.element(0, 0), 0.5);
    expectNear(marginal.element(1, 1), 0.5);
    expectNear(marginal.element(0, 1), 0);
    if (!bell.measure(0, 0.75) || !bell.measure(1, 0.25)) {
        throw std::runtime_error("Density-matrix measurement did not preserve Bell correlation");
    }
    expectNear(bell.probability(3), 1);
    expectNear(bell.element(0, 3), 0);

    expectFailure<std::invalid_argument>([&] { density.reduced({0, 0}); });
    expectFailure<std::out_of_range>([&] { density.element(8, 0); });
}

void testExactDensityNoise() {
    DensityMatrix density(1);
    density.apply({Gate::H, {0}});
    NoiseModel noise;
    noise.phaseFlip = 0.2;
    density.applyNoise(0, noise);
    expectNear(density.element(0, 1), 0.3);
    noise = {};
    noise.phaseDamping = 0.75;
    density.applyNoise(0, noise);
    expectNear(density.element(0, 1), 0.15);
    expectNear(density.probability(1), 0.5);

    density.clear();
    density.apply({Gate::X, {0}});
    noise = {};
    noise.bitFlip = 0.1;
    noise.depolarizing = 0.2;
    noise.amplitudeDamping = 0.25;
    density.applyNoise(0, noise);
    expectNear(density.probability(1), 0.615);
    expectNear(density.probability(0), 0.385);

    auto bell = simulateDensityMatrix({2, 0, {{GateOperation{Gate::H, {0}}},
                                              {GateOperation{Gate::CX, {1}, {0}}}}});
    noise = {};
    noise.amplitudeDamping = 0.36;
    bell.applyNoise(1, noise);
    expectNear(bell.probability(0), 0.5);
    expectNear(bell.probability(1), 0.18);
    expectNear(bell.probability(3), 0.32);
    expectNear(bell.element(0, 3), 0.4);
    bell.reset(1);
    expectNear(bell.probability(1), 0.5);
    expectNear(bell.probability(0), 0.5);
    expectNear(bell.element(0, 3), 0);
}

void testDensityShots() {
    const Circuit bell{2, 3, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {Measurement{0, 0}}, {Measurement{0, 2}}}};
    ShotOptions options{20000, 809};
    options.backend = SimulationBackend::DensityMatrix;
    options.noise.readoutZeroToOne = 0.1;
    options.noise.readoutOneToZero = 0.1;
    const auto noisy = runShots(bell, options);
    const auto& exact = noisy.exactProbabilities.value();
    expectNear(exact.at("000"), 0.41);
    expectNear(exact.at("101"), 0.41);
    expectNear(exact.at("001"), 0.09);
    expectNear(exact.at("100"), 0.09);
    if (exact.size() != 4 || noisy.counts.size() != 4) {
        throw std::runtime_error("Density readout changed an unwritten classical bit");
    }
    expectFrequency(noisy, "000", 0.41, options.shots);
    options.maxExactOutcomes = 3;
    const auto limited = runShots(bell, options);
    if (limited.exactProbabilities || limited.counts != noisy.counts) {
        throw std::runtime_error("Density readout cap changed the samples");
    }

    options.maxExactOutcomes = 4096;
    options.noise = {};
    const Circuit reset{2, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {Reset{0}}}};
    const auto resetResult = runShots(reset, options);
    expectNear(resetResult.exactProbabilities.value().at("00"), 0.5);
    expectNear(resetResult.exactProbabilities.value().at("10"), 0.5);

    const Circuit feedForward{2, 3, {{Measurement{0, 0}},
        {GateOperation{Gate::X, {1}}, Condition{0, true}},
        {Measurement{0, 1}}, {Measurement{1, 2}}}};
    options.noise.readoutZeroToOne = 1;
    options.noise.readoutOneToZero = 1;
    const auto dynamic = runShots(feedForward, options);
    expectFrequency(dynamic, "011", 1, options.shots);
    if (dynamic.exactProbabilities) {
        throw std::runtime_error("Dynamic density shots reported exact terminal probabilities");
    }

    const Circuit interference{2, 0, {{GateOperation{Gate::H, {0}}},
        {GateOperation{Gate::CX, {1}, {0}}}, {GateOperation{Gate::H, {1}}},
        {GateOperation{Gate::H, {0}}}}};
    options.noise = {0.12, 0.23, 0.17, 0.21, 0.28, 0.03, 0.04};
    const auto reference = runShots(interference, options).exactProbabilities.value();
    options.backend = SimulationBackend::StateVector;
    const auto trajectories = runShots(interference, options);
    for (const auto& [outcome, probability] : reference) {
        expectFrequency(trajectories, outcome, probability, options.shots);
    }
    options.backend = SimulationBackend::DensityMatrix;
    expectFailure<std::invalid_argument>([&] {
        runShots({DensityMatrix::maxQubits + 1, 0}, options);
    });
}

std::string basisLabel(std::size_t basis, std::size_t width) {
    std::string label(width, '0');
    for (std::size_t bit = 0; bit < width; ++bit) {
        if ((basis >> bit) & 1) {
            label[width - 1 - bit] = '1';
        }
    }
    return label;
}

void testMpsAgainstStateVector() {
    constexpr std::size_t width = 6;
    const std::vector<GateOperation> gates{
        {Gate::H, {0}}, {Gate::H, {3}}, {Gate::T, {5}}, {Gate::Sdg, {0}},
        {Gate::Ry, {5}, {}, {0.41}}, {Gate::Rz, {2}, {}, {-0.53}}, {Gate::Y, {2}},
        {Gate::CX, {0}, {5}}, {Gate::CZ, {3}, {0}}, {Gate::Swap, {1, 5}},
        {Gate::FSim, {4, 1}, {}, {0.41, -0.2}}, {Gate::RXY, {5, 1}, {}, {0.58}},
        {Gate::CU, {0}, {4}, {0.9, -0.4, 0.3, 0.2}}, {Gate::CCX, {3}, {5, 0}},
        {Gate::QFT, {5, 1, 3}}, {Gate::QFT, {5, 0, 3, 1}},
        {Gate::Carry, {5, 0, 3, 1}}, {Gate::Matchgate, {4, 2}, {}, {0.2, -0.3, 0.4, 0.1, 0.2, 0.3, 0.4}}
    };
    std::mt19937 random(606);
    for (unsigned run = 0; run < 12; ++run) {
        StateVector vector(width);
        MpsState mps(width);
        for (std::size_t step = 0; step < 24; ++step) {
            const auto& gate = gates[(run + step + random()) % gates.size()];
            vector.apply(gate);
            mps.apply(gate);
            if (step % 8 == 7) {
                const auto qubit = (run + step) % width;
                const auto draw = step == 7 ? 0.83 : 0.21;
                if (mps.measure(qubit, draw) != vector.measure(qubit, draw)) {
                    throw std::runtime_error("MPS and state vector collapsed to different branches");
                }
            }
            for (std::size_t index = 0; index < vector.amplitudes().size(); ++index) {
                expectNear(mps.amplitude(basisLabel(index, width)), vector.amplitudes()[index]);
            }
        }
        expectNear(mps.statistics().discardedWeight, 0);
    }
}

void testMpsRank64Entanglement() {
    constexpr std::size_t width = 12;
    MpsState mps(width);
    StateVector vector(width);
    const auto apply = [&](const GateOperation& gate) {
        mps.apply(gate);
        vector.apply(gate);
    };
    for (std::size_t i = 0; i < 6; ++i) {
        apply({Gate::H, {i}});
        apply({Gate::CX, {i + 6}, {i}});
    }
    apply({Gate::Rz, {3}, {}, {0.731}});
    if (mps.statistics().peakBondDimension != 64)
        throw std::runtime_error("MPS did not represent the rank-64 cut");
    expectNear(mps.statistics().discardedWeight, 0);
    for (std::size_t index = 0; index < vector.amplitudes().size(); ++index)
        expectNear(mps.amplitude(basisLabel(index, width)), vector.amplitudes()[index]);
}

void testMpsTruncationAndShots() {
    const Circuit bell{2, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}}}};
    ShotOptions options{1024, 23};
    options.backend = SimulationBackend::Mps;
    const auto exact = runShots(bell, options);
    if (exact.mpsStatistics.value().peakBondDimension != 2 || exact.counts.size() != 2 ||
        exact.counts.at("00") + exact.counts.at("11") != options.shots ||
        exact.counts != runShots(bell, options).counts || exact.exactProbabilities) {
        throw std::runtime_error("MPS Bell shots, statistics, or seeded repeatability failed");
    }
    expectNear(exact.mpsStatistics.value().discardedWeight, 0);
    options.mps.maxBondDimension = 1;
    const auto cut = runShots(bell, options);
    expectNear(cut.mpsStatistics.value().discardedWeight, 0.5);
    if (cut.mpsStatistics.value().peakBondDimension != 1 || cut.counts.size() != 1 ||
        cut.counts.begin()->second != options.shots) {
        throw std::runtime_error("MPS bond cap did not truncate and normalize the state");
    }

    MpsState threshold(2, {8, 0.02});
    threshold.apply({Gate::Ry, {0}, {}, {0.2}});
    threshold.apply({Gate::CX, {1}, {0}});
    expectNear(threshold.amplitude("00"), 1);
    expectNear(threshold.amplitude("11"), 0);
    expectNear(threshold.statistics().discardedWeight, std::pow(std::sin(0.1), 2));

    const Circuit dynamic{2, 3, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {Measurement{0, 0}}, {Reset{1}, Condition{0, true}}, {Measurement{1, 1}},
        {GateOperation{Gate::X, {0}}, Condition{0, false}}, {Measurement{0, 2}}}};
    options.mps = {};
    const auto dynamicResult = runShots(dynamic, options);
    if (dynamicResult.counts.size() != 2 ||
        dynamicResult.counts.at("100") + dynamicResult.counts.at("101") != options.shots) {
        throw std::runtime_error("MPS reset or feed-forward failed");
    }

    options.shots = 20000;
    options.noise = {0.12, 0.23, 0.17, 0.21, 0.28, 0.03, 0.04};
    const Circuit noisy{2, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {GateOperation{Gate::Ry, {1}, {}, {0.53}}}, {GateOperation{Gate::H, {0}}}}};
    const auto trajectories = runShots(noisy, options);
    options.backend = SimulationBackend::DensityMatrix;
    const auto reference = runShots(noisy, options).exactProbabilities.value();
    for (const auto& [outcome, probability] : reference) {
        expectFrequency(trajectories, outcome, probability, options.shots);
    }
    expectFailure<std::invalid_argument>([] { MpsState state(1, {0, 0}); });
    expectFailure<std::invalid_argument>([] { MpsState state(1, {1, 1}); });
    expectFailure<std::invalid_argument>([] {
        MpsState(6).apply({Gate::PhaseOracle, {0, 1, 2, 3, 4, 5}});
    });
    expectFailure<std::invalid_argument>([] {
        MpsState(3).apply({Gate::CX, {1}, {1}});
    });
}

void testLargeMps() {
    constexpr std::size_t width = 128;
    Circuit circuit{width, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::T, {0}}}}};
    for (Qubit qubit = 1; qubit < width; ++qubit) {
        circuit.instructions.push_back({GateOperation{Gate::CX, {qubit}, {qubit - 1}}});
    }
    ShotOptions options{32, 906};
    options.backend = SimulationBackend::Mps;
    const auto start = std::chrono::steady_clock::now();
    const auto result = runShots(circuit, options);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    if (result.mpsStatistics.value().peakBondDimension != 2 || result.counts.size() != 2 ||
        result.counts.at(std::string(width, '0')) + result.counts.at(std::string(width, '1')) != options.shots) {
        throw std::runtime_error("Large MPS circuit lost its correlation");
    }
    MpsState state(width);
    for (const auto& instruction : circuit.instructions) {
        state.apply(std::get<GateOperation>(instruction.operation));
    }
    expectNear(state.amplitude(std::string(width, '1')),
               std::polar(std::sqrt(0.5), std::acos(-1.0) / 4));
    std::cout << width << "-qubit MPS with a T gate, " << options.shots << " shots: "
              << elapsed.count() << " ms, " << state.storageBytes() << " bytes\n";
}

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

void verifyUnitary(const GateOperation& operation, std::size_t width) {
    const auto dimension = std::size_t{1} << width;
    std::vector<std::vector<StateVector::Amplitude>> columns;
    for (std::size_t col = 0; col < dimension; ++col) {
        StateVector state(width);
        for (Qubit q = 0; q < width; ++q) {
            if ((col >> q) & 1) {
                state.apply({Gate::X, {q}});
            }
        }
        state.apply(operation);
        columns.push_back(state.amplitudes());
    }
    for (std::size_t col = 0; col < dimension; ++col) {
        for (std::size_t other = 0; other <= col; ++other) {
            StateVector::Amplitude inner{};
            for (std::size_t row = 0; row < dimension; ++row) {
                inner += std::conj(columns[other][row]) * columns[col][row];
            }
            expectNear(inner, other == col ? 1 : 0);
        }
    }
}

void compareStabilizerDistributions(const StateVector& vector, const StabilizerState& tableau,
                                    std::size_t width) {
    for (std::size_t basis = 0; basis < vector.amplitudes().size(); ++basis) {
        auto branch = tableau;
        double weight = 1;
        for (Qubit q = 0; q < width && weight > 0; ++q) {
            auto alternate = branch;
            const auto first = branch.measure(q, 0.125);
            const auto second = alternate.measure(q, 0.875);
            const bool expected = ((basis >> q) & 1) != 0;
            if (first == second) {
                weight = expected == first ? weight : 0;
            } else {
                weight *= 0.5;
                if (expected != first) {
                    branch = std::move(alternate);
                }
            }
        }
        expectNear(weight, vector.probability(basis));
    }
}

void testGateCompatibilityAndCatalog() {
    std::set<std::string> names;
    std::size_t mpsChecks = 0;
    std::size_t stabilizerChecks = 0;
    for (const auto& definition : gateCatalog()) {
        if (!names.insert(definition.name).second || &gateDefinition(definition.gate) != &definition) {
            throw std::runtime_error("Duplicate gate or inconsistent catalog lookup");
        }
        try {
            const auto probe = catalogProbe(definition, false);
            const auto width = probe.targets.size() + probe.controls.size();
            verifyUnitary(probe, width);
            const bool mpsSupported = gateCompatibility(SimulationBackend::Mps, probe, width).supported;
            StateVector vector(width);
            DensityMatrix density(width);
            MpsState mps(width);
            const auto apply = [&](const GateOperation& operation) {
                vector.apply(operation);
                density.apply(operation);
                if (mpsSupported) {
                    mps.apply(operation);
                }
            };
            for (Qubit q = 0; q < width; ++q) {
                apply({Gate::Ry, {q}, {}, {0.41 + 0.17 * q}});
                apply({Gate::P, {q}, {}, {0.5 - 0.13 * q}});
                if (q > 0) {
                    apply({Gate::CX, {q}, {q - 1}});
                }
            }
            if (!gateCompatibility(SimulationBackend::StateVector, probe, width).supported ||
                !gateCompatibility(SimulationBackend::DensityMatrix, probe, width).supported) {
                throw std::runtime_error("Universal qubit backend rejected its catalog probe");
            }
            apply(probe);
            const auto reference = DensityMatrix::fromPureState(vector);
            for (std::size_t row = 0; row < density.dimension(); ++row) {
                if (mpsSupported) {
                    expectNear(mps.amplitude(basisLabel(row, width)), vector.amplitudes()[row]);
                }
                for (std::size_t col = 0; col < density.dimension(); ++col) {
                    expectNear(density.element(row, col), reference.element(row, col));
                }
            }
            mpsChecks += mpsSupported;

            const auto clifford = catalogProbe(definition, true);
            const auto cliffordWidth = clifford.targets.size() + clifford.controls.size();
            if (gateCompatibility(SimulationBackend::Stabilizer, clifford, cliffordWidth).supported) {
                for (unsigned round = 0; round < 3; ++round) {
                    StateVector cliffordVector(cliffordWidth);
                    StabilizerState tableau(cliffordWidth);
                    const auto paired = [&](const GateOperation& operation) {
                        cliffordVector.apply(operation);
                        tableau.apply(operation);
                    };
                    for (Qubit q = 0; q < cliffordWidth; ++q) {
                        if ((q + round) % 2 == 0) {
                            paired({Gate::X, {q}});
                        }
                        paired({Gate::H, {q}});
                        if ((q + round) % 3 != 0) {
                            paired({Gate::S, {q}});
                        }
                        if (q > 0) {
                            paired({Gate::CX, {q}, {q - 1}});
                        }
                    }
                    paired(clifford);
                    for (Qubit q = 0; q < cliffordWidth; ++q) {
                        if ((q + round) % 3 == 0) {
                            paired({Gate::H, {q}});
                        } else if ((q + round) % 3 == 1) {
                            paired({Gate::Sdg, {q}});
                            paired({Gate::H, {q}});
                        }
                    }
                    compareStabilizerDistributions(cliffordVector, tableau, cliffordWidth);
                }
                ++stabilizerChecks;
            }
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string(definition.name) + ": " + error.what());
        }
    }
    if (names.size() != 101 || mpsChecks != names.size() || stabilizerChecks < 40) {
        throw std::runtime_error("Unexpected qubit gate compatibility coverage");
    }
    std::cout << "Verified " << names.size() << " qubit gate entries, " << mpsChecks
              << " MPS probes, and " << stabilizerChecks << " stabilizer probes\n";
}

void testSpecificCompatibility() {
    const auto pi = std::acos(-1.0);
    const GateOperation t{Gate::T, {0}};
    if (gateCompatibility(SimulationBackend::Stabilizer, t, 1).supported ||
        gateCompatibility(SimulationBackend::Stabilizer, t, 1).rejection.empty() ||
        gateCompatibility(SimulationBackend::DensityMatrix, t, DensityMatrix::maxQubits + 1).supported ||
        gateCompatibility(SimulationBackend::Mps, {Gate::CX, {1}, {1}}, 2).supported) {
        throw std::runtime_error("Gate capability check failed to reject an invalid operation");
    }

    const GateOperation controlledFullTurn{Gate::CRx, {1}, {0}, {2 * pi}};
    if (!gateCompatibility(SimulationBackend::Stabilizer, controlledFullTurn, 2).supported ||
        !gateCompatibility(SimulationBackend::Stabilizer, {Gate::QFT, {0}}, 1).supported ||
        gateCompatibility(SimulationBackend::Stabilizer, {Gate::QFT, {0, 1}}, 2).supported) {
        throw std::runtime_error("Parameterized Clifford capability was classified incorrectly");
    }
    const Circuit conditionalPhase{2, 0, {{GateOperation{Gate::H, {0}}},
        {controlledFullTurn}, {GateOperation{Gate::H, {0}}}}};
    ShotOptions shotOptions{32, 71};
    shotOptions.backend = SimulationBackend::Stabilizer;
    expectFrequency(runShots(conditionalPhase, shotOptions), "01", 1, 32);

    MpsState wide(26);
    const GateOperation inverse{Gate::InverseQFT, {0, 2, 4, 6, 25}};
    const GateOperation forward{Gate::QFT, inverse.targets};
    wide.apply({Gate::X, {25}});
    wide.apply(forward);
    wide.apply(inverse);
    expectNear(wide.amplitude("10000000000000000000000000"), 1);
}

void testFoundationalAlgorithms() {
    namespace a = qubitica::algorithms;
    const ShotOptions options{256, 801};
    const auto probability = [&](const Circuit& circuit, const std::string& outcome) {
        return runShots(circuit, options).exactProbabilities.value().at(outcome);
    };
    for (const auto first : {false, true}) {
        for (const auto second : {false, true}) {
            expectNear(probability(a::deutsch(first, second), first == second ? "0" : "1"), 1);
        }
    }
    expectNear(probability(a::deutschJozsa(3, {0, 2, 4, 6}), "001"), 1);
    expectNear(probability(a::deutschJozsa(3, {}), "000"), 1);
    expectNear(probability(a::bernsteinVazirani(5, 21), "10101"), 1);
    expectFailure<std::invalid_argument>([] { a::deutschJozsa(3, {0, 1}); });

    const auto simon = runShots(a::simon({0, 1, 2, 3, 1, 0, 3, 2}), options);
    const auto& support = simon.exactProbabilities.value();
    if (support.size() != 4) {
        throw std::runtime_error("Simon oracle produced the wrong Fourier support");
    }
    std::vector<std::size_t> equations;
    for (const auto& [outcome, weight] : support) {
        expectNear(weight, 0.25);
        equations.push_back(std::stoul(outcome, nullptr, 2));
    }
    if (a::recoverSimonPeriod(3, equations) != 5 ||
        a::recoverSimonPeriod(3, {0, 2}).has_value() ||
        a::recoverSimonPeriod(3, {1, 2, 4}) != 0) {
        throw std::runtime_error("Simon linear solver returned an incorrect period");
    }

    const auto pi = std::acos(-1.0);
    const auto qft = simulateStateVector(a::fourier(3, 1));
    const auto full = simulateStateVector(a::fourier(3, 1, 2));
    const auto approx = simulateStateVector(a::fourier(3, 1, 0));
    for (std::size_t basis = 0; basis < 8; ++basis) {
        expectNear(qft.amplitudes()[basis], std::polar(std::sqrt(0.125), pi * basis / 4));
        expectNear(full.amplitudes()[basis], qft.amplitudes()[basis]);
        expectNear(approx.amplitudes()[basis], ((basis & 4) ? -1 : 1) * std::sqrt(0.125));
    }
    expectNear(probability(a::phaseEstimation(4, 11.0 / 16), "1011"), 1);
    expectNear(probability(a::grover(2, {2}), "10"), 1);
    expectNear(probability(a::amplitudeAmplification(0.25, 1), "1"), 1);

    const auto estimate = std::pow(std::sin(pi / 8), 2);
    const auto output = runShots(a::amplitudeEstimation(3, estimate), options);
    expectNear(output.exactProbabilities.value().at("001"), 0.5);
    expectNear(output.exactProbabilities.value().at("111"), 0.5);
    expectNear(a::amplitudeFromPhaseBin(3, 7), estimate);
    const auto count = runShots(a::quantumCounting(2, {1, 3}, 3), options);
    expectNear(count.exactProbabilities.value().at("010"), 0.5);
    expectNear(count.exactProbabilities.value().at("110"), 0.5);
    expectNear(4 * a::amplitudeFromPhaseBin(3, 2), 2);
}

void testProtocolAlgorithms() {
    namespace a = qubitica::algorithms;
    const ShotOptions options{1024, 803};
    const auto teleported = runShots(a::teleportation(1.03, -0.74), options);
    if (teleported.counts.size() != 4) {
        throw std::runtime_error("Teleportation lost a Bell measurement branch");
    }
    for (const auto& [outcome, count] : teleported.counts) {
        if (outcome.front() != '0' || count == 0) {
            throw std::runtime_error("Teleported state differs from the input");
        }
    }
    for (std::size_t message = 0; message < 4; ++message) {
        expectFrequency(runShots(a::superdenseCoding(message), options), basisLabel(message, 2),
                        1, options.shots);
    }
    for (const auto basis : {a::Basis::X, a::Basis::Z}) {
        expectFrequency(runShots(a::bb84Round(true, basis, basis), options), "1", 1, options.shots);
        const auto swapping = runShots(a::entanglementSwapping(basis), options);
        if (swapping.counts.size() != 8) {
            throw std::runtime_error("Entanglement swapping lost a measurement branch");
        }
        for (const auto& [outcome, count] : swapping.counts) {
            if (outcome[0] != outcome[1] || count == 0) {
                throw std::runtime_error("Entanglement swapping did not entangle the endpoints");
            }
        }
    }
    const auto ideal = a::bb84(2048, 803);
    const auto intercepted = a::bb84(4096, 803, true);
    if (ideal.aliceKey != ideal.bobKey || ideal.errors != 0 || ideal.aliceKey.size() < 800 ||
        intercepted.aliceKey.size() < 1600) {
        throw std::runtime_error("BB84 sifting failed");
    }
    const auto qber = static_cast<double>(intercepted.errors) / intercepted.aliceKey.size();
    if (qber < 0.21 || qber > 0.29) {
        throw std::runtime_error("BB84 intercept/resend error rate was not approximately one quarter");
    }

    for (const bool phaseFlip : {false, true}) {
        for (Qubit wire = 0; wire < 3; ++wire) {
            expectFrequency(runShots(a::repetitionCode(phaseFlip, 1.13, 0.72, wire), options),
                            "0", 1, options.shots);
        }
    }
}

void testHamiltonianAlgorithms() {
    namespace a = qubitica::algorithms;
    const std::vector<a::HamiltonianTerm> terms{{0.7, {{0, Pauli::X}}}, {-0.4, {{0, Pauli::Z}}}};
    const double time = 0.8;
    const auto magnitude = std::hypot(0.7, 0.4);
    const StateVector::Amplitude expectedZero{std::cos(time * magnitude),
                                             0.4 * std::sin(time * magnitude) / magnitude};
    const StateVector::Amplitude expectedOne{0, -0.7 * std::sin(time * magnitude) / magnitude};
    const auto error = [&](a::ProductFormula formula, std::size_t steps) {
        const auto state = simulateStateVector(a::hamiltonianEvolution(1, terms, time, steps, formula));
        return std::abs(state.amplitudes()[0] - expectedZero) +
               std::abs(state.amplitudes()[1] - expectedOne);
    };
    const auto first = error(a::ProductFormula::First, 4);
    const auto second = error(a::ProductFormula::Second, 4);
    const auto fourth = error(a::ProductFormula::Fourth, 4);
    if (!(first < error(a::ProductFormula::First, 1) && fourth < second && second < first &&
          fourth < 1e-4)) {
        throw std::runtime_error("Hamiltonian product formulas did not converge as expected");
    }
    const auto state = simulateStateVector(a::hamiltonianEvolution(2,
        {{1, {{1, Pauli::Y}, {0, Pauli::X}}}}, time, 1, a::ProductFormula::First));
    expectNear(state.amplitudes()[0], std::cos(time));
    expectNear(state.amplitudes()[3], std::sin(time));
}

void testNumberTheoryAlgorithms() {
    namespace a = qubitica::algorithms;
    const auto orderFour = runShots(a::orderFinding(2, 15, 5), {256, 823});
    for (const auto* bin : {"00000", "01000", "10000", "11000"}) {
        expectNear(orderFour.exactProbabilities.value().at(bin), 0.25);
    }
    if (a::recoverOrder(2, 15, 5, {0, 16, 24}) != 4 ||
        a::recoverOrder(2, 15, 5, {0, 16}).has_value()) {
        throw std::runtime_error("Continued-fraction recovery failed for a power-of-two order");
    }

    const auto orderSix = runShots(a::orderFinding(2, 21, 9), {512, 827});
    std::vector<std::size_t> strongest;
    for (const auto& [outcome, weight] : orderSix.exactProbabilities.value()) {
        if (weight > 0.05) {
            strongest.push_back(std::stoul(outcome, nullptr, 2));
        }
    }
    if (a::recoverOrder(2, 21, 9, strongest) != 6) {
        throw std::runtime_error("Modular permutation or order recovery failed for order six");
    }

    const auto fifteen = a::shorFactor(15, 2, 128, 829);
    const auto twentyOne = a::shorFactor(21, 2, 256, 831);
    if (!fifteen || fifteen->first != 3 || fifteen->second != 5 ||
        !twentyOne || twentyOne->first != 3 || twentyOne->second != 7 ||
        a::shorFactor(15, 14, 128, 829).has_value()) {
        throw std::runtime_error("Shor factoring failed or accepted an unhelpful base");
    }
    expectFailure<std::invalid_argument>([] { a::orderFinding(3, 15, 6); });
}

void testVariationalCatalog() {
    namespace a = qubitica::algorithms;
    const auto pi = std::acos(-1.0);
    const std::vector<a::HamiltonianTerm> z{{1, {{0, Pauli::Z}}}};
    const auto ground = a::vqe(1, z, {0, 0});
    expectNear(ground.objective, -1);
    expectNear(simulateStateVector(ground.circuit).probability(1), 1);
    const auto excited = a::deflatedVqe(1, z, ground.circuit, 3, {pi, 0});
    expectNear(excited.objective, 1);

    const auto excitation = a::singleExcitationVqe({{1, {{0, Pauli::X}, {1, Pauli::X}}}});
    expectNear(excitation.objective, -1);
    const auto prepared = simulateStateVector(excitation.circuit);
    expectNear(prepared.probability(1) + prepared.probability(2), 1);
    expectNear(a::maxCut(2, {{0, 1, 1}}, {0.5, 0.4}).objective, 1);
    expectNear(a::maxSat(1, {{{0, true}}}, {1, 0.4}).objective, 1);
    expectFailure<std::invalid_argument>([] { a::qaoa(2, {0, 1}, {0, 0}); });

    const std::vector<a::Features> features{{0}, {0.1}, {pi - 0.1}, {pi}};
    const auto kernel = a::kernelMatrix(features);
    expectNear(kernel[0][0], 1);
    expectNear(kernel[0][3], 0);
    expectNear(kernel[0][1], std::pow(std::cos(0.05), 2));
    expectNear(a::fidelityKernel(features[1], features[0]), kernel[0][1]);
    if (a::quantumNearestNeighbor(features, {pi - 0.08}) != 2) {
        throw std::runtime_error("Quantum nearest neighbor returned the wrong datum");
    }
    const auto labels = a::kernelKMeans(features, 2, 10);
    if (labels[0] != labels[1] || labels[2] != labels[3] || labels[0] == labels[2]) {
        throw std::runtime_error("Quantum kernel k-means returned the wrong partition");
    }
    const auto classifier = a::trainBinaryClassifier({{pi / 2}, {3 * pi / 2}}, {false, true}, {0, 0});
    expectNear(classifier.objective, 0);
    expectNear(simulateStateVector(a::quantumNeuralNetwork({3 * pi / 2}, classifier.parameters))
                   .probability(1), 1);
}

double stateFidelity(const StateVector& a, const StateVector& b) {
    StateVector::Amplitude value{};
    for (std::size_t basis = 0; basis < a.amplitudes().size(); ++basis) {
        value += std::conj(a.amplitudes()[basis]) * b.amplitudes()[basis];
    }
    return std::norm(value);
}

void testErrorCorrectionCatalog() {
    namespace a = qubitica::algorithms;
    const auto pi = std::acos(-1.0);
    for (const auto code : {a::QuantumCode::FiveQubit, a::QuantumCode::Steane, a::QuantumCode::ShorNine}) {
        const auto expected = a::encode(code, 1.21, -0.76);
        const auto clean = a::correct(code, expected, 77);
        if (clean.syndrome != 0 || clean.correction) {
            throw std::runtime_error("Clean codeword yielded a nonzero syndrome");
        }
        for (Qubit wire = 0; wire < expected.qubits(); ++wire) {
            for (const auto axis : {Pauli::X, Pauli::Y, Pauli::Z}) {
                auto damaged = expected;
                applyStabilizer(damaged, {{wire, axis}});
                const auto recovered = a::correct(code, damaged, 92);
                if (recovered.syndrome == 0 || !recovered.correction) {
                    throw std::runtime_error("Code did not detect a single Pauli error");
                }
                expectNear(stateFidelity(expected, recovered.state), 1);
            }
        }
    }
    const auto code = a::QuantumCode::Steane;
    auto steane = a::encode(code, 0, 0);
    a::steaneTransversal(steane, Gate::H);
    expectNear(stateFidelity(steane, a::encode(code, pi / 2, 0)), 1);
    a::steaneTransversal(steane, Gate::S);
    expectNear(stateFidelity(steane, a::encode(code, pi / 2, pi / 2)), 1);
    const auto control = a::encode(code, pi, 0);
    const auto zero = a::encode(code, 0, 0);
    std::vector<StateVector::Amplitude> joint(1 << 14);
    for (std::size_t left = 0; left < 128; ++left) {
        for (std::size_t right = 0; right < 128; ++right) {
            joint[(right << 7) | left] = control.amplitudes()[left] * zero.amplitudes()[right];
        }
    }
    auto encoded = StateVector::fromAmplitudes(14, std::move(joint));
    a::steaneTransversalCnot(encoded, 0, 7);
    for (std::size_t left = 0; left < 128; ++left) {
        for (std::size_t right = 0; right < 128; ++right) {
            expectNear(encoded.amplitudes()[(right << 7) | left],
                       control.amplitudes()[left] * control.amplitudes()[right]);
        }
    }
    const auto injected = runShots(a::magicStateInjection(1.31, -0.49), {256, 303});
    if (injected.counts.size() != 2 || injected.counts.at("00") + injected.counts.at("01") != 256) {
        throw std::runtime_error("Magic-state injection failed a correction branch");
    }
}

void testAdvancedSearchCatalog() {
    namespace a = qubitica::algorithms;
    for (std::size_t depth = 0; depth <= 3; ++depth) {
        const auto result = runShots(a::fixedPointGrover(3, {1, 7}, depth), {128, 12});
        const auto& exact = result.exactProbabilities.value();
        expectNear(exact.at("001") + exact.at("111"),
                   1 - std::pow(0.75, std::pow(3, depth)));
    }
    const std::vector<double> table{3, -4, 8, 2, 19, 11, 6};
    const auto minimum = a::quantumExtremum(table, a::Extremum::Minimum, 64, 12);
    const auto maximum = a::quantumExtremum(table, a::Extremum::Maximum, 64, 12);
    if (minimum.index != 1 || minimum.value != -4 || maximum.index != 4 ||
        maximum.value != 19 || minimum.oracleQueries != 64 || maximum.oracleQueries != 64) {
        throw std::runtime_error("Threshold search did not find the expected extrema");
    }
}

void testQuantumWalkCatalog() {
    namespace a = qubitica::algorithms;
    const ShotOptions options{128, 391};
    const auto first = runShots(a::discreteCycleWalk(3, 0, 1), options).exactProbabilities.value();
    expectNear(first.at("001"), 0.5);
    expectNear(first.at("111"), 0.5);
    const auto second = runShots(a::discreteCycleWalk(3, 0, 2), options).exactProbabilities.value();
    expectNear(second.at("000"), 0.5);
    expectNear(second.at("010"), 0.25);
    expectNear(second.at("110"), 0.25);

    const double t = 0.6;
    const auto graph = simulateStateVector(a::continuousGraphWalk(7, {{1, 6, 1.25}}, 1, t, 4));
    expectNear(graph.amplitudes()[1], std::cos(1.25 * t));
    expectNear(graph.amplitudes()[6], StateVector::Amplitude{0, -std::sin(1.25 * t)});
    for (const auto idle : {0U, 2U, 3U, 4U, 5U, 7U}) {
        expectNear(graph.probability(idle), 0);
    }
    const auto search = simulateStateVector(a::completeGraphWalkSearch(2, 3, 128));
    if (search.probability(3) < 0.999) {
        throw std::runtime_error("Complete-graph quantum walk did not find the marked vertex");
    }
}

void testAmplitudeApplications() {
    namespace a = qubitica::algorithms;
    const auto ml = a::maximumLikelihoodAmplitude(a::sampleAmplitude(0.273, {0, 1, 2, 4, 8}, 2048, 91));
    const auto adaptive = a::iterativeAmplitude(0.273, 4096, 5, 0.01, 91);
    if (std::abs(ml - 0.273) > 0.005 || adaptive.lower > 0.273 || adaptive.upper < 0.273 ||
        adaptive.upper - adaptive.lower > 0.005 ||
        adaptive.trials.back().iterations <= adaptive.trials.front().iterations) {
        throw std::runtime_error("Amplitude estimators failed to resolve a known probability");
    }
    expectNear(a::maximumLikelihoodAmplitude({{0, 100, 0}}), 0);
    expectNear(a::maximumLikelihoodAmplitude({{0, 100, 100}}), 1);
    const std::vector<double> table{0.1, 0.2, 0.3, 0.6};
    for (std::size_t power = 0; power < 4; ++power) {
        const auto result = runShots(a::expectationAmplification(table, power), {64, 27});
        const auto theta = std::asin(std::sqrt(0.3));
        expectNear(result.exactProbabilities.value().at("1"),
                   std::pow(std::sin((2 * power + 1) * theta), 2));
    }
    if (std::abs(a::quantumMean(table, 2048, 384) - 0.3) > 0.006 ||
        std::abs(a::quantumTailRisk({3, 0, 4, 1}, 3, 2048, 384) - 0.5) > 0.006 ||
        std::abs(a::quantumCallPrice({8, 10, 12, 14}, 10, 0.9, 2048, 384) - 1.35) > 0.024) {
        throw std::runtime_error("A sampled amplitude application missed its analytical reference");
    }
    expectFailure<std::invalid_argument>([] { a::maximumLikelihoodAmplitude({{0, 100, 101}}); });
    expectFailure<std::invalid_argument>([] { a::expectationAmplification({0, 1, 0.5}, 0); });
}

void testCommunicationAndNetworking() {
    namespace a = qubitica::algorithms;
    const auto b92 = a::b92(4096, 707);
    if (b92.aliceKey.size() < 850 || b92.aliceKey.size() > 1200 || b92.aliceKey != b92.bobKey) {
        throw std::runtime_error("B92 conclusive rounds failed sifting");
    }
    const auto ideal = a::sixStateQkd(4096, 707);
    const auto intercepted = a::sixStateQkd(8192, 707, true);
    const auto errors = static_cast<double>(intercepted.errors) / intercepted.aliceKey.size();
    if (ideal.aliceKey.size() < 1100 || ideal.aliceKey != ideal.bobKey ||
        std::abs(errors - 1.0 / 3) > 0.035) {
        throw std::runtime_error("Six-state QKD produced an unexpected error rate");
    }
    const auto bell = a::e91(4096, 707);
    if (std::abs(bell.chsh - 2 * std::sqrt(2.0)) > 0.1 || bell.key.errors != 0 ||
        bell.key.aliceKey.size() != 4096 || bell.key.aliceKey != bell.key.bobKey) {
        throw std::runtime_error("E91 failed its Bell inequality or shared key check");
    }

    const ShotOptions shots{256, 63};
    for (const bool secret : {false, true}) {
        for (const auto& y : {std::vector<Qubit>{}, std::vector<Qubit>{0, 2}}) {
            const auto result = runShots(a::ghzSecretSharing(secret, y), shots);
            if (result.counts.size() != 4) {
                throw std::runtime_error("Secret sharing did not leave random individual shares");
            }
            for (const auto& [label, count] : result.counts) {
                const bool parity = ((label[0] == '1') != (label[1] == '1')) != (label[2] == '1');
                if (parity != (secret != !y.empty()) || count == 0) {
                    throw std::runtime_error("GHZ share parity could not reconstruct the secret");
                }
            }
        }
    }
    for (const auto basis : {a::Basis::X, a::Basis::Z}) {
        const auto result = runShots(a::quantumRepeater(3, basis), shots);
        for (const auto& [label, count] : result.counts) {
            if (label.front() != label.back() || count == 0) {
                throw std::runtime_error("Multi-hop repeater failed endpoint correlation");
            }
        }
    }
    const auto cluster = runShots(a::clusterRotation(0.82, -0.43, 1.12), shots);
    if (cluster.counts.size() != 2 || cluster.counts.at("00") + cluster.counts.at("01") != 256) {
        throw std::runtime_error("Cluster rotation did not match the desired gate on both branches");
    }

    const auto result = a::purifyWernerPair(0.8);
    const auto other = 0.2 / 3;
    const auto success = 0.8 * 0.8 + 2 * 0.8 * other + 5 * other * other;
    expectNear(result.success, success);
    expectNear(result.fidelity, (0.8 * 0.8 + other * other) / success);
    const auto distilled = a::distillWernerPairs(0.8, 3);
    if (distilled.fidelity <= result.fidelity || distilled.success >= result.success) {
        throw std::runtime_error("Repeated distillation did not trade yield for fidelity");
    }
    expectNear(a::purifyWernerPair(1).fidelity, 1);
}

void testLinearSystemsCatalog() {
    namespace a = qubitica::algorithms;
    const auto solved = a::solveHhl({1.5, 0.5, 1.5}, {1, 0}, 4);
    expectNear(solved.solutionState[0], 3 / std::sqrt(10.0));
    expectNear(solved.solutionState[1], -1 / std::sqrt(10.0));
    expectNear(solved.successProbability, 0.625);
    const auto diagonal = a::solveHhl({1, 0, 2}, {1, -1}, 4);
    expectNear(diagonal.solutionState[0], 2 / std::sqrt(5.0));
    expectNear(diagonal.solutionState[1], -1 / std::sqrt(5.0));
    expectFailure<std::invalid_argument>([] { a::solveHhl({1, 2, 1}, {1, 0}, 4); });
    expectFailure<std::invalid_argument>([] { a::solveHhl({1, 0, 300}, {1, 0}, 4); });
}

void testDecoderCatalog() {
    namespace a = qubitica::algorithms;
    const std::vector<a::DecoderEdge> weighted{{0,1,5}, {0,2,1}, {1,3,1},
                                               {2,3,5}, {0,3,10}, {1,2,10}};
    const auto optimum = a::matchingDecode(4, weighted, {true, true, true, true});
    if (!optimum.satisfied || optimum.faults != std::vector<bool>{false,true,true,false,false,false}) {
        throw std::runtime_error("Matching did not take the globally optimal defect pairing");
    }
    const std::vector<a::DecoderEdge> line{{0,1}, {1,2}, {2,3}};
    for (const auto& answer : {a::matchingDecode(4, line, {true,false,false,false}, {false,false,false,true}),
                               a::unionFindDecode(4, line, {true,false,false,false}, {false,false,false,true})}) {
        if (!answer.satisfied || answer.faults != std::vector<bool>{true,true,true}) {
            throw std::runtime_error("Decoder did not connect an odd cluster to a boundary");
        }
    }
    if (a::matchingDecode(4, line, {true,false,false,false}).satisfied ||
        a::unionFindDecode(4, line, {true,false,false,false}).satisfied) {
        throw std::runtime_error("Decoder accepted an odd closed syndrome");
    }
    const auto bp = a::beliefPropagationDecode({{0,1}, {1,2}}, {true,true}, {0.05,0.05,0.05}, 20);
    if (!bp.satisfied || bp.faults != std::vector<bool>{false,true,false}) {
        throw std::runtime_error("Belief propagation did not recover the most probable fault");
    }
    if (a::beliefPropagationDecode({{}, {0}}, {true,false}, {0.1}, 3).satisfied) {
        throw std::runtime_error("Belief propagation accepted an impossible check");
    }

    const auto toric = a::toricLattice(3);
    if (toric.primalEdges.size() != 18 || toric.faceChecks.size() != 9 ||
        toric.vertexChecks.size() != 9) {
        throw std::runtime_error("Toric lattice dimensions are incorrect");
    }
    for (const auto& star : toric.vertexChecks) {
        for (const auto& face : toric.faceChecks) {
            unsigned overlap = 0;
            for (const auto left : star) {
                for (const auto right : face) {
                    overlap += left.qubit == right.qubit;
                }
            }
            if (overlap % 2 != 0) {
                throw std::runtime_error("Toric stabilizer generators do not commute");
            }
        }
    }
    for (const auto* graph : {&toric.primalEdges, &toric.dualEdges}) {
        for (std::size_t edge = 0; edge < graph->size(); ++edge) {
            std::vector<bool> fault(graph->size());
            fault[edge] = true;
            const auto syndrome = a::graphSyndrome(9, *graph, fault);
            const auto answer = a::matchingDecode(9, *graph, syndrome);
            const auto grown = a::unionFindDecode(9, *graph, syndrome);
            if (!answer.satisfied || !grown.satisfied || answer.faults != fault || grown.faults != fault) {
                throw std::runtime_error("Toric decoder lost a single-edge error");
            }
        }
    }
}

void testGraphAndKernelCatalog() {
    namespace a = qubitica::algorithms;
    const auto pi = std::acos(-1.0);
    const a::TransitionMatrix symmetric{{0.25,0.75}, {0.75,0.25}};
    const auto initial = a::szegedyWalk(symmetric, 0);
    const auto evolved = a::szegedyWalk(symmetric, 9);
    for (std::size_t index = 0; index < initial.amplitudes().size(); ++index) {
        expectNear(initial.amplitudes()[index], evolved.amplitudes()[index]);
    }
    const auto ranks = a::quantumPageRank({{0,1}, {0,1}}, 0.8, 1);
    expectNear(ranks[0], 0.1);
    expectNear(ranks[1], 0.9);
    const auto cyclic = a::quantumPageRank({{0,1,0}, {0,0,1}, {1,0,0}}, 0.85, 31);
    for (const auto value : cyclic) {
        expectNear(value, 1.0 / 3);
    }
    const auto triangle = a::triangleSearch(5, {{0,1}, {1,2}, {2,0}, {3,4}}, 32, 251);
    if (!triangle || *triangle != std::array<std::size_t,3>{0,1,2} ||
        a::triangleSearch(4, {{0,1}, {1,2}, {2,3}}, 32, 251)) {
        throw std::runtime_error("Triangle oracle yielded an incorrect result");
    }
    const auto svm = a::trainQuantumSvm({{0}, {0.1}, {pi - 0.1}, {pi}},
                                        {false, false, true, true}, 2);
    if (svm.decision({0.12}) >= -0.9 || svm.decision({pi - 0.12}) <= 0.9) {
        throw std::runtime_error("Quantum-kernel SVM learned the wrong decision function");
    }
}

void testAdditionalNetworkProtocols() {
    namespace a = qubitica::algorithms;
    const auto key = a::sarg04(4096, 122);
    if (key.aliceKey != key.bobKey || key.aliceKey.size() < 850 || key.aliceKey.size() > 1200) {
        throw std::runtime_error("SARG04 has the wrong sifting rate or inferred key");
    }
    const auto decoy = a::vacuumWeakDecoy(0.5, 0.1, 0.15, 0.001);
    expectNear(decoy.signalGain, 1 - 0.999 * std::exp(-0.075));
    expectNear(decoy.vacuumGain, 0.001);
    if (decoy.singlePhotonYieldLower > 1 - 0.999 * 0.85 || decoy.singlePhotonYieldLower < 0.14) {
        throw std::runtime_error("Decoy estimate did not bound the single-photon yield");
    }
    const std::vector<a::EntanglementLink> links{{0,1,0.9}, {1,2,0.8}, {0,2,0.65}};
    const auto route = a::entanglementRoute(4, links, 0, 2);
    if (!route || route->path != std::vector<std::size_t>{0,1,2} ||
        a::entanglementRoute(4, links, 0, 3)) {
        throw std::runtime_error("Routing missed the best available Bell-pair path");
    }
    expectNear(route->success, 0.72);

    const auto distributed = runShots(a::distributedCnot(1.1, -0.32, 0.65, 0.87), {256, 120});
    if (distributed.counts.size() != 4) {
        throw std::runtime_error("Distributed CNOT did not exercise all classical branches");
    }
    for (const auto& [label, count] : distributed.counts) {
        if (label.substr(0, 2) != "00" || count == 0) {
            throw std::runtime_error("Distributed CNOT did not match local CNOT");
        }
    }
}

void testConstrainedOptimizationCatalog() {
    namespace a = qubitica::algorithms;
    const auto state = simulateStateVector(a::adiabaticOptimization(1, {{1, {{0, Pauli::Z}}}}, 24, 160));
    if (state.probability(1) < 0.99) {
        throw std::runtime_error("Adiabatic ramp missed the reference ground state");
    }
    const auto result = a::alternatingFixedWeight(2, 1, {100, 0, 1, 100}, {0.45, 0.4});
    const auto feasible = simulateStateVector(result.circuit);
    expectNear(result.objective, 1);
    expectNear(feasible.probability(0) + feasible.probability(3), 0);
    expectNear(feasible.probability(2), 1);
}

void testCssCatalog() {
    namespace a = qubitica::algorithms;
    const auto verifyCommutes = [](const a::CssChecks& code) {
        for (const auto& check : code.x) {
            std::vector<bool> support(code.qubits);
            for (const auto wire : check) {
                support[wire] = true;
            }
            const auto parity = a::cssSyndrome(code.z, support);
            if (std::find(parity.begin(), parity.end(), true) != parity.end()) {
                throw std::runtime_error("CSS stabilizers do not commute");
            }
        }
    };
    for (const std::size_t distance : {3, 5}) {
        const auto surface = a::rotatedSurface(distance);
        verifyCommutes(surface.checks);
        if (surface.checks.x.size() + surface.checks.z.size() != distance * distance - 1) {
            throw std::runtime_error("Rotated surface check count is incorrect");
        }
        for (const auto errorsAreX : {false, true}) {
            const auto& checks = errorsAreX ? surface.checks.z : surface.checks.x;
            const auto& edges = errorsAreX ? surface.xFaults : surface.zFaults;
            const auto& boundaries = errorsAreX ? surface.xBoundaries : surface.zBoundaries;
            for (std::size_t wire = 0; wire < surface.checks.qubits; ++wire) {
                std::vector<bool> addressed(surface.checks.qubits);
                addressed[wire] = true;
                const auto expected = a::cssSyndrome(checks, addressed);
                auto syndrome = a::graphSyndrome(boundaries.size(), edges, addressed);
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    if (expected[i] != syndrome[i]) {
                        throw std::runtime_error("Surface detector graph disagrees with Pauli checks");
                    }
                }
                const auto matched = a::matchingDecode(boundaries.size(), edges, syndrome, boundaries);
                const auto grown = a::unionFindDecode(boundaries.size(), edges, syndrome, boundaries);
                if (!matched.satisfied || !grown.satisfied ||
                    a::cssSyndrome(checks, matched.faults) != expected ||
                    a::cssSyndrome(checks, grown.faults) != expected) {
                    throw std::runtime_error("Surface decoder failed on an isolated fault");
                }
            }
        }
    }
    const auto ldpc = a::hypergraphProduct({{true,true,false},{false,true,true}});
    verifyCommutes(ldpc);
    if (ldpc.qubits != 13 || ldpc.x.size() != 6 || ldpc.z.size() != 6) {
        throw std::runtime_error("Hypergraph-product dimensions are incorrect");
    }
    std::vector<bool> data(ldpc.qubits);
    data[1] = true;
    const auto syndrome = a::cssSyndrome(ldpc.z, data);
    std::vector<double> prior(ldpc.qubits, 0.001);
    prior[1] = 0.12;
    const auto answer = a::beliefPropagationDecode(ldpc.z, syndrome, prior, 20);
    if (!answer.satisfied || answer.faults != data) {
        throw std::runtime_error("Hypergraph-product fault was not recovered by the decoder");
    }
}

void testSpectralAlgorithms() {
    namespace a = qubitica::algorithms;
    StateVector zero(1);
    const auto lcu = a::postselectLinearCombination(zero, {{1, {}}, {{0,1}, {{0, Pauli::X}}}});
    expectNear(lcu.weight, 0.5);
    expectNear(lcu.state.amplitudes()[0], std::sqrt(0.5));
    expectNear(lcu.state.amplitudes()[1], StateVector::Amplitude{0, std::sqrt(0.5)});
    const std::vector<a::HamiltonianTerm> h{{0.7, {{0, Pauli::X}}}, {-0.4, {{0, Pauli::Z}}}};
    const auto magnitude = std::hypot(0.7, 0.4);
    const double time = 0.8;
    const StateVector::Amplitude expected0{std::cos(time * magnitude), 0.4 * std::sin(time * magnitude) / magnitude};
    const StateVector::Amplitude expected1{0, -0.7 * std::sin(time * magnitude) / magnitude};
    const auto taylor = a::taylorEvolution(zero, h, time, 3, 12);
    const auto qubitized = a::qubitizedEvolution(zero, h, time, 16);
    for (const auto* prepared : {&taylor.state, &qubitized}) {
        expectNear(prepared->amplitudes()[0], expected0);
        expectNear(prepared->amplitudes()[1], expected1);
    }
    const auto moments = a::qubitizationMoments(zero, h, 2);
    expectNear(moments[0], 1);
    expectNear(moments[1], -0.4 / 1.1);
    expectNear(moments[2], 2 * (0.49 + 0.16) / (1.1 * 1.1) - 1);
    const auto interaction = simulateStateVector(a::interactionPicture(1, {h[1]}, {h[0]}, time, 120));
    if (stateFidelity(interaction, taylor.state) < 1 - 1e-8) {
        throw std::runtime_error("Interaction-picture simulation missed the exact reference state");
    }

    zero.apply({Gate::H, {0}});
    const auto cooled = a::taylorEvolution(zero, {{1, {{0, Pauli::Z}}}}, 1, 4, 12, true);
    expectNear(cooled.state.probability(1), 1 / (1 + std::exp(-4.0)));
    if (!(cooled.weight > 0 && cooled.weight <= 1)) {
        throw std::runtime_error("Imaginary-time postselection reported an invalid probability");
    }

    const auto adapted = a::adaptiveVqe({1, 0}, h, {{{0, Pauli::X}}, {{0, Pauli::Y}}, {{0, Pauli::Z}}}, 3);
    if (adapted.selectedOperators.empty() || adapted.selectedOperators.front() != 1 ||
        std::abs(adapted.variational.objective + magnitude) > 1e-10) {
        throw std::runtime_error("ADAPT-VQE missed the active generator or ground energy");
    }
    const auto projected = a::quantumSubspace(zero, h, {{0, Pauli::Z}});
    expectNear(projected.first, -magnitude);
    expectNear(projected.second, magnitude);
}

void testLinearAlgebraExtensions() {
    namespace a = qubitica::algorithms;
    const auto multiplied = a::quantumMatrixMultiply({1, 2, 3, 4}, {-1, 2, -3, 4});
    const a::RealMatrix2 reference{-7, 10, -15, 22};
    for (std::size_t i = 0; i < 4; ++i) {
        expectNear(multiplied[i], reference[i]);
    }
    const auto inverted = a::quantumMatrixInverse({1.5, 0.5, 1.5}, 4);
    expectNear(inverted[0], 0.75);
    expectNear(inverted[1], -0.25);
    expectNear(inverted[2], -0.25);
    expectNear(inverted[3], 0.75);
    const auto h = std::sqrt(0.5);
    const auto fit = a::quantumLeastSquares({{1,0}, {0,1}, {h,h}}, {2, -3, -h}, 4);
    expectNear(fit[0], 2);
    expectNear(fit[1], -3);
    expectNear(a::quantumRegressionPredict(fit, {3,2}), 0);
    const auto pca = a::quantumPca({0.5,0.5}, {0,0.25}, {1,0}, 4);
    if (pca.size() != 2) {
        throw std::runtime_error("Quantum PCA missed a dyadic eigenvalue");
    }
    expectNear(pca[0].value, 0.75);
    expectNear(pca[0].probability, 0.5);
    expectNear(pca[0].component[1] / pca[0].component[0], {0,-1});
    expectNear(pca[1].value, 0.25);
    const auto singular = a::quantumSingularValues({2,0,0,1}, {h,h}, 4);
    if (singular.size() != 2) {
        throw std::runtime_error("Singular-value estimation missed a dyadic eigenvalue");
    }
    expectNear(singular[0].value, 2);
    expectNear(singular[1].value, 1);
    expectNear(singular[0].component[1], 0);
    expectNear(singular[1].component[0], 0);
    const auto phases = a::qsvtPolynomial(StateVector(1), {{0.7, {{0,Pauli::X}}},
        {-0.4, {{0,Pauli::Z}}}}, {0, std::acos(-1.0) / 2, 0});
    expectNear(phases[0], {0, 2 * 0.65 / 1.21 - 1});
    expectNear(phases[1], 0);
}

void testChemistryAndLearningExtensions() {
    namespace a = qubitica::algorithms;
    StateVector occupied(2);
    occupied.apply({Gate::X, {0}});
    expectNear(a::singleExcitationEquationOfMotion(occupied,
        {{0.5, {{0, Pauli::Z}}}, {-0.5, {{1, Pauli::Z}}}}, 0, 1), 2);

    const auto born = a::trainBornMachine(1, {0.25,0.75}, {0.2,0});
    if (born.objective > 1e-12) {
        throw std::runtime_error("Born machine did not learn the target distribution");
    }

    StateVector zero(2), pair(2);
    pair.apply({Gate::X, {0}});
    pair.apply({Gate::X, {1}});
    const auto trained = a::trainAutoencoder({zero, pair}, 1, {0.12,0,0.2,0});
    StateVector coherent(2);
    coherent.apply({Gate::H, {0}});
    coherent.apply({Gate::CX, {1}, {0}});
    const auto reconstructed = a::reconstructAutoencoder(coherent, 1, trained.parameters);
    if (trained.objective > 1e-12 ||
        std::abs(reconstructed.element(0,3) - StateVector::Amplitude{0.5}) > 1e-10) {
        throw std::runtime_error("Autoencoder lost the stored logical coherence");
    }

    const auto pi = std::acos(-1.0);
    const auto model = a::trainConvolutionalClassifier({{0,0}, {pi,0}}, {false,true},
                                                      {0.13,0.08,0.1,0.23});
    if (model.objective > 1e-10) {
        throw std::runtime_error("QCNN did not fit the reference classification task");
    }
    const auto annealed = a::annealIsing({1, 1}, {{0,1,-0.25}}, 18, 96, 128, 718);
    if (annealed.configuration != "11") {
        throw std::runtime_error("Ising annealer did not find the ground configuration");
    }
    expectNear(annealed.energy, -2.25);
}

void testSearchAndNumberTheoryExtensions() {
    namespace a = qubitica::algorithms;
    const std::vector<std::int64_t> list{1,7,3,2,7,4,9};
    const auto walk = a::johnsonDistinctness(list, 3, 96, 90);
    const auto collision = a::collisionSearch(list, 36, 90);
    if (!walk || !collision || walk->first == walk->second || collision->first == collision->second ||
        list[walk->first] != list[walk->second] || list[collision->first] != list[collision->second] ||
        a::johnsonDistinctness({1,2,3,4,5}, 3, 32, 90)) {
        throw std::runtime_error("Quantum collision search returned a wrong witness");
    }
    const std::vector<a::WeightedEdge> graph{{0,1,1}, {1,2,2}, {0,2,5}, {2,3,1}};
    const auto marked = a::walkMarkedVertex(4, graph, {false,false,true,false}, 64, 91);
    if (marked != 2 || a::walkOptimize({1,2,5,4}, graph, 64, 92) != 2 ||
        a::quantumComponents(5, graph, 92) != std::vector<std::size_t>{0,0,0,0,4}) {
        throw std::runtime_error("Graph witness, optimization, or connectivity failed");
    }
    const auto forest = a::quantumSpanningForest(5, graph, 64, 92);
    double weight = 0;
    for (const auto& edge : forest) {
        weight += edge.weight;
    }
    if (forest.size() != 3) {
        throw std::runtime_error("Quantum spanning forest missed an edge");
    }
    expectNear(weight, 4);
    const auto distance = a::quantumShortestPaths(5, graph, 0, 64, 92);
    expectNear(distance[3], 4);
    if (!std::isinf(distance[4])) {
        throw std::runtime_error("Disconnected vertex received a finite distance");
    }

    const auto samples = runShots(a::cyclicHiddenSubgroup({0,1,2,3,0,1,2,3}), {64, 93});
    std::vector<std::size_t> values;
    for (const auto& entry : samples.counts) {
        values.push_back(std::stoul(entry.first, nullptr, 2));
    }
    if (a::recoverCyclicPeriod(8, values) != 4 ||
        a::shorDiscreteLog(3, 5, 17, 16, 128, 91) != 5) {
        throw std::runtime_error("Abelian Fourier sampling missed the reference hidden subgroup");
    }
}

void testFaultToleranceExtensions() {
    namespace a = qubitica::algorithms;
    expectNear(a::distillMagic15(0).logicalError, 0);
    const auto distillation = a::distillMagic15(0.001);
    if (distillation.acceptance < 0.98 || distillation.logicalError < 3e-8 ||
        distillation.logicalError > 4e-8) {
        throw std::runtime_error("15-to-1 magic distillation did not show cubic suppression");
    }
    const auto patch = a::baconShorPatch(3);
    if (patch.stabilizers.qubits != 9 || patch.xGauge.size() != 6 || patch.zGauge.size() != 6) {
        throw std::runtime_error("Bacon–Shor geometry is incorrect");
    }
    for (std::size_t wire = 0; wire < 9; ++wire) {
        std::vector<bool> faults(9);
        faults[wire] = true;
        const auto x = a::cssSyndrome(patch.stabilizers.x, faults);
        const auto z = a::cssSyndrome(patch.stabilizers.z, faults);
        const auto recovering = a::baconShorSingleFaultRecovery(x, z);
        for (const auto& term : recovering) {
            std::vector<bool> corrected(9);
            corrected[term.qubit] = true;
            const auto& checks = term.pauli == Pauli::Z ? patch.stabilizers.x : patch.stabilizers.z;
            if (a::cssSyndrome(checks, corrected) != (term.pauli == Pauli::Z ? x : z)) {
                throw std::runtime_error("Gauge correction disagreed with the fault syndrome");
            }
        }
    }
    const auto color = a::sevenQubitColorCode();
    if (color.qubits != 7 || color.x.size() != 3 || color.x != color.z) {
        throw std::runtime_error("Distance-three color patch is incorrect");
    }
    const Circuit preparation{3, 0, {{GateOperation{Gate::X, {1}}}}};
    const std::vector<PauliTerm> check{{0,Pauli::Z},{1,Pauli::Z},{2,Pauli::Z}};
    ShotOptions options{64, 91};
    options.backend = SimulationBackend::Stabilizer;
    const auto valid = runShots(a::verifiedCatSyndrome(preparation, check), options);
    for (const auto& [label, count] : valid.counts) {
        const auto parity = std::count(label.begin(), label.begin() + 3, '1') % 2;
        if (count == 0 || label.substr(3) != "000" || parity != 1) {
            throw std::runtime_error("Verified cat ancilla reported an incorrect syndrome");
        }
    }
    const auto rejected = runShots(a::verifiedCatSyndrome(preparation, check, 1), options);
    for (const auto& [label, count] : rejected.counts) {
        if (label[3] != '1' || count == 0) {
            throw std::runtime_error("Faulty cat ancilla was not rejected");
        }
    }
}

void testLearningExtensions() {
    namespace a = qubitica::algorithms;
    const auto thermal = a::trainQuantumBoltzmann(1, {0.25,0.75}, {{{0,Pauli::Z}}}, {0}, 1);
    if (std::abs(thermal.probabilities[1] - 0.75) > 1e-6) {
        throw std::runtime_error("Boltzmann training missed the target distribution");
    }
    const auto trained = a::trainQuantumBandit({{1,0},{0,1},{-1,1}}, 2000, 0.08, 91);
    if (trained.expectedReward < 0.99 || trained.angles[0] > 0.2 || trained.angles[1] < 2.9) {
        throw std::runtime_error("Quantum policy failed to learn the contextual rewards");
    }
}

void testRemainingPhaseEightReferences() {
    namespace a = qubitica::algorithms;
    const auto pell = a::boundedPellSearch(13, 400, 256, 17);
    if (!pell || pell->x != 649 || pell->y != 180 || a::boundedPellSearch(13, 179, 256, 17)) {
        throw std::runtime_error("Bounded Pell search returned the wrong fundamental solution");
    }
    const auto sdp = a::quantumSdpFeasibility(1,
        {{{{1, {{0,Pauli::Z}}}}, -0.35}, {{{-1, {{0,Pauli::X}}}}, -0.35}}, 20, 0.25, 0.005);
    const auto impossible = a::quantumSdpFeasibility(1,
        {{{{1, {{0,Pauli::Z}}}}, -1.1}}, 10, 0.25, 0.005);
    if (!sdp.feasible || sdp.maxViolation > 0.005 || impossible.feasible) {
        throw std::runtime_error("Semidefinite feasibility missed a reference constraint");
    }
    for (const double probability : {0.02, 0.37, 0.95}) {
        if (std::abs(a::fasterAmplitude(probability, 7, 8192, 73) - probability) > 0.025) {
            throw std::runtime_error("Faster amplitude estimation missed the reference probability");
        }
    }
    const auto mdi = a::mdiQkd(1024, 71);
    const auto di = a::deviceIndependentQkd(8192, 72);
    if (mdi.errors != 0 || mdi.aliceKey != mdi.bobKey || mdi.aliceKey.size() < 200 ||
        mdi.aliceKey.size() > 320 || di.asymptoticFraction < 0.9 ||
        a::collectiveAttackKeyFraction(2, 0) != 0) {
        throw std::runtime_error("Reference key distribution failed");
    }
    const auto honest = a::bb84Commitment(256, a::Basis::X, a::Basis::X, false, 81);
    const auto wrong = a::bb84Commitment(256, a::Basis::Z, a::Basis::X, false, 81);
    const auto deferred = a::bb84Commitment(256, a::Basis::Z, a::Basis::X, true, 81);
    if (honest.compared < 100 || honest.disagreements != 0 || wrong.disagreements < 40 ||
        deferred.compared < 100 || deferred.disagreements != 0 || !a::quantumCoinFlip(128, 82).accepted) {
        throw std::runtime_error("Commitment and coin flip disagreed with reference cases");
    }
    const auto signature = a::publishSignatureKey(1, 7);
    if (!a::verifyQuantumSignature(signature, true, 7, 128, 71) ||
        a::verifyQuantumSignature(signature, true, 1, 128, 71)) {
        throw std::runtime_error("Signature verification missed a changed disclosure");
    }
    for (unsigned mask = 0; mask < 8; ++mask) {
        for (const auto flip : {false, true}) {
            const auto delegation = a::blindRotation(0.83, -0.9, 3, mask, flip);
            const auto counts = runShots(delegation.circuit, {48, 88}).counts;
            if (counts.size() != 2 || counts.count("00") != 1 || counts.count("01") != 1 ||
                delegation.announcement != (mask + 5 + (flip ? 4 : 0)) % 8) {
                throw std::runtime_error("Blind rotation failed a masked measurement branch");
            }
        }
    }
    Circuit input{2, 0, {{GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}}}};
    auto network = a::coherentNetworkCode(input, {{0,1}, {2,1}, {2,0}}, {3,4});
    network.classicalBits += 2;
    network.instructions.push_back({GateOperation{Gate::CX, {4}, {3}}});
    network.instructions.push_back({GateOperation{Gate::H, {3}}});
    network.instructions.push_back({Measurement{3,3}});
    network.instructions.push_back({Measurement{4,4}});
    const auto checkOutputs = [](const Circuit& circuit) {
        const auto counts = runShots(circuit, {192, 73}).counts;
        if (counts.size() != 8) {
            throw std::runtime_error("Expected eight feedforward outcomes");
        }
        for (const auto& [label, count] : counts) {
            if (label.substr(0, 2) != "00" || count == 0) {
                throw std::runtime_error("Feedforward changed the intended logical state");
            }
        }
    };
    checkOutputs(network);
    checkOutputs(a::latticeSurgeryCnot(0.81, 0.22, 1.07, -0.38));
    const std::vector<a::LatticePoint> loop{{0,0},{1,0},{2,0},{2,1},{2,2},
        {1,2},{0,2},{0,1},{0,0}};
    auto braid = a::surfaceCodeBraid(loop, {1,1}, a::SurfaceDefect::XCut, a::SurfaceDefect::ZCut);
    const auto outside = a::surfaceCodeBraid(loop, {3,1}, a::SurfaceDefect::XCut, a::SurfaceDefect::ZCut);
    const auto same = a::surfaceCodeBraid(loop, {1,1}, a::SurfaceDefect::ZCut, a::SurfaceDefect::ZCut);
    auto reversed = loop;
    std::reverse(reversed.begin(), reversed.end());
    const auto reverse = a::surfaceCodeBraid(reversed, {1,1}, a::SurfaceDefect::XCut, a::SurfaceDefect::ZCut);
    if (braid.winding != 1 || reverse.winding != -1 || outside.winding != 0 ||
        !outside.logicalOperation.instructions.empty() || !same.logicalOperation.instructions.empty()) {
        throw std::runtime_error("Surface-code braid computed the wrong logical topology");
    }
    braid.logicalOperation.instructions.insert(braid.logicalOperation.instructions.begin(),
        Instruction{GateOperation{Gate::H, {0}}});
    const auto braided = simulateStateVector(braid.logicalOperation);
    expectNear(braided.probability(0), 0.5);
    expectNear(braided.probability(3), 0.5);
}

void testPhysicalSurfaceAndPellSchedules() {
    namespace a = qubitica::algorithms;
    expectNear(a::hallgrenRegulator(2, 9, 256, 22), std::log(3 + 2 * std::sqrt(2.0)));
    expectNear(a::hallgrenRegulator(5, 9, 256, 22), std::log(9 + 4 * std::sqrt(5.0)));
    expectNear(a::hallgrenRegulator(12, 9, 256, 22), std::log(7 + 2 * std::sqrt(12.0)));
    expectNear(a::hallgrenRegulator(13, 10, 384, 31), std::log(649 + 180 * std::sqrt(13.0)));
    expectNear(a::hallgrenRegulator(61, 10, 384, 41), std::log(1766319049 + 226153980 * std::sqrt(61.0)));
    expectNear(a::hallgrenRegulator(46, 10, 384, 22), std::log(24335 + 3588 * std::sqrt(46.0)));
    expectFailure<std::invalid_argument>([] { a::hallgrenRegulator(16, 9, 128, 22); });
    expectFailure<std::runtime_error>([] { a::hallgrenRegulator(46, 8, 128, 22); });
    for (const auto d : {2U, 13U, 61U}) {
        const auto result = a::fourierPell(d, 1024, 91);
        const auto expectedPeriod = d == 2 ? 1 : d == 13 ? 5 : 11;
        const auto expectedX = d == 2 ? 3 : d == 13 ? 649 : 1766319049;
        if (result.period != expectedPeriod || result.solution.x != expectedX) {
            throw std::runtime_error("Fourier Pell failed to recover the fundamental solution");
        }
    }
    const auto assertCommuting = [](const a::PhysicalSurfaceSchedule& schedule) {
        for (const auto& round : schedule.rounds) {
            for (std::size_t i = 0; i < round.checks.size(); ++i) {
                for (std::size_t j = i + 1; j < round.checks.size(); ++j) {
                    bool odd = false;
                    for (const auto& p : round.checks[i]) {
                        for (const auto& q : round.checks[j]) {
                            odd ^= p.qubit == q.qubit && p.pauli != q.pauli;
                        }
                    }
                    if (odd) {
                        throw std::runtime_error("Surface round contains anticommuting checks");
                    }
                }
            }
        }
    };
    ShotOptions options{8, 47};
    options.backend = SimulationBackend::Stabilizer;
    const auto assertRepeated = [&](const a::PhysicalSurfaceSchedule& schedule, std::size_t distance) {
        const auto results = runShots(schedule.circuit, options);
        for (const auto& [label, count] : results.counts) {
            if (count == 0) {
                continue;
            }
            const auto read = [&bits = label](std::size_t bit) { return bits[bits.size() - 1 - bit]; };
            for (std::size_t i = 0; i < schedule.rounds.size(); i += distance) {
                const auto& first = schedule.rounds[i];
                for (std::size_t repetition = 1; repetition < distance; ++repetition) {
                    const auto& round = schedule.rounds[i + repetition];
                    for (std::size_t bit = 0; bit < first.checks.size(); ++bit) {
                        if (read(first.firstBit + bit) != read(round.firstBit + bit)) {
                            throw std::runtime_error("Noiseless surface syndrome changed within a stage");
                        }
                    }
                }
                if (first.stage == a::SurfaceStage::Seam) {
                    bool parity = false;
                    for (std::size_t bit = first.checks.size() - distance; bit < first.checks.size(); ++bit) {
                        parity ^= read(first.firstBit + bit) == '1';
                    }
                    if (parity) {
                        throw std::runtime_error("Two logical zero patches had odd seam parity");
                    }
                }
            }
        }
    };
    const auto surgery = a::surfaceSurgerySchedule(3);
    const auto larger = a::surfaceSurgerySchedule(5);
    if (surgery.rounds.size() != 9 || surgery.rounds[3].checks.size() != 17 ||
        larger.rounds.size() != 15 || larger.rounds[5].checks.size() != 49) {
        throw std::runtime_error("Wrong count of surface-surgery stabilizers");
    }
    assertCommuting(surgery);
    assertCommuting(larger);
    assertRepeated(surgery, 3);
    const std::vector<a::LatticePoint> loop{{0,0},{1,0},{2,0},{2,1},{2,2},
        {1,2},{0,2},{0,1},{0,0}};
    const auto braid = a::surfaceBraidSchedule(4, loop, {3,0}, {1,1}, {3,3}, a::SurfaceDefect::ZCut);
    if (braid.rounds.size() != 68 || braid.rounds[4].stage != a::SurfaceStage::ExpandDefect ||
        braid.rounds[8].stage != a::SurfaceStage::ShrinkDefect) {
        throw std::runtime_error("Defect motion skipped measurement stages");
    }
    assertCommuting(braid);
    assertRepeated(braid, 4);
}

void testNoisySurfaceSurgeryTransport() {
    namespace a = qubitica::algorithms;
    constexpr std::size_t distance = 3, wires = distance * distance;
    const auto lattice = a::rotatedSurface(distance);
    const auto& patch = lattice.checks;

    // Prepare codewords by encoding the uniform span of the X checks. Adding
    // the logical X row prepares a logical X eigenstate instead of logical Z.
    const auto prepare = [&](Circuit& circuit, Qubit offset, bool xBasis, bool negative) {
        const auto append = [&](Gate gate, Qubit target, std::vector<Qubit> controls = {}) {
            circuit.instructions.push_back({GateOperation{gate, {offset + target}, std::move(controls)}});
        };
        std::vector<std::size_t> rows;
        for (const auto& check : patch.x) {
            std::size_t mask = 0;
            for (const auto wire : check) mask |= std::size_t{1} << wire;
            rows.push_back(mask);
        }
        std::size_t logicalX = 0;
        for (Qubit row = 0; row < distance; ++row) logicalX |= std::size_t{1} << (row * distance);
        if (xBasis) rows.push_back(logicalX);
        std::vector<Qubit> pivots;
        for (Qubit wire = 0; wire < wires && pivots.size() < rows.size(); ++wire) {
            const auto bit = std::size_t{1} << wire;
            const auto pivot = std::find_if(rows.begin() + pivots.size(), rows.end(),
                [&](std::size_t row) { return (row & bit) != 0; });
            if (pivot == rows.end()) continue;
            std::iter_swap(rows.begin() + pivots.size(), pivot);
            const auto key = rows[pivots.size()];
            for (std::size_t row = 0; row < rows.size(); ++row) {
                if (row != pivots.size() && (rows[row] & bit)) rows[row] ^= key;
            }
            pivots.push_back(wire);
        }
        if (pivots.size() != rows.size()) throw std::logic_error("Dependent surface-code preparation");
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const auto pivot = pivots[index];
            append(Gate::H, pivot);
            for (Qubit wire = 0; wire < wires; ++wire) {
                if (wire != pivot && ((rows[index] >> wire) & 1)) {
                    append(Gate::CX, wire, {offset + pivot});
                }
            }
        }
        if (negative) {
            for (Qubit index = 0; index < distance; ++index)
                append(xBasis ? Gate::Z : Gate::X, xBasis ? index : index * distance);
        }
    };

    const auto schedule = a::surfaceSurgerySchedule(distance);
    const auto appendChecks = [&](Circuit& circuit, const std::vector<std::vector<PauliTerm>>& checks) {
        const auto first = circuit.classicalBits;
        const Qubit ancilla = 2 * wires;
        for (std::size_t round = 0; round < distance; ++round) {
            for (const auto& check : checks) {
                circuit.instructions.push_back({Reset{ancilla}});
                circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
                for (const auto& term : check) {
                    const auto gate = term.pauli == Pauli::X ? Gate::CX : Gate::CZ;
                    circuit.instructions.push_back({GateOperation{gate, {term.qubit}, {ancilla}}});
                }
                circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
                circuit.instructions.push_back({Measurement{ancilla, circuit.classicalBits++}});
            }
        }
        return first;
    };

    for (const bool xBasis : {false, true}) {
        for (const bool negative : {false, true}) {
            Circuit circuit{schedule.circuit.qubits, schedule.circuit.classicalBits};
            prepare(circuit, 0, xBasis, negative);
            prepare(circuit, wires, true, false);
            circuit.instructions.insert(circuit.instructions.end(), schedule.circuit.instructions.begin(),
                                        schedule.circuit.instructions.end());
            // Inject a physical fault on the destination after splitting.
            circuit.instructions.push_back({GateOperation{xBasis ? Gate::Z : Gate::X, {wires}}});
            const auto& support = xBasis ? patch.x : patch.z;
            const auto& edges = xBasis ? lattice.zFaults : lattice.xFaults;
            const auto& boundaries = xBasis ? lattice.zBoundaries : lattice.xBoundaries;
            std::vector<std::vector<PauliTerm>> checks;
            for (const auto& check : support) {
                std::vector<PauliTerm> terms;
                for (const auto wire : check) terms.push_back({wires + wire, xBasis ? Pauli::X : Pauli::Z});
                checks.push_back(std::move(terms));
            }
            const auto afterFault = appendChecks(circuit, checks);
            std::vector<PauliTerm> sourceX, target;
            std::vector<Qubit> logicalSupport;
            for (Qubit index = 0; index < distance; ++index) {
                sourceX.push_back({index * distance, Pauli::X});
                const auto wire = xBasis ? index * distance : index;
                logicalSupport.push_back(wire);
                target.push_back({wires + wire, xBasis ? Pauli::X : Pauli::Z});
            }
            const auto readout = appendChecks(circuit, {sourceX, target});
            ShotOptions options{96, 71};
            options.backend = SimulationBackend::Stabilizer;
            options.noise.readoutZeroToOne = options.noise.readoutOneToZero = 0.01;
            const auto results = runShots(circuit, options);
            const auto& split = schedule.rounds[2 * distance];
            const auto& seam = schedule.rounds[distance];
            const auto splitOffset = patch.x.size() + patch.z.size() + (xBasis ? 0 : patch.x.size());
            std::size_t correct = 0, withoutDecoder = 0;
            for (const auto& [label, count] : results.counts) {
                const auto majority = [&bits = label](std::size_t first, std::size_t stride, std::size_t check) {
                    std::size_t ones = 0;
                    for (std::size_t round = 0; round < distance; ++round)
                        ones += bits[bits.size() - 1 - (first + stride * round + check)] == '1';
                    return ones > distance / 2;
                };
                std::vector<bool> syndrome(boundaries.size());
                for (std::size_t check = 0; check < support.size(); ++check) {
                    syndrome[check] = majority(split.firstBit, split.checks.size(), splitOffset + check) !=
                                      majority(afterFault, checks.size(), check);
                }
                const auto decoded = a::matchingDecode(boundaries.size(), edges, syndrome, boundaries);
                if (!decoded.satisfied) continue;
                bool seamParity = false;
                for (std::size_t column = 0; column < distance; ++column) {
                    seamParity ^= majority(seam.firstBit, seam.checks.size(), seam.checks.size() - distance + column);
                }
                const auto byproduct = xBasis ? majority(readout, 2, 0) : seamParity;
                const auto raw = majority(readout, 2, 1) != byproduct;
                bool recovery = false;
                for (const auto wire : logicalSupport) recovery ^= decoded.faults[wire];
                if ((raw != recovery) == negative) correct += count;
                if (raw == negative) withoutDecoder += count;
            }
            if (correct < 85 || withoutDecoder > 11) {
                throw std::runtime_error("Surface-surgery transport failed noisy readout or decoded recovery");
            }
        }
    }
}

void testNoisySurfaceBraidParityTransport() {
    namespace a = qubitica::algorithms;
    constexpr std::size_t side = 5;
    constexpr std::size_t sites = side * side;
    const auto lattice = a::toricLattice(side);
    const std::vector<a::LatticePoint> path{{0,0},{1,0},{2,0},{2,1},{2,2},
        {1,2},{0,2},{0,1},{0,0}};
    const auto node = [](a::LatticePoint point) {
        return static_cast<std::size_t>(point.x) + side * static_cast<std::size_t>(point.y);
    };

    for (const bool xCut : {false, true}) {
        const auto schedule = a::surfaceBraidSchedule(side, path, {4,4}, {1,1}, {4,0},
            xCut ? a::SurfaceDefect::XCut : a::SurfaceDefect::ZCut);
        const auto& checks = xCut ? lattice.vertexChecks : lattice.faceChecks;
        const auto& edges = xCut ? lattice.primalEdges : lattice.dualEdges;
        const auto errorGate = xCut ? Gate::Z : Gate::X;
        std::vector<bool> boundaries(sites);
        boundaries[0] = boundaries[sites - 1] = true;
        const auto edgeBetween = [&](std::size_t first, std::size_t second) {
            const auto edge = std::find_if(edges.begin(), edges.end(), [&](const auto& entry) {
                return (entry.first == first && entry.second == second) ||
                       (entry.first == second && entry.second == first);
            });
            if (edge == edges.end()) throw std::logic_error("Missing toric-code edge");
            return static_cast<Qubit>(edge - edges.begin());
        };
        const auto checkIndex = [&](const a::SurfaceCheckRound& round, std::size_t site) {
            const auto& terms = checks[site];
            const auto found = std::find_if(round.checks.begin(), round.checks.end(), [&](const auto& candidate) {
                return terms.size() == candidate.size() &&
                    std::equal(terms.begin(), terms.end(), candidate.begin(), [](const auto& left, const auto& right) {
                        return left.qubit == right.qubit && left.pauli == right.pauli;
                    });
            });
            if (found == round.checks.end()) throw std::logic_error("Missing braid check");
            return static_cast<std::size_t>(found - round.checks.begin());
        };
        const auto fault = edgeBetween(0, 1);

        for (const bool negative : {false, true}) {
            Circuit circuit{schedule.circuit.qubits, schedule.circuit.classicalBits};
            if (xCut) {
                for (Qubit wire = 0; wire < 2 * sites; ++wire)
                    circuit.instructions.push_back({GateOperation{Gate::H, {wire}}});
            }
            if (negative) {
                circuit.instructions.push_back({GateOperation{errorGate, {edgeBetween(0, 4)}}});
                circuit.instructions.push_back({GateOperation{errorGate, {edgeBetween(4, 24)}}});
            }
            circuit.instructions.insert(circuit.instructions.end(), schedule.circuit.instructions.begin(),
                                        schedule.circuit.instructions.end());
            circuit.instructions.push_back({GateOperation{errorGate, {fault}}});
            const auto finalChecks = circuit.classicalBits;
            const auto ancilla = static_cast<Qubit>(2 * sites);
            for (std::size_t repetition = 0; repetition < side; ++repetition) {
                for (std::size_t site = 0; site < sites; ++site) {
                    if (site == sites - 1) continue;
                    circuit.instructions.push_back({Reset{ancilla}});
                    circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
                    for (const auto& term : checks[site]) {
                        circuit.instructions.push_back({GateOperation{
                            xCut ? Gate::CX : Gate::CZ, {term.qubit}, {ancilla}}});
                    }
                    circuit.instructions.push_back({GateOperation{Gate::H, {ancilla}}});
                    circuit.instructions.push_back({Measurement{ancilla, circuit.classicalBits++}});
                }
            }
            ShotOptions options{24, 537};
            options.backend = SimulationBackend::Stabilizer;
            options.noise.readoutZeroToOne = options.noise.readoutOneToZero = 0.01;
            std::size_t decodedCorrect = 0, rawCorrect = 0;
            const auto result = runShots(circuit, options);
            const auto& finalRound = schedule.rounds[(2 * path.size() - 2) * side];
            for (const auto& [label, count] : result.counts) {
                const auto majority = [&bits = label](std::size_t start, std::size_t stride, std::size_t check) {
                    std::size_t ones = 0;
                    for (std::size_t repeat = 0; repeat < side; ++repeat)
                        ones += bits[bits.size() - 1 - (start + stride * repeat + check)] == '1';
                    return ones > side / 2;
                };
                const auto syndromeBit = [&](const a::SurfaceCheckRound& round, std::size_t site) {
                    return majority(round.firstBit, round.checks.size(), checkIndex(round, site));
                };

                // During expansion, the product of the old and next check survives the edge measurement.
                // Reading the restored old check on shrink updates the transported loop's Pauli frame.
                bool frame = false;
                for (std::size_t step = 1; step < path.size(); ++step) {
                    const auto& before = schedule.rounds[(2 * step - 2) * side];
                    const auto& after = schedule.rounds[2 * step * side];
                    frame ^= syndromeBit(before, node(path[step]));
                    frame ^= syndromeBit(after, node(path[step - 1]));
                }

                std::vector<bool> syndrome(sites);
                for (std::size_t site = 0; site < sites; ++site) {
                    if (boundaries[site]) continue;
                    syndrome[site] = syndromeBit(finalRound, site) != majority(finalChecks, sites - 1, site);
                }
                const auto decoded = a::matchingDecode(sites, edges, syndrome, boundaries);
                if (!decoded.satisfied) continue;
                bool recovery = false;
                for (const auto& term : checks[0]) recovery ^= decoded.faults[term.qubit];
                const auto raw = majority(finalChecks, sites - 1, 0) != frame;
                if (raw == negative) rawCorrect += count;
                if ((raw != recovery) == negative) decodedCorrect += count;
            }
            if (decodedCorrect < 22 || rawCorrect > 2) {
                throw std::runtime_error("Decoded logical braid parity failed under readout noise");
            }
        }
    }
}

void testInvalidInput() {
    StateVector state(2);
    expectFailure<std::invalid_argument>([&] { state.apply({Gate::CX, {0}, {0}}); });
    expectFailure<std::out_of_range>([&] { state.apply({Gate::X, {2}}); });
    expectFailure<std::invalid_argument>([&] { state.apply({Gate::Rx, {0}}); });
    expectFailure<std::invalid_argument>([&] {
        state.apply({Gate::P, {0}, {}, {std::numeric_limits<double>::infinity()}});
    });
    expectFailure<std::invalid_argument>([] { simulateStateVector({3, 0}, 2); });
    expectFailure<std::invalid_argument>([] { simulateStateVector({0, 0}); });
    expectFailure<std::invalid_argument>([] {
        simulateStateVector({1, 1, {{Measurement{0, 0}}}});
    });
    expectFailure<std::invalid_argument>([] {
        simulateStateVector({1, 1, {{GateOperation{Gate::X, {0}}, Condition{0, true}}}});
    });
}

} // namespace

void testPreparedExecutionAndReadoutOverwrite() {
    const Circuit remap{3, 3, {
        {GateOperation{Gate::X, {1}}}, {GateOperation{Gate::H, {0}}},
        {GateOperation{Gate::CX, {2}, {0}}}, {Measurement{0, 1}},
        {Measurement{1, 1}}, {Measurement{2, 0}}
    }};
    ShotOptions options;
    options.seed = 4242;
    options.noise.readoutZeroToOne = .13;
    options.noise.readoutOneToZero = .21;
    for (const auto backend : {SimulationBackend::StateVector, SimulationBackend::DensityMatrix}) {
        options.backend = backend;
        const auto probabilities = runShots(remap, options).exactProbabilities.value();
        if (probabilities.size() != 4) throw std::runtime_error("Unexpected readout support");
        expectNear(probabilities.at("000"), .1134);
        expectNear(probabilities.at("001"), .0966);
        expectNear(probabilities.at("010"), .4266);
        expectNear(probabilities.at("011"), .3634);
    }

    Circuit wide{18, 2, {
        {GateOperation{Gate::H, {17}}}, {GateOperation{Gate::T, {17}}},
        {GateOperation{Gate::CX, {0}, {17}}}, {GateOperation{Gate::Swap, {0, 9}}},
        {GateOperation{Gate::RZZ, {9, 17}, {}, {.37}}}, {Measurement{9, 0}},
        {Measurement{17, 1}}
    }};
    options = ShotOptions{};
    options.seed = 813;
    const auto serial = runShots(wide, options);
    for (unsigned threads : {2U, 4U}) {
        options.stateVectorThreads = threads;
        const auto parallel = runShots(wide, options);
        if (parallel.counts != serial.counts || parallel.exactProbabilities != serial.exactProbabilities)
            throw std::runtime_error("Thread budget changed seeded state-vector results");
        options.fuseIdealGatePairs = true;
        const auto fused = runShots(wide, options);
        for (const auto& [label, probability] : serial.exactProbabilities.value())
            expectNear(fused.exactProbabilities->at(label), probability);
        options.fuseIdealGatePairs = false;
    }

    wide.instructions.insert(wide.instructions.end() - 1,
        {GateOperation{Gate::X, {17}}, Condition{0, true}});
    options.shots = 8;
    options.noise.bitFlip = .15;
    const auto noisy = runShots(wide, options);
    options.fuseIdealGatePairs = true;
    if (runShots(wide, options).counts != noisy.counts)
        throw std::runtime_error("Pair fusion modified original noise points");
    std::atomic_bool cancelled{true};
    options.cancellation = &cancelled;
    try {
        runShots(wide, options);
    } catch (const SimulationCancelled&) {
        return;
    }
    throw std::runtime_error("Prepared execution ignored cancellation");
}

void testTerminalStateCapture() {
    Circuit circuit{2, 2, {
        {GateOperation{Gate::H, {0}}}, {GateOperation{Gate::CX, {1}, {0}}},
        {GateOperation{Gate::S, {1}}}, {Measurement{0, 1}}, {Measurement{1, 0}}
    }};
    ShotOptions options;
    options.seed = 42;
    options.noise.readoutZeroToOne = .23;
    const auto baseline = runShots(circuit, options);
    if (!std::holds_alternative<std::monostate>(baseline.terminalState))
        throw std::runtime_error("Counts-only execution retained a state");
    options.captureTerminalState = true;
    const auto captured = runShots(circuit, options);
    if (captured.counts != baseline.counts || captured.exactProbabilities != baseline.exactProbabilities)
        throw std::runtime_error("Capturing a state changed seeded readout");
    auto prefix = circuit;
    prefix.instructions.resize(3);
    const auto ideal = simulateStateVector(prefix);
    const auto& vector = std::get<StateVector>(captured.terminalState);
    for (std::size_t i = 0; i < ideal.amplitudes().size(); ++i)
        expectNear(vector.amplitudes()[i], ideal.amplitudes()[i]);

    options.backend = SimulationBackend::DensityMatrix;
    options.noise.amplitudeDamping = .15;
    prefix.instructions.push_back({Reset{0}});
    circuit.instructions.insert(circuit.instructions.begin() + 3, {Reset{0}});
    const auto noisy = runShots(circuit, options);
    const auto reference = simulateDensityMatrix(prefix, options.noise);
    const auto& density = std::get<DensityMatrix>(noisy.terminalState);
    for (std::size_t i = 0; i < reference.elements().size(); ++i)
        expectNear(density.elements()[i], reference.elements()[i]);
    circuit.instructions.push_back({GateOperation{Gate::X, {0}}, Condition{1, true}});
    if (!std::holds_alternative<std::monostate>(runShots(circuit, options).terminalState))
        throw std::runtime_error("A trajectory was exposed as a terminal state");
}

int main() {
    try {
        testTerminalStateCapture();
        testPreparedExecutionAndReadoutOverwrite();
        testEntanglement();
        testGateKernels();
        testParameterizedGates();
        testCatalogNormalization();
        testExtendedFixedGates();
        testRegisterGates();
        testEncodedOperations();
        testFockOperations();
        testInvalidInput();
        testTerminalShots();
        testTrajectoryShots();
        testShotValidation();
        testGateNoise();
        testReadoutNoise();
        testNoiseBoundaries();
        testStabilizerAgainstStateVector();
        testStabilizerShots();
        testLargeStabilizer();
        testDensityUnitaryAndPartialTrace();
        testExactDensityNoise();
        testDensityShots();
        testMpsAgainstStateVector();
        testMpsTruncationAndShots();
        testMpsRank64Entanglement();
        testLargeMps();
        testGateCompatibilityAndCatalog();
        testSpecificCompatibility();
        testFoundationalAlgorithms();
        testProtocolAlgorithms();
        testHamiltonianAlgorithms();
        testNumberTheoryAlgorithms();
        testVariationalCatalog();
        testErrorCorrectionCatalog();
        testAdvancedSearchCatalog();
        testQuantumWalkCatalog();
        testAmplitudeApplications();
        testCommunicationAndNetworking();
        testLinearSystemsCatalog();
        testDecoderCatalog();
        testGraphAndKernelCatalog();
        testAdditionalNetworkProtocols();
        testCssCatalog();
        testConstrainedOptimizationCatalog();
        testSpectralAlgorithms();
        testLinearAlgebraExtensions();
        testChemistryAndLearningExtensions();
        testSearchAndNumberTheoryExtensions();
        testFaultToleranceExtensions();
        testPhysicalSurfaceAndPellSchedules();
        testNoisySurfaceSurgeryTransport();
        testNoisySurfaceBraidParityTransport();
        testRemainingPhaseEightReferences();
        testLearningExtensions();
        std::cout << "Simulator tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
