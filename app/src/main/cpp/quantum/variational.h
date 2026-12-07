#pragma once
#include "algorithms.h"
#include "density_matrix.h"
#include <string>

namespace qubitica::algorithms {

struct VariationalResult {
    Circuit circuit;
    std::vector<double> parameters;
    double objective;
};

Circuit rotationAnsatz(std::size_t qubits, const std::vector<double>& parameters);
double pauliEnergy(const StateVector& state, const std::vector<HamiltonianTerm>& terms);
VariationalResult vqe(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                      const std::vector<double>& initial, std::size_t sweeps = 48);
// One excitation on two spin orbitals, prepared from |01>.
VariationalResult singleExcitationVqe(const std::vector<HamiltonianTerm>& terms,
                                      double initial = 0, std::size_t sweeps = 48);
VariationalResult deflatedVqe(std::size_t qubits, const std::vector<HamiltonianTerm>& terms,
                              const Circuit& previous, double penalty,
                              const std::vector<double>& initial, std::size_t sweeps = 48);

struct AdaptiveVqeResult {
    VariationalResult variational;
    std::vector<std::size_t> selectedOperators;
};
AdaptiveVqeResult adaptiveVqe(const Circuit& reference, const std::vector<HamiltonianTerm>& terms,
    const std::vector<std::vector<PauliTerm>>& pool, std::size_t layers, double tolerance = 1e-6);
// Two-dimensional quantum subspace from the reference and one Pauli excitation.
std::pair<double, double> quantumSubspace(const StateVector& reference,
    const std::vector<HamiltonianTerm>& hamiltonian, const std::vector<PauliTerm>& excitation);

struct WeightedEdge { Qubit first, second; double weight = 1; };
struct Literal { Qubit wire; bool positive; };
using Clause = std::vector<Literal>;

// Cost is indexed by the computational basis. The return objective is the
// expected cost to maximize. The initial vector contains alternating gamma and beta.
VariationalResult qaoa(std::size_t qubits, const std::vector<double>& cost,
                       const std::vector<double>& initial, std::size_t sweeps = 48);
VariationalResult maxCut(std::size_t qubits, const std::vector<WeightedEdge>& edges,
                         const std::vector<double>& initial, std::size_t sweeps = 48);
VariationalResult maxSat(std::size_t qubits, const std::vector<Clause>& clauses,
                         const std::vector<double>& initial, std::size_t sweeps = 48);

Circuit adiabaticOptimization(std::size_t qubits, const std::vector<HamiltonianTerm>& problem,
                              double duration, std::size_t slices);
VariationalResult alternatingFixedWeight(std::size_t qubits, std::size_t hammingWeight,
    const std::vector<double>& cost, const std::vector<double>& initial, std::size_t sweeps = 48);

using Features = std::vector<double>;
Circuit featureMap(const Features& features);
double fidelityKernel(const Features& left, const Features& right);
std::vector<std::vector<double>> kernelMatrix(const std::vector<Features>& examples);
std::size_t quantumNearestNeighbor(const std::vector<Features>& examples, const Features& query);
std::vector<std::size_t> kernelKMeans(const std::vector<Features>& examples, std::size_t clusters,
                                     std::size_t iterations);
Circuit quantumNeuralNetwork(const Features& inputs, const std::vector<double>& weights);
VariationalResult trainBinaryClassifier(const std::vector<Features>& inputs,
                                       const std::vector<bool>& labels,
                                       const std::vector<double>& initial, std::size_t sweeps = 48);

struct QuantumSvm {
    std::vector<Features> support;
    std::vector<double> weights;
    double bias;
    double decision(const Features& query) const;
};
QuantumSvm trainQuantumSvm(const std::vector<Features>& examples,
                           const std::vector<bool>& labels, double penalty,
                           std::size_t iterations = 1000);

VariationalResult trainBornMachine(std::size_t qubits, const std::vector<double>& target,
    const std::vector<double>& initial, std::size_t sweeps = 48);
VariationalResult trainAutoencoder(const std::vector<StateVector>& training, std::size_t retained,
    const std::vector<double>& initial, std::size_t sweeps = 48);
DensityMatrix reconstructAutoencoder(const StateVector& input, std::size_t retained,
                                    const std::vector<double>& weights);

Circuit convolutionalNetwork(const Features& inputs, const std::vector<double>& weights);
VariationalResult trainConvolutionalClassifier(const std::vector<Features>& inputs,
    const std::vector<bool>& labels, const std::vector<double>& initial, std::size_t sweeps = 48);

struct AnnealingResult { std::string configuration; double energy; };
AnnealingResult annealIsing(const std::vector<double>& fields, const std::vector<WeightedEdge>& couplings,
    double duration, std::size_t slices, std::size_t shots, std::uint64_t seed);

struct BoltzmannResult { std::vector<double> weights, probabilities; double crossEntropy; };
BoltzmannResult trainQuantumBoltzmann(std::size_t qubits, const std::vector<double>& target,
    const std::vector<std::vector<PauliTerm>>& operators, const std::vector<double>& initial,
    double inverseTemperature, std::size_t sweeps = 32);

struct BanditPolicy { std::vector<double> angles; double expectedReward; };
BanditPolicy trainQuantumBandit(const std::vector<std::pair<double,double>>& rewards,
    std::size_t episodes, double rate, std::uint64_t seed);

struct SdpConstraint { std::vector<HamiltonianTerm> terms; double upper; };
struct SdpFeasibility {
    DensityMatrix state;
    double maxViolation;
    bool feasible; // False means the search did not find a witness within its budget.
};
// A bounded Gibbs-state reference for trace-one semidefinite feasibility.
SdpFeasibility quantumSdpFeasibility(std::size_t qubits,
    const std::vector<SdpConstraint>& constraints, std::size_t updates,
    double learningRate, double tolerance);

} // namespace qubitica::algorithms
