#pragma once
#include "decoders.h"

namespace qubitica::algorithms {

struct MagicDistillation { double acceptance; double logicalError; };
MagicDistillation distillMagic15(double error);

struct BaconShorPatch {
    CssChecks stabilizers;
    std::vector<std::vector<std::size_t>> xGauge, zGauge;
};
BaconShorPatch baconShorPatch(std::size_t side);
std::vector<PauliTerm> baconShorSingleFaultRecovery(const std::vector<bool>& xSyndrome,
    const std::vector<bool>& zSyndrome);
CssChecks sevenQubitColorCode();

// Bits 0..weight-2 are verification, bit weight-1 rejects the cat, and higher bits give syndrome parity.
Circuit verifiedCatSyndrome(Circuit preparation, const std::vector<PauliTerm>& check,
                            std::optional<std::size_t> catBitFlip = {});

// Logical-patch-level ZZ merge, XX merge, ancilla split/readout, and frame correction.
Circuit latticeSurgeryCnot(double controlTheta, double controlPhi,
    double targetTheta, double targetPhi, bool verify = true);

struct LatticePoint { int x, y; };
enum class SurfaceDefect { ZCut, XCut };
struct SurfaceBraid { int winding; Circuit logicalOperation; };
// Logical action of one defect moving along a closed unit-step lattice path.
SurfaceBraid surfaceCodeBraid(const std::vector<LatticePoint>& path, LatticePoint fixed,
    SurfaceDefect movingType, SurfaceDefect fixedType);

// One reused ancilla measures the reported checks. Each stage is repeated d times.
enum class SurfaceStage { Separate, Seam, Split, ExpandDefect, ShrinkDefect };
struct SurfaceCheckRound {
    SurfaceStage stage;
    std::size_t firstBit;
    std::vector<std::vector<PauliTerm>> checks;
};
struct PhysicalSurfaceSchedule {
    Circuit circuit;
    std::vector<SurfaceCheckRound> rounds;
};
// Adjacent distance-d rotated patches. The seam check product measures logical ZZ.
PhysicalSurfaceSchedule surfaceSurgerySchedule(std::size_t distance);
// Code deformation on a toric grid. One face or vertex check is released at the moving hole.
PhysicalSurfaceSchedule surfaceBraidSchedule(std::size_t distance,
    const std::vector<LatticePoint>& path, LatticePoint movingPartner,
    LatticePoint fixed, LatticePoint fixedPartner, SurfaceDefect movingType);

} // namespace qubitica::algorithms
