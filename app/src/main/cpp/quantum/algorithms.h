#pragma once

#include "circuit.h"
#include "encoded_gates.h"

#include <cstdint>

namespace qubitica::algorithms {

// All integer labels use qubit zero as the least significant bit.
Circuit deutsch(bool f0, bool f1);
Circuit deutschJozsa(std::size_t inputBits, const std::vector<std::size_t>& trueInputs);
Circuit bernsteinVazirani(std::size_t inputBits, std::size_t secret);

// Truth table implements |x,y> -> |x,y XOR f(x)>.
// The caller supplies a promised Simon oracle.
Circuit simon(const std::vector<std::size_t>& truthTable);
std::optional<std::size_t> recoverSimonPeriod(std::size_t inputBits,
                                             const std::vector<std::size_t>& samples);

// A basis input makes this transform directly inspectable with the state engine.
// When present, phaseDistance drops controlled rotations beyond that wire distance.
Circuit fourier(std::size_t inputBits, std::size_t input,
                std::optional<std::size_t> phaseDistance = {}, bool inverse = false);

// Estimate the phase of diag(1, exp(2πi*phase)) on its |1> eigenstate.
Circuit phaseEstimation(std::size_t precisionBits, double phase);

// Uniform state preparation and a phase oracle specified by the marked basis states.
Circuit grover(std::size_t inputBits, const std::vector<std::size_t>& marked,
               std::optional<std::size_t> iterations = {});
// Single-qubit state preparation Ry(2 asin(sqrt(probability))) and a |1> predicate.
Circuit amplitudeAmplification(double probability, std::size_t iterations);
Circuit fixedPointGrover(std::size_t inputBits, const std::vector<std::size_t>& marked,
                         std::size_t depth);

enum class Extremum { Minimum, Maximum };
struct ExtremumResult {
    std::size_t index;
    double value;
    std::size_t oracleQueries;
};
// Threshold-search simulation for an explicit table. Each improvement is sampled.
ExtremumResult quantumExtremum(const std::vector<double>& values, Extremum direction,
                              std::size_t budget, std::uint64_t seed);
Circuit amplitudeEstimation(std::size_t precisionBits, double probability);
Circuit quantumCounting(std::size_t inputBits, const std::vector<std::size_t>& marked,
                        std::size_t precisionBits);
double amplitudeFromPhaseBin(std::size_t precisionBits, std::size_t bin);

// Output bit 2 is Bob's result. If verify is true he measures in the input state's basis.
Circuit teleportation(double theta, double phi, bool verify = true);
Circuit superdenseCoding(std::size_t message);

// Educational modular arithmetic for composite moduli up to 31.
Circuit orderFinding(std::size_t base, std::size_t modulus, std::size_t precisionBits);
std::optional<std::size_t> recoverOrder(std::size_t base, std::size_t modulus,
                                       std::size_t precisionBits,
                                       const std::vector<std::size_t>& phaseBins);
std::optional<std::pair<std::size_t, std::size_t>> shorFactor(
    std::size_t modulus, std::size_t base, std::size_t shots, std::uint64_t seed);
enum class Basis { Z, X };
Circuit bb84Round(bool bit, Basis alice, Basis bob, std::optional<Basis> eve = {});

struct Bb84Result {
    std::vector<bool> aliceKey;
    std::vector<bool> bobKey;
    std::size_t errors = 0;
};
// Educational intercept/resend simulation. The error count uses all sifted bits.
Bb84Result bb84(std::size_t rounds, std::uint64_t seed, bool intercept = false);

// The two high outcome bits are the endpoint measurements in Z or X.
Circuit entanglementSwapping(Basis basis = Basis::Z);
// Protects an arbitrary one-qubit input against the selected single error type.
Circuit repetitionCode(bool phaseFlip, double theta, double phi,
                       std::optional<Qubit> errorWire = {}, bool verify = true);

struct HamiltonianTerm {
    double coefficient;
    std::vector<PauliTerm> operators;
};
enum class ProductFormula { First, Second, Fourth };
Circuit hamiltonianEvolution(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                             double time, std::size_t steps,
                             ProductFormula order = ProductFormula::Second);

Circuit cyclicHiddenSubgroup(const std::vector<std::size_t>& cosetLabels);
std::size_t recoverCyclicPeriod(std::size_t groupOrder, const std::vector<std::size_t>& samples);
Circuit discreteLogCircuit(std::size_t generator, std::size_t element,
                           std::size_t modulus, std::size_t order);
std::optional<std::size_t> shorDiscreteLog(std::size_t generator, std::size_t element,
    std::size_t modulus, std::size_t order, std::size_t shots, std::uint64_t seed);

} // namespace qubitica::algorithms
