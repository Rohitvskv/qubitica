package com.kdei.qubitica

import androidx.compose.ui.graphics.Color

internal data class GateColors(val background: Color, val foreground: Color, val border: Color)

internal object GateColorRegistry {
    private val Identity = GateColors(Color(0xFFF1F5F9), Color(0xFF475569), Color(0xFF94A3B8))
    private val Pauli = GateColors(Color(0xFFDBEAFE), Color(0xFF1D4ED8), Color(0xFF60A5FA))
    private val Hadamard = GateColors(Color(0xFFE0E7FF), Color(0xFF4338CA), Color(0xFF818CF8))
    private val Phase = GateColors(Color(0xFFF3E8FF), Color(0xFF7E22CE), Color(0xFFC084FC))
    private val Rotation = GateColors(Color(0xFFFCE7F3), Color(0xFFBE185D), Color(0xFFF472B6))
    private val Universal = GateColors(Color(0xFFEDE9FE), Color(0xFF5B21B6), Color(0xFFA78BFA))
    private val Root = GateColors(Color(0xFFE0F2FE), Color(0xFF0369A1), Color(0xFF38BDF8))
    private val Controlled = GateColors(Color(0xFFCCFBF1), Color(0xFF0F766E), Color(0xFF2DD4BF))
    private val Swap = GateColors(Color(0xFFFFEDD5), Color(0xFFC2410C), Color(0xFFFB923C))
    private val Interaction = GateColors(Color(0xFFFFE4E6), Color(0xFFBE123C), Color(0xFFFB7185))
    private val MultiControlled = GateColors(Color(0xFFEDE9FE), Color(0xFF6D28D9), Color(0xFF8B5CF6))
    private val Reversible = GateColors(Color(0xFFFEF3C7), Color(0xFF92400E), Color(0xFFF59E0B))
    private val Fourier = GateColors(Color(0xFFCFFAFE), Color(0xFF155E75), Color(0xFF06B6D4))
    private val Oracle = GateColors(Color(0xFFFAE8FF), Color(0xFFA21CAF), Color(0xFFD946EF))
    private val Arithmetic = GateColors(Color(0xFFDCFCE7), Color(0xFF166534), Color(0xFF4ADE80))
    private val Fermionic = GateColors(Color(0xFFD1FAE5), Color(0xFF065F46), Color(0xFF34D399))
    private val HardwareInteraction = GateColors(Color(0xFFFEE2E2), Color(0xFFB91C1C), Color(0xFFF87171))
    private val Gaussian = GateColors(Color(0xFFCFFAFE), Color(0xFF0E7490), Color(0xFF22D3EE))
    private val NonGaussian = GateColors(Color(0xFFF3E8FF), Color(0xFF7E22CE), Color(0xFFA855F7))
    private val Topological = GateColors(Color(0xFFFFE4E6), Color(0xFF9F1239), Color(0xFFE11D48))
    private val Logical = GateColors(Color(0xFFECFCCB), Color(0xFF3F6212), Color(0xFF84CC16))
    private val ErrorCorrection = GateColors(Color(0xFFFEF9C3), Color(0xFF854D0E), Color(0xFFEAB308))

    val Fallback = Identity
    val Noise = HardwareInteraction
    val Condition = GateColors(Color(0xFFFFEDD5), Color(0xFF9A3412), Color(0xFFFB923C))
    val Barrier = GateColors(Color(0xFFE2E8F0), Color(0xFF64748B), Color(0xFF94A3B8))
    val Delay = GateColors(Color(0xFFF1F5F9), Color(0xFF334155), Color(0xFFCBD5E1))
    val Custom = GateColors(Color(0xFFEEF2FF), Color(0xFF4338CA), Color(0xFF818CF8))

    fun colors(gate: CircuitGate): GateColors = when (gate) {
        CircuitGate.I, CircuitGate.RESET -> Identity
        CircuitGate.X, CircuitGate.Y, CircuitGate.Z -> Pauli
        CircuitGate.H -> Hadamard
        CircuitGate.P, CircuitGate.S, CircuitGate.SDG, CircuitGate.T, CircuitGate.TDG -> Phase
        CircuitGate.RX, CircuitGate.RY, CircuitGate.RZ, CircuitGate.X90, CircuitGate.XM90,
        CircuitGate.Y90, CircuitGate.YM90, CircuitGate.X180, CircuitGate.Y180 -> Rotation
        CircuitGate.U, CircuitGate.U1, CircuitGate.U2, CircuitGate.U3 -> Universal
        CircuitGate.SQRT_X, CircuitGate.SQRT_X_DG, CircuitGate.SQRT_Y, CircuitGate.SQRT_Y_DG,
        CircuitGate.SQRT_Z, CircuitGate.SX, CircuitGate.SXDG -> Root
        CircuitGate.CX, CircuitGate.CY, CircuitGate.CZ, CircuitGate.CH, CircuitGate.CU, CircuitGate.CP,
        CircuitGate.CRX, CircuitGate.CRY, CircuitGate.CRZ, CircuitGate.CS, CircuitGate.CT -> Controlled
        CircuitGate.SWAP, CircuitGate.SQRT_SWAP, CircuitGate.SQRT_SWAP_DG, CircuitGate.ISWAP,
        CircuitGate.ISWAP_DG, CircuitGate.SQRT_ISWAP, CircuitGate.SQRT_ISWAP_DG, CircuitGate.FSIM -> Swap
        CircuitGate.RXX, CircuitGate.RYY, CircuitGate.RZZ, CircuitGate.RXY, CircuitGate.XX,
        CircuitGate.YY, CircuitGate.ZZ, CircuitGate.XY -> Interaction
        CircuitGate.CCX, CircuitGate.CCY, CircuitGate.CCZ, CircuitGate.CCH, CircuitGate.CCP,
        CircuitGate.CSWAP, CircuitGate.MCX, CircuitGate.MCY, CircuitGate.MCZ, CircuitGate.MCU,
        CircuitGate.MCP -> MultiControlled
        CircuitGate.MARGOLUS, CircuitGate.PERES, CircuitGate.MEASURE -> Reversible
        CircuitGate.QFT, CircuitGate.INVERSE_QFT -> Fourier
        CircuitGate.GROVER_DIFFUSION, CircuitGate.PHASE_ORACLE, CircuitGate.BOOLEAN_ORACLE,
        CircuitGate.REFLECTION, CircuitGate.HOUSEHOLDER -> Oracle
        CircuitGate.ADDER, CircuitGate.SUBTRACTOR, CircuitGate.INCREMENTER, CircuitGate.DECREMENTER,
        CircuitGate.COMPARATOR, CircuitGate.CARRY, CircuitGate.INVERSE_CARRY -> Arithmetic
        CircuitGate.GIVENS, CircuitGate.MATCHGATE, CircuitGate.FSWAP, CircuitGate.FERMIONIC_SIMULATION -> Fermionic
        CircuitGate.MS, CircuitGate.ECR, CircuitGate.CR -> HardwareInteraction
        CircuitGate.BRAID, CircuitGate.ANYON_BRAID, CircuitGate.MAJORANA_BRAID -> Topological
        CircuitGate.LOGICAL_X, CircuitGate.LOGICAL_Y, CircuitGate.LOGICAL_Z, CircuitGate.LOGICAL_H,
        CircuitGate.LOGICAL_S, CircuitGate.LOGICAL_T, CircuitGate.LOGICAL_CNOT -> Logical
    }

    fun colors(gate: SpecialGate): GateColors = when (gate) {
        SpecialGate.BEAM, SpecialGate.DISPLACEMENT, SpecialGate.ROTATION, SpecialGate.SQUEEZING,
        SpecialGate.TWO_MODE, SpecialGate.CZ, SpecialGate.SUM -> Gaussian
        SpecialGate.CUBIC, SpecialGate.KERR, SpecialGate.PARITY, SpecialGate.ADD, SpecialGate.SUBTRACT -> NonGaussian
        SpecialGate.FUSION -> Topological
        SpecialGate.MAGIC, SpecialGate.STABILIZER, SpecialGate.SYNDROME -> ErrorCorrection
    }
}
