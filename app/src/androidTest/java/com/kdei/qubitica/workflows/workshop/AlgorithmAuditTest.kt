package com.kdei.qubitica

import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import java.io.ByteArrayOutputStream
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class AlgorithmAuditTest {
    @Test
    fun allCircuitDefaultsHaveConsistentResultsAfterFileRoundTrips() {
        for (example in AlgorithmExample.entries) {
            val circuit = LocalSimulator.buildExample(example)
            val json = PortableCircuitFile.read(PortableCircuitFile.encode(circuit).inputStream())
            assertEquals(example.title, circuit, json)
            val output = ByteArrayOutputStream()
            OpenQasmFile.write(output, OpenQasm.generate(circuit))
            val qasm = OpenQasmFile.read(output.toByteArray().inputStream(), circuit.title)
            assertEquals(example.title, circuit.steps, qasm.steps)

            val options = ExecutionTarget.CPU_STATE_VECTOR
            val direct = LocalSimulator.runExample(example, SimulatorBackend.STATE_VECTOR, 256,
                seed = 593uL, target = options, includeState = true)
            val replay = LocalSimulator.run(qasm, SimulatorBackend.STATE_VECTOR, 256,
                seed = 593uL, target = options, includeState = true)
            assertEquals(example.title, 256, direct.outcomes.sumOf { it.count })
            assertEquals(example.title, direct.outcomes, replay.outcomes)
            assertEquals(example.title, direct.exactProbabilities, replay.exactProbabilities)
            assertEquals(example.title, direct.state?.values, replay.state?.values)
            direct.exactProbabilities?.let { probabilities ->
                assertTrue(example.title, probabilities.values.all { it.isFinite() && it in 0.0..1.000000001 })
                assertEquals(example.title, 1.0, probabilities.values.sum(), 1e-8)
            }
            val summary = requireNotNull(direct.algorithmSummary)
            assertTrue(example.title, summary.value.isNotBlank())
            val invalid = example.defaults().toMutableList().apply { this[0] = Double.NaN }
            assertThrows(example.title, IllegalArgumentException::class.java) {
                LocalSimulator.buildExample(example, invalid)
            }
            Log.i("QubiticaAlgorithmAudit", "CIRCUIT | ${example.title} | ${summary.label} | ${summary.value}")
        }
    }

    @Test
    fun allAnalysisDefaultsReplayAndRejectInvalidInputs() {
        for (example in AlgorithmAnalysis.entries) {
            val values = example.parameters.map { it.default }
            val first = LocalSimulator.runAnalysis(example, values, 593uL)
            assertTrue(example.title, first.isNotBlank() && !Regex("\\b(?:nan|inf|infinity)\\b", RegexOption.IGNORE_CASE).containsMatchIn(first))
            assertEquals(example.title, first, LocalSimulator.runAnalysis(example, values, 593uL))
            val invalid = values.toMutableList().apply { this[0] = Double.NaN }
            assertThrows(example.title, IllegalArgumentException::class.java) {
                LocalSimulator.runAnalysis(example, invalid, 593uL)
            }
            Log.i("QubiticaAlgorithmAudit", "ANALYSIS | ${example.title} | ${first.replace("\n", " / ")}")
        }
    }
}

