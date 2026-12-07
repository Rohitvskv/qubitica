#pragma once
#include "algorithms.h"

namespace qubitica::algorithms {

enum class PolarizationBasis { Z, X, Y };
Bb84Result b92(std::size_t rounds, std::uint64_t seed);
Bb84Result sixStateQkd(std::size_t rounds, std::uint64_t seed, bool intercept = false);

struct BellKeyResult {
    Bb84Result key;
    double chsh;
};
BellKeyResult e91(std::size_t shotsPerSetting, std::uint64_t seed);

// Share a classical bit using a GHZ phase. Zero or two Y measurements are allowed.
Circuit ghzSecretSharing(bool secret, const std::vector<Qubit>& yWires);
Circuit quantumRepeater(std::size_t links, Basis endpointBasis);
Circuit clusterRotation(double theta, double phi, double angle, bool verify = true);

struct PurificationResult {
    double fidelity;
    double success;
};
// BBPSSW recurrence on independently prepared Werner pairs with ideal local gates.
PurificationResult purifyWernerPair(double fidelity);
PurificationResult distillWernerPairs(double fidelity, std::size_t rounds);

Bb84Result sarg04(std::size_t rounds, std::uint64_t seed);

struct DecoyEstimate {
    double signalGain, weakGain, vacuumGain;
    double singlePhotonYieldLower;
};
DecoyEstimate vacuumWeakDecoy(double signal, double weak, double transmittance, double dark);

struct EntanglementLink { std::size_t first, second; double success; };
struct EntanglementRoute { std::vector<std::size_t> path; double success; };
std::optional<EntanglementRoute> entanglementRoute(std::size_t nodes,
    const std::vector<EntanglementLink>& links, std::size_t source, std::size_t destination);
Circuit distributedCnot(double thetaControl, double phiControl,
                        double thetaTarget, double phiTarget, bool verify = true);

Bb84Result mdiQkd(std::size_t rounds, std::uint64_t seed);
double collectiveAttackKeyFraction(double chsh, double bitError);

struct CommitmentCheck { std::size_t compared, disagreements; };
CommitmentCheck bb84Commitment(std::size_t rounds, Basis committed, Basis opened,
                               bool deferredEntangledOpening, std::uint64_t seed);
struct CoinFlip { bool outcome, accepted; };
CoinFlip quantumCoinFlip(std::size_t rounds, std::uint64_t seed);

struct BlindRotation { Circuit circuit; unsigned announcement; };
BlindRotation blindRotation(double theta, double phi, unsigned targetAngle,
                            unsigned clientMask, bool flip, bool verify = true);

// Coherifies a topologically ordered binary linear network code. Input
// preparation uses the first k wires; outputs must decode them in the same order.
Circuit coherentNetworkCode(Circuit input, const std::vector<std::vector<Qubit>>& xorEdges,
                            const std::vector<Qubit>& outputs);
StateVector signatureFingerprint(unsigned privateLabel);
std::size_t verifySignatureFingerprint(const StateVector& publicKey, unsigned disclosedLabel,
                                      std::size_t copies, std::uint64_t seed);

struct DeviceIndependentKey { BellKeyResult observed; double asymptoticFraction; };
DeviceIndependentKey deviceIndependentQkd(std::size_t shotsPerSetting, std::uint64_t seed);

struct SignaturePublicKey { StateVector zero, one; };
SignaturePublicKey publishSignatureKey(unsigned zeroLabel, unsigned oneLabel);
bool verifyQuantumSignature(const SignaturePublicKey& publicKey, bool message,
    unsigned disclosedLabel, std::size_t copies, std::uint64_t seed);

} // namespace qubitica::algorithms
