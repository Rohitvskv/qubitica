package com.kdei.qubitica

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class AlgorithmCatalogTest {
    @Test
    fun configurableAlgorithmsMatchReferencesAndEditableCircuits() {
        val library = mapOf(
            AlgorithmExample.DEUTSCH to (listOf(1.0, 1.0) to setOf("0")),
            AlgorithmExample.DEUTSCH_JOZSA to (listOf(2.0, 2.0) to setOf("11")),
            AlgorithmExample.BERNSTEIN_VAZIRANI to (listOf(4.0, 9.0) to setOf("1001")),
            AlgorithmExample.GROVER to (listOf(2.0, 3.0, 1.0) to setOf("11")),
            AlgorithmExample.FIXED_POINT to (listOf(2.0, 3.0, 2.0) to setOf("00", "01", "10", "11")),
            AlgorithmExample.FOURIER to (listOf(2.0, 1.0, 1.0) to setOf("00", "01", "10", "11")),
            AlgorithmExample.PHASE_ESTIMATION to (listOf(3.0, 0.625) to setOf("101")),
            AlgorithmExample.AMPLITUDE_ESTIMATION to (listOf(3.0, 0.5) to setOf("010", "110")),
            AlgorithmExample.TELEPORTATION to (listOf(1.2, 0.4) to setOf("000", "001", "010", "011")),
            AlgorithmExample.SUPERDENSE to (listOf(1.0) to setOf("01")),
            AlgorithmExample.SWAPPING to (listOf(1.0) to setOf("0000", "0001", "0010", "0011",
                "1100", "1101", "1110", "1111")),
            AlgorithmExample.BIT_FLIP_CODE to (listOf(0.7, 0.2, 2.0) to setOf("0")),
            AlgorithmExample.PHASE_FLIP_CODE to (listOf(0.7, 0.2, 0.0) to setOf("0"))
        )
        assertEquals(13, library.size)
        for ((example, reference) in library) {
            val (parameters, expected) = reference
            val run = LocalSimulator.runExample(example, SimulatorBackend.STATE_VECTOR, 512, seed = 4uL,
                parameters = parameters)
            assertEquals(example.title, expected, run.outcomes.map(Outcome::bits).toSet())
            assertTrue(requireNotNull(run.algorithmSummary).value.isNotBlank())
            val editable = LocalSimulator.buildExample(example, parameters)
            val saved = PortableCircuitFile.read(PortableCircuitFile.encode(editable).inputStream())
            assertEquals(editable, saved)
            val replay = LocalSimulator.run(saved, SimulatorBackend.STATE_VECTOR, 512, seed = 4uL)
            assertEquals(example.title, run.outcomes, replay.outcomes)
            if (example == AlgorithmExample.FIXED_POINT) {
                assertEquals(1 - Math.pow(0.75, 9.0), requireNotNull(run.exactProbabilities)["11"]!!, 1e-10)
            }
            if (example == AlgorithmExample.FOURIER) {
                requireNotNull(run.exactProbabilities).values.forEach { assertEquals(0.25, it, 1e-12) }
            }
        }
        assertThrows(IllegalArgumentException::class.java) {
            LocalSimulator.runExample(AlgorithmExample.GROVER, SimulatorBackend.STATE_VECTOR, 64,
                parameters = listOf(2.0, 4.0, 1.0))
        }
        assertThrows(IllegalArgumentException::class.java) {
            LocalSimulator.buildExample(AlgorithmExample.PHASE_ESTIMATION, listOf(2.5, 0.5))
        }
    }

    @Test
    fun additionalAlgorithmsBuildAndReplayTheirEditableCircuits() {
        val added = listOf(
            AlgorithmExample.SIMON,
            AlgorithmExample.APPROXIMATE_QFT,
            AlgorithmExample.AMPLIFICATION,
            AlgorithmExample.COUNTING,
            AlgorithmExample.ORDER_FINDING,
            AlgorithmExample.SHOR_FACTOR,
            AlgorithmExample.DISCRETE_LOG,
            AlgorithmExample.HIDDEN_SUBGROUP,
            AlgorithmExample.HHL,
            AlgorithmExample.TROTTER,
            AlgorithmExample.DISCRETE_WALK,
            AlgorithmExample.CONTINUOUS_WALK,
            AlgorithmExample.WALK_SEARCH,
            AlgorithmExample.VQE,
            AlgorithmExample.UCC_VQE,
            AlgorithmExample.QAOA,
            AlgorithmExample.BB84,
            AlgorithmExample.SECRET_SHARING,
            AlgorithmExample.REPEATER,
            AlgorithmExample.CLUSTER_ROTATION,
            AlgorithmExample.MAGIC_INJECTION,
            AlgorithmExample.ADAPT_VQE,
            AlgorithmExample.DEFLATION,
            AlgorithmExample.MAX_SAT,
            AlgorithmExample.ALTERNATING,
            AlgorithmExample.ADIABATIC,
            AlgorithmExample.INTERACTION,
            AlgorithmExample.QNN,
            AlgorithmExample.QCNN,
            AlgorithmExample.DISTRIBUTED,
            AlgorithmExample.SURGERY,
            AlgorithmExample.CAT_SYNDROME
        )
        val referenceSummaries = mapOf(
            AlgorithmExample.SIMON to "3",
            AlgorithmExample.AMPLIFICATION to "100%",
            AlgorithmExample.ORDER_FINDING to "4",
            AlgorithmExample.SHOR_FACTOR to "3 × 5",
            AlgorithmExample.DISCRETE_LOG to "3",
            AlgorithmExample.HIDDEN_SUBGROUP to "2",
            AlgorithmExample.BB84 to "100%",
            AlgorithmExample.SECRET_SHARING to "100%",
            AlgorithmExample.REPEATER to "100%",
            AlgorithmExample.CLUSTER_ROTATION to "100%",
            AlgorithmExample.MAGIC_INJECTION to "100%",
        )
        assertEquals(AlgorithmExample.entries.drop(13), added)
        for (example in added) {
            val document = try {
                LocalSimulator.buildExample(example)
            } catch (failure: IllegalArgumentException) {
                throw AssertionError(example.title, failure)
            }
            val parsed = OpenQasm.parse(OpenQasm.generate(document), document.title)
            assertEquals(example.title, document.steps, parsed.steps)
            val run = LocalSimulator.runExample(example, SimulatorBackend.STATE_VECTOR, 512, seed = 51uL)
            val replay = LocalSimulator.run(document, SimulatorBackend.STATE_VECTOR, 512, seed = 51uL)
            assertEquals(example.title, replay.outcomes, run.outcomes)
            val summary = requireNotNull(run.algorithmSummary)
            assertTrue(example.title, summary.value.isNotBlank())
            referenceSummaries[example]?.let { assertEquals(example.title, it, summary.value) }
        }
    }
}
