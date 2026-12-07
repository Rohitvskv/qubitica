package com.kdei.qubitica

import java.text.NumberFormat
import kotlin.math.PI
import kotlin.math.sin
import kotlin.math.roundToInt

data class AlgorithmParameter(
    val label: String, val default: Double, val min: Double, val max: Double,
    val whole: Boolean = false, val choices: Map<Int, String> = emptyMap()
) {
    fun valid(value: Double) = value.isFinite() && value in min..max &&
        (!whole || value == value.toInt().toDouble()) &&
        (choices.isEmpty() || value.toInt() in choices)

    fun display(value: Double) = if (whole) value.toInt().toString() else value.toString()
}

private fun integer(label: String, default: Int, min: Int, max: Int) =
    AlgorithmParameter(label, default.toDouble(), min.toDouble(), max.toDouble(), whole = true)

private fun option(label: String, default: Int, vararg choices: Pair<Int, String>) =
    AlgorithmParameter(label, default.toDouble(), choices.minOf { it.first }.toDouble(),
        choices.maxOf { it.first }.toDouble(), whole = true, choices = mapOf(*choices))

private fun angle(label: String, default: Double) = AlgorithmParameter(label, default, -2 * PI, 2 * PI)
private fun width(max: Int = 6) = integer("Input qubits", 3, 1, max)
private fun basisLabel(label: String, default: Int) = integer(label, default, 0, 63)
private fun errorWire() = option("Injected error", 1, -1 to "None", 0 to "q0", 1 to "q1", 2 to "q2")

private fun orderBase() = option("Base", 2, 2 to "2", 7 to "7", 11 to "11")
private fun basis(label: String) = option(label, 0, 0 to "Z basis", 1 to "X basis")

enum class AlgorithmExample(
    val id: String, val title: String, val description: String,
    vararg val parameters: AlgorithmParameter
) {
    DEUTSCH("deutsch", "Deutsch", "Distinguish a balanced oracle from a constant oracle.",
        option("f(0)", 0, 0 to "0", 1 to "1"), option("f(1)", 1, 0 to "0", 1 to "1")),
    DEUTSCH_JOZSA("deutsch-jozsa", "Deutsch–Jozsa", "Classify a promised constant or balanced oracle.",
        width(5), option("Oracle", 2, 0 to "Constant zero", 1 to "Constant one", 2 to "Balanced parity")),
    BERNSTEIN_VAZIRANI("bernstein-vazirani", "Bernstein–Vazirani", "Recover a hidden bit string.",
        width(), basisLabel("Secret (decimal)", 5)),
    GROVER("grover", "Grover search", "Amplify a marked basis state.",
        width(), basisLabel("Marked state (decimal)", 5), integer("Iterations (−1 = automatic)", -1, -1, 16)),
    FIXED_POINT("fixed-point", "Fixed-point Grover search", "Amplify a marked state using the fixed-point recursion.",
        width(4), basisLabel("Marked state (decimal)", 5), integer("Recursion depth", 1, 0, 2)),
    FOURIER("fourier", "Quantum Fourier transform", "Transform a computational basis state.",
        width(), basisLabel("Input state (decimal)", 3),
        option("Direction", 0, 0 to "Forward", 1 to "Inverse")),
    PHASE_ESTIMATION("phase-estimation", "Phase estimation", "Estimate an eigenphase in turns.",
        integer("Precision bits", 3, 1, 6), AlgorithmParameter("Phase in turns", 0.375, 0.0, 1.0)),
    AMPLITUDE_ESTIMATION("amplitude-estimation", "Amplitude estimation", "Estimate the probability of a prepared outcome.",
        integer("Precision bits", 3, 1, 6), AlgorithmParameter("Prepared probability", 0.5, 0.0, 1.0)),
    TELEPORTATION("teleportation", "Quantum teleportation", "Teleport a prepared state and check Bob’s verification bit.",
        angle("Input theta", 0.9), angle("Input phi", 0.3)),
    SUPERDENSE("superdense", "Superdense coding", "Recover a two-bit message from a shared Bell pair.",
        integer("Message (decimal)", 2, 0, 3)),
    SWAPPING("entanglement-swapping", "Entanglement swapping", "Compare the two remote measurement results.",
        option("Measurement basis", 0, 0 to "Z basis", 1 to "X basis")),
    BIT_FLIP_CODE("bit-flip-code", "Three-qubit bit-flip code", "Recover a qubit after an optional bit flip.",
        angle("Input theta", 0.9), angle("Input phi", 0.3), errorWire()),
    PHASE_FLIP_CODE("phase-flip-code", "Three-qubit phase-flip code", "Recover a qubit after an optional phase flip.",
        angle("Input theta", 0.9), angle("Input phi", 0.3), errorWire()),
    SIMON("simon", "Simon's algorithm", "Recover the hidden XOR period of a promised two-to-one oracle.",
        width(4), integer("Hidden period", 3, 1, 15)),
    APPROXIMATE_QFT("approximate-qft", "Approximate QFT", "Apply a Fourier transform with a cutoff on controlled rotations.",
        width(), basisLabel("Input state (decimal)", 3), integer("Maximum wire distance", 1, 0, 5)),
    AMPLIFICATION("amplification", "Amplitude amplification", "Amplify the |1⟩ component of a prepared qubit.",
        AlgorithmParameter("Initial probability", 0.25, 0.0, 1.0), integer("Iterations", 1, 0, 16)),
    COUNTING("counting", "Quantum counting", "Estimate how many consecutive basis states, starting at zero, are marked.",
        width(3), integer("Marked states", 2, 0, 8), integer("Precision bits", 4, 1, 4)),
    ORDER_FINDING("order-finding", "Quantum order finding", "Estimate the multiplicative order of a base modulo 15.",
        orderBase(), integer("Precision bits", 4, 2, 6)),
    SHOR_FACTOR("shor-factor", "Shor factoring (15)", "Use sampled phase bins to recover an order and factor 15.",
        orderBase(), integer("Precision bits", 4, 2, 6)),
    DISCRETE_LOG("discrete-log", "Shor discrete logarithm (mod 5)", "Recover the exponent of a nonzero element in the group generated by 2 modulo 5.",
        integer("Group element", 3, 1, 4)),
    HIDDEN_SUBGROUP("hidden-subgroup", "Cyclic hidden subgroup", "Use Fourier samples to recover the period of a coset oracle over integers modulo 8.",
        option("Oracle period", 2, 1 to "1", 2 to "2", 4 to "4", 8 to "8")),
    HHL("hhl", "HHL linear-system solver", "Prepare a solution for diag(1, 2) with a configurable real right-hand side. Read the success ancilla.",
        angle("Right-hand side angle", 0.8), integer("Precision bits", 3, 2, 6)),
    TROTTER("trotter", "Trotter–Suzuki Hamiltonian simulation", "Evolve one qubit under X + Z with first-, second-, or fourth-order product formulas.",
        angle("Evolution time", 0.7), integer("Time slices", 4, 1, 12), option("Product formula", 2, 1 to "First order", 2 to "Second order", 4 to "Fourth order")),
    DISCRETE_WALK("discrete-walk", "Discrete-time quantum walk", "Walk around a cycle with a quantum coin.",
        integer("Position qubits", 3, 1, 4), basisLabel("Start vertex", 0), integer("Walk steps", 4, 1, 12)),
    CONTINUOUS_WALK("continuous-walk", "Continuous-time quantum walk", "Evolve on a three-vertex path using its adjacency Hamiltonian.",
        integer("Start vertex", 0, 0, 2), AlgorithmParameter("Evolution time", 1.0, 0.0, 4.0), integer("Time slices", 6, 1, 12)),
    WALK_SEARCH("walk-search", "Quantum walk search", "Search a complete graph for one marked vertex.",
        integer("Position qubits", 2, 1, 2), basisLabel("Marked vertex", 3), integer("Time slices", 32, 1, 48)),
    VQE("vqe", "VQE (two-qubit Ising)", "Optimize a rotation ansatz for the two-qubit ZZ Hamiltonian.",
        angle("Initial rotation", 0.8), integer("Optimizer sweeps", 12, 1, 32)),
    UCC_VQE("ucc-vqe", "UCC-VQE (two orbitals)", "Optimize a single excitation of two orbitals under Z on the first wire.",
        angle("Initial excitation", 0.6), integer("Optimizer sweeps", 12, 1, 32)),
    QAOA("qaoa", "QAOA Max-Cut", "Optimize a one-layer QAOA circuit for Max-Cut on a triangle.",
        angle("Initial gamma", 0.6), angle("Initial beta", 0.4), integer("Optimizer sweeps", 12, 1, 32)),
    BB84("bb84", "BB84 key distribution", "Run one BB84 transmission with configurable sender, receiver, and intercept bases.",
        option("Prepared bit", 1, 0 to "0", 1 to "1"), basis("Alice’s basis"), basis("Bob’s basis"), option("Eve", -1, -1 to "None", 0 to "Z basis", 1 to "X basis")),
    SECRET_SHARING("secret-sharing", "Quantum secret sharing", "Encode a bit into a GHZ state and recover it from three measurement results.",
        option("Secret bit", 1, 0 to "0", 1 to "1")),
    REPEATER("repeater", "Quantum repeater", "Connect Bell pairs by entanglement swapping and compare the two endpoint measurements.",
        integer("Links", 3, 1, 4), basis("Endpoint basis")),
    CLUSTER_ROTATION("cluster-rotation", "Measurement-based quantum computation", "Apply and verify a rotation using a two-qubit cluster state.",
        angle("Input theta", 0.9), angle("Input phi", 0.3), angle("Rotation", 1.1)),
    MAGIC_INJECTION("magic-injection", "Magic-state injection", "Inject a T operation and verify it on a prepared qubit.",
        angle("Input theta", 0.9), angle("Input phi", 0.3)),
    ADAPT_VQE("adapt-vqe", "ADAPT-VQE (one qubit)", "Select Pauli excitations to minimize the X Hamiltonian.",
        integer("Maximum layers", 2, 1, 3)),
    DEFLATION("deflation", "Variational Quantum Deflation", "Find the excited state of Z using its ground state as the overlap penalty reference.",
        angle("Initial rotation", 0.7), integer("Optimizer sweeps", 20, 1, 32)),
    MAX_SAT("max-sat", "Quantum Max-SAT", "Optimize a two-variable instance with two unit clauses and one disjunction.",
        angle("Initial gamma", 0.6), angle("Initial beta", 0.4), integer("Optimizer sweeps", 12, 1, 32)),
    ALTERNATING("alternating", "Quantum alternating operator ansatz", "Optimize a three-qubit cost while preserving Hamming weight one.",
        angle("Initial gamma", 0.6), angle("Initial beta", 0.4), integer("Optimizer sweeps", 12, 1, 32)),
    ADIABATIC("adiabatic", "Adiabatic quantum optimization", "Ramp from an X driver to a two-qubit Ising objective.",
        AlgorithmParameter("Ramp duration", 3.0, 0.1, 8.0), integer("Time slices", 12, 1, 24)),
    INTERACTION("interaction", "Interaction-picture simulation", "Evolve a single qubit with a Z diagonal term and an X perturbation.",
        angle("Evolution time", 0.7), integer("Time slices", 4, 1, 16)),
    QNN("qnn", "Quantum neural network", "Run a one-feature quantum neural network with tunable rotation weights.",
        angle("Input feature", 1.1), angle("Y weight", 0.7), angle("Z weight", 0.3)),
    QCNN("qcnn", "Quantum convolutional neural network", "Run a two-input convolution and pooling circuit with adjustable input angles.",
        angle("First input", 0.8), angle("Second input", 0.2)),
    DISTRIBUTED("distributed", "Distributed quantum CNOT", "Use a shared Bell pair and classical feedforward to apply a remote CNOT.",
        angle("Control theta", 0.9), angle("Control phi", 0.3), angle("Target theta", 0.7), angle("Target phi", 0.2)),
    SURGERY("surgery", "Logical lattice-surgery CNOT", "Apply the logical patch-level merge, split, and frame-correction circuit.",
        angle("Control theta", 0.9), angle("Control phi", 0.3), angle("Target theta", 0.7), angle("Target phi", 0.2)),
    CAT_SYNDROME("cat-syndrome", "Verified cat-state syndrome extraction", "Measure a ZZ parity check with a verified cat ancilla and an optional injected fault.",
        option("Cat fault", -1, -1 to "None", 0 to "First ancilla", 1 to "Second ancilla"));

    fun defaults() = parameters.map(AlgorithmParameter::default)

    fun problem(values: List<Double>): String? {
        if (values.size != parameters.size) return "Enter every parameter."
        val field = parameters.indices.firstOrNull { !parameters[it].valid(values[it]) }
        if (field != null) {
            val spec = parameters[field]
            return "${spec.label} must be ${if (spec.whole) "a whole number " else ""}from ${spec.display(spec.min)} to ${spec.display(spec.max)}."
        }
        if (this in setOf(BERNSTEIN_VAZIRANI, GROVER, FIXED_POINT, FOURIER,
                SIMON, APPROXIMATE_QFT, DISCRETE_WALK, WALK_SEARCH, COUNTING) &&
            values[1] >= (1 shl values[0].toInt()) + if (this == COUNTING) 1 else 0) {
            return "${parameters[1].label} must fit in the input register."
        }
        return null
    }

    fun summarize(result: SimulationResult, values: List<Double>): AlgorithmSummary? {
        val mostLikely = result.outcomes.maxByOrNull(Outcome::count) ?: return null
        fun percent(probability: Double) = NumberFormat.getPercentInstance().apply {
            maximumFractionDigits = 2
        }.format(probability)
        fun ratio(test: (String) -> Boolean) =
            percent(result.outcomes.filter { test(it.bits) }.sumOf(Outcome::count).toDouble() / result.shots)
        val sampled = "From ${result.shots} sampled shots"
        val label = mostLikely.bits.toInt(2)
        return when (this) {
            DEUTSCH, DEUTSCH_JOZSA ->
                AlgorithmSummary("Inferred oracle", if (label == 0) "Constant" else "Balanced", sampled)
            BERNSTEIN_VAZIRANI -> AlgorithmSummary("Recovered secret", mostLikely.bits, sampled)
            GROVER, FIXED_POINT -> AlgorithmSummary("Marked-state hit rate",
                ratio { it.toInt(2) == values[1].toInt() }, "Marked state: ${values[1].toInt()}")
            FOURIER, APPROXIMATE_QFT -> AlgorithmSummary("Observed uniformity",
                "${result.outcomes.size} of ${1 shl values[0].toInt()} basis states sampled",
                "Expected probability per basis state: ${percent(1.0 / (1 shl values[0].toInt()))}")
            PHASE_ESTIMATION -> AlgorithmSummary("Estimated phase",
                "${label.toDouble() / (1 shl values[0].toInt())} turns", "Most frequent bin: ${mostLikely.bits}")
            AMPLITUDE_ESTIMATION -> {
                val amplitude = sin(PI * label / (1 shl values[0].toInt()))
                AlgorithmSummary("Estimated probability", percent(amplitude * amplitude), "Most frequent bin: ${mostLikely.bits}")
            }
            TELEPORTATION -> AlgorithmSummary("Bob’s verification passed", ratio { it.first() == '0' }, sampled)
            SUPERDENSE -> AlgorithmSummary("Decoded message", mostLikely.bits, sampled)
            SWAPPING -> AlgorithmSummary("Remote results agree", ratio { it[0] == it[1] }, sampled)
            SIMON -> {
                val samples = result.outcomes.map { it.bits.toInt(2) }
                val candidates = (1 until (1 shl values[0].toInt())).filter { period ->
                    samples.all { (it and period).countOneBits() % 2 == 0 }
                }
                AlgorithmSummary("Recovered XOR period", candidates.singleOrNull()?.toString() ?: "Need more independent samples", sampled)
            }
            AMPLIFICATION -> AlgorithmSummary("Measured |1⟩ probability", ratio { it == "1" }, sampled)
            COUNTING -> {
                val angle = sin(PI * label / (1 shl values[2].toInt()))
                val estimate = angle * angle * (1 shl values[0].toInt())
                AlgorithmSummary("Estimated marked states", estimate.roundToInt().toString(), "Peak phase bin ${mostLikely.bits}")
            }
            ORDER_FINDING, SHOR_FACTOR -> {
                val bins = 1 shl values[1].toInt()
                val candidate = result.outcomes.map { bins / gcd(bins, it.bits.toInt(2)) }.max()
                val base = values[0].toInt()
                val verified = modPow(base, candidate, 15) == 1
                if (this == ORDER_FINDING) {
                    AlgorithmSummary("Recovered order", if (verified) candidate.toString() else "Need more shots", sampled)
                } else {
                    val middle = if (verified && candidate % 2 == 0) modPow(base, candidate / 2, 15) else 1
                    val factors = listOf(gcd(middle - 1, 15), gcd(middle + 1, 15)).filter { it in 2..14 }
                    AlgorithmSummary("Factors of 15", if (factors.isEmpty()) "Need more shots" else "${factors.first()} × ${15 / factors.first()}", sampled)
                }
            }
            DISCRETE_LOG -> {
                val modulus = 4
                val exponent = result.outcomes.asSequence().map { it.bits.toInt(2) }.filter { it % 2 == 1 }
                    .map { (it / modulus) * (it % modulus) % modulus }
                    .firstOrNull { modPow(2, it, 5) == values[0].toInt() }
                AlgorithmSummary("Recovered exponent", exponent?.toString() ?: "Need more shots", sampled)
            }
            HIDDEN_SUBGROUP -> {
                val divisor = result.outcomes.fold(8) { common, outcome -> gcd(common, outcome.bits.toInt(2)) }
                AlgorithmSummary("Recovered cyclic period", (8 / divisor).toString(), sampled)
            }
            HHL -> AlgorithmSummary("Ancilla success rate", ratio { it == "1" }, sampled)
            TROTTER -> AlgorithmSummary("Measured |1⟩ probability", ratio { it == "1" }, sampled)
            DISCRETE_WALK -> AlgorithmSummary("Most frequent vertex", label.toString(), sampled)
            CONTINUOUS_WALK -> AlgorithmSummary("Most frequent vertex", label.toString(), sampled)
            WALK_SEARCH -> AlgorithmSummary("Marked vertex hit rate", ratio { it.toInt(2) == values[1].toInt() }, sampled)
            VQE -> {
                val energy = result.outcomes.sumOf { if (it.bits.count { bit -> bit == '1' } % 2 == 0) it.count else -it.count }
                AlgorithmSummary("Sampled ZZ energy", (energy.toDouble() / result.shots).toString(), sampled)
            }
            UCC_VQE -> {
                val energy = result.outcomes.sumOf { if (it.bits.last() == '0') it.count else -it.count }
                AlgorithmSummary("Sampled Z energy on q0", (energy.toDouble() / result.shots).toString(), sampled)
            }
            QAOA -> AlgorithmSummary("Maximum-cut hit rate", ratio { it != "000" && it != "111" }, "Triangle optimum cuts two edges")
            BB84 -> AlgorithmSummary("Bob received Alice’s bit", ratio { it.last().digitToInt() == values[0].toInt() },
                if (values[1] == values[2]) "Matching bases" else "Different bases · discard this round")
            SECRET_SHARING -> AlgorithmSummary("Secret recovered", ratio { it.count { bit -> bit == '1' } % 2 == values[0].toInt() }, sampled)
            REPEATER -> AlgorithmSummary("Endpoints agree", ratio { it.first() == it.last() }, sampled)
            CLUSTER_ROTATION, MAGIC_INJECTION -> AlgorithmSummary("Verification passed", ratio { it.first() == '0' }, sampled)
            ADAPT_VQE -> AlgorithmSummary("Most frequent measurement", mostLikely.bits, sampled)
            DEFLATION -> AlgorithmSummary("Excited-state population", ratio { it == "0" }, sampled)
            MAX_SAT -> AlgorithmSummary("Satisfying assignment rate", ratio { it == "01" }, sampled)
            ALTERNATING -> AlgorithmSummary("Best feasible assignment rate", ratio { it == "100" }, sampled)
            ADIABATIC -> AlgorithmSummary("Ising ground-state hit rate", ratio { it == "01" || it == "10" }, sampled)
            INTERACTION -> AlgorithmSummary("Measured |1⟩ probability", ratio { it == "1" }, sampled)
            QNN -> AlgorithmSummary("Output 1 probability", ratio { it == "1" }, sampled)
            QCNN -> AlgorithmSummary("Readout 1 probability", ratio { it.last() == '1' }, sampled)
            DISTRIBUTED -> AlgorithmSummary("Output verification", ratio { it.take(2) == "00" }, sampled)
            SURGERY -> AlgorithmSummary("Output verification", ratio { it.take(2) == "00" }, sampled)
            CAT_SYNDROME -> AlgorithmSummary("Most frequent syndrome record", mostLikely.bits, sampled)
            BIT_FLIP_CODE, PHASE_FLIP_CODE ->
                AlgorithmSummary("Recovery verification passed", ratio { it == "0" }, sampled)
        }
    }
}

private fun gcd(a: Int, b: Int): Int = if (b == 0) a else gcd(b, a % b)

private fun modPow(base: Int, exponent: Int, modulus: Int): Int {
    var result = 1
    repeat(exponent) { result = result * base % modulus }
    return result
}

data class AlgorithmSummary(val label: String, val value: String, val detail: String)

