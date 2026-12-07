package com.kdei.qubitica

enum class CircuitGate(val id: String, val usesControl: Boolean = false, val usesAngle: Boolean = false, val usesSecondTarget: Boolean = false, val usesSecondControl: Boolean = false,
    val extraTargetsAllowed: Boolean = false, val minExtraTargets: Int = 0,
    val extraControlsAllowed: Boolean = false, val extraAngleCount: Int = 0
) {
    H("H"), X("X"), Y("Y"), Z("Z"), S("S"), T("T"),
    RX("Rx", usesAngle = true), RY("Ry", usesAngle = true), RZ("Rz", usesAngle = true),
    CX("CX", usesControl = true), CZ("CZ", usesControl = true),
    I("I"), SDG("Sdg"), TDG("Tdg"), SX("SX"), SXDG("SXdg"), P("P", usesAngle = true),
    CY("CY", usesControl = true), CH("CH", usesControl = true),
    CS("CS", usesControl = true), CT("CT", usesControl = true),
    CP("CP", usesControl = true, usesAngle = true),
    CRX("CRx", usesControl = true, usesAngle = true),
    CRY("CRy", usesControl = true, usesAngle = true),
    CRZ("CRz", usesControl = true, usesAngle = true),
    SWAP("SWAP", usesSecondTarget = true), ISWAP("ISwap", usesSecondTarget = true),
    RXX("RXX", usesAngle = true, usesSecondTarget = true),
    RYY("RYY", usesAngle = true, usesSecondTarget = true),
    RZZ("RZZ", usesAngle = true, usesSecondTarget = true),
    SQRT_X("SqrtX"), SQRT_X_DG("SqrtXdg"), SQRT_Y("SqrtY"), SQRT_Y_DG("SqrtYdg"), SQRT_Z("SqrtZ"),
    X90("X90"), XM90("Xm90"), Y90("Y90"), YM90("Ym90"), X180("X180"), Y180("Y180"),
    U1("U1", usesAngle = true),
    SQRT_SWAP("SqrtSwap", usesSecondTarget = true), SQRT_SWAP_DG("SqrtSwapdg", usesSecondTarget = true),
    ISWAP_DG("ISwapdg", usesSecondTarget = true), SQRT_ISWAP("SqrtISwap", usesSecondTarget = true),
    SQRT_ISWAP_DG("SqrtISwapdg", usesSecondTarget = true),
    RXY("RXY", usesAngle = true, usesSecondTarget = true),
    XX("XX", usesSecondTarget = true), YY("YY", usesSecondTarget = true),
    ZZ("ZZ", usesSecondTarget = true), XY("XY", usesSecondTarget = true),
    FSWAP("FSwap", usesSecondTarget = true), GIVENS("Givens", usesAngle = true, usesSecondTarget = true),
    MS("MS", usesAngle = true, usesSecondTarget = true), ECR("ECR", usesSecondTarget = true),
    CR("CR", usesAngle = true, usesSecondTarget = true),
    CCX("CCX", usesControl = true, usesSecondControl = true),
    CCY("CCY", usesControl = true, usesSecondControl = true),
    CCZ("CCZ", usesControl = true, usesSecondControl = true),
    CCH("CCH", usesControl = true, usesSecondControl = true),
    CCP("CCP", usesControl = true, usesAngle = true, usesSecondControl = true),
    CSWAP("CSWAP", usesControl = true, usesSecondTarget = true),
    U("U", usesAngle = true, extraAngleCount = 2),
    U2("U2", usesAngle = true, extraAngleCount = 1),
    U3("U3", usesAngle = true, extraAngleCount = 2),
    CU("CU", usesControl = true, usesAngle = true, extraAngleCount = 3),
    FSIM("FSim", usesAngle = true, usesSecondTarget = true, extraAngleCount = 1),
    MCX("MCX", usesControl = true, extraControlsAllowed = true),
    MCY("MCY", usesControl = true, extraControlsAllowed = true),
    MCZ("MCZ", usesControl = true, extraControlsAllowed = true),
    MCP("MCP", usesControl = true, usesAngle = true, extraControlsAllowed = true),
    QFT("QFT", extraTargetsAllowed = true),
    INVERSE_QFT("InverseQFT", extraTargetsAllowed = true),
    MARGOLUS("Margolus", usesSecondTarget = true, extraTargetsAllowed = true, minExtraTargets = 1),
    PERES("Peres", usesSecondTarget = true, extraTargetsAllowed = true, minExtraTargets = 1),
    MCU("MCU", usesControl = true, usesAngle = true, extraControlsAllowed = true, extraAngleCount = 3),
    FERMIONIC_SIMULATION("FermionicSimulation", usesAngle = true, usesSecondTarget = true, extraAngleCount = 1),
    MATCHGATE("Matchgate", usesAngle = true, usesSecondTarget = true, extraAngleCount = 6),
    GROVER_DIFFUSION("GroverDiffusion", extraTargetsAllowed = true),
    PHASE_ORACLE("PhaseOracle", extraTargetsAllowed = true),
    BOOLEAN_ORACLE("BooleanOracle", extraTargetsAllowed = true),
    REFLECTION("Reflection", extraTargetsAllowed = true),
    HOUSEHOLDER("Householder", extraTargetsAllowed = true),
    ADDER("Adder", extraTargetsAllowed = true),
    SUBTRACTOR("Subtractor", extraTargetsAllowed = true),
    INCREMENTER("Incrementer", extraTargetsAllowed = true),
    DECREMENTER("Decrementer", extraTargetsAllowed = true),
    COMPARATOR("Comparator", extraTargetsAllowed = true),
    CARRY("Carry", extraTargetsAllowed = true, minExtraTargets = 3),
    INVERSE_CARRY("InverseCarry", extraTargetsAllowed = true, minExtraTargets = 3),
    BRAID("Braid", usesAngle = true, extraAngleCount = 1),
    ANYON_BRAID("AnyonBraid", usesAngle = true, extraAngleCount = 1),
    MAJORANA_BRAID("MajoranaBraid", usesAngle = true, extraTargetsAllowed = true, extraAngleCount = 1),
    LOGICAL_X("LogicalX", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_Y("LogicalY", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_Z("LogicalZ", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_H("LogicalH", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_S("LogicalS", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_T("LogicalT", extraTargetsAllowed = true, minExtraTargets = 2),
    LOGICAL_CNOT("LogicalCnot", extraTargetsAllowed = true, minExtraTargets = 5),
    MEASURE("Measure"), RESET("Reset");

    val usesMarkedInputs get() = this == PHASE_ORACLE || this == BOOLEAN_ORACLE
    val usesReflectionAxis get() = this == REFLECTION || this == HOUSEHOLDER
}

enum class SimulatorBackend(val id: String, val title: String, val maxQubits: Int) {
    STATE_VECTOR("state-vector", "State vector", 20),
    STABILIZER("stabilizer", "Stabilizer", 128),
    DENSITY_MATRIX("density-matrix", "Density matrix", 10),
    MPS("mps", "Matrix product state", 64)
}

data class ClassicalCondition(val bit: Int, val expected: Boolean)

data class CircuitStep(
    val gate: CircuitGate,
    val target: Int,
    val control: Int? = null,
    val angleRadians: Double? = null,
    val secondTarget: Int? = null,
    val condition: ClassicalCondition? = null,
    val secondControl: Int? = null,
    val additionalTargets: List<Int> = emptyList(),
    val additionalControls: List<Int> = emptyList(),
    val additionalAngles: List<Double> = emptyList(),
    val measurementBit: Int? = null,
    val markedInputs: List<Int> = emptyList(),
    val reflectionAxis: List<ComplexStateValue> = emptyList()
) {
    val targets get() = listOfNotNull(target, secondTarget) + additionalTargets
    val controls get() = listOfNotNull(control, secondControl) + additionalControls
    val angles get() = listOfNotNull(angleRadians) + additionalAngles
    val recordedBit get() = measurementBit ?: target

    fun validate(qubits: Int, classicalBits: Int) {
        val operands = targets + controls
        require(operands.all { it in 0 until qubits } && operands.distinct().size == operands.size)
        require(gate.usesControl == (control != null) && gate.usesSecondControl == (secondControl != null))
        require(gate.usesSecondTarget == (secondTarget != null) && gate.usesAngle == (angleRadians != null))
        require(gate.extraTargetsAllowed || additionalTargets.isEmpty())
        require(additionalTargets.size >= gate.minExtraTargets)
        if (gate.minExtraTargets > 0) require(additionalTargets.size == gate.minExtraTargets)
        require(gate.extraControlsAllowed || additionalControls.isEmpty())
        require(additionalAngles.size == gate.extraAngleCount && angles.all { it.isFinite() })
        require(gate.usesMarkedInputs || markedInputs.isEmpty())
        require(markedInputs.size <= 4096 && markedInputs.all { it >= 0 })
        require(gate.usesReflectionAxis || reflectionAxis.isEmpty())
        if (gate.usesReflectionAxis) {
            require(targets.size in 1..8 && reflectionAxis.size == 1 shl targets.size)
            require(reflectionAxis.all { it.real.isFinite() && it.imaginary.isFinite() })
            val norm = reflectionAxis.sumOf { it.real * it.real + it.imaginary * it.imaginary }
            require(kotlin.math.abs(norm - 1.0) <= 1e-9)
        }
        if (gate == CircuitGate.MEASURE) {
            require(recordedBit in 0 until classicalBits && condition == null)
        } else {
            require(measurementBit == null && (condition == null || condition.bit in 0 until classicalBits))
        }
    }
}

data class CircuitDocument(
    val title: String = "Untitled circuit",
    val qubits: Int = 2,
    val steps: List<CircuitStep> = emptyList(),
    val classicalBits: Int? = null
) {
    val classicalWidth get() = classicalBits ?: qubits
    companion object {
        const val MAX_QUBITS = 128
        const val MAX_CLASSICAL_BITS = 128
        const val MAX_STEPS = 2000

        fun bellPair() = CircuitDocument("Bell pair", 2, listOf(
            CircuitStep(CircuitGate.H, 0),
            CircuitStep(CircuitGate.CX, 1, control = 0)
        ))
    }
}

