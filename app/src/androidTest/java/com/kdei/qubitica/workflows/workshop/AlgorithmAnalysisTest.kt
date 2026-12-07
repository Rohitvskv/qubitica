package com.kdei.qubitica

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class AlgorithmAnalysisTest {
    @Test
    fun nativeAnalysisExamplesReturnExpectedResults() {
        val results = AlgorithmAnalysis.entries.associateWith { example ->
            LocalSimulator.runAnalysis(example, example.parameters.map { it.default }, 51uL).also {
                assertTrue(example.title, it.isNotBlank() && "nan" !in it.lowercase())
            }
        }
        assertEquals(45, results.size)
        assertEquals("[3, -1]\n[7, -1]", results.getValue(AlgorithmAnalysis.MATRIX_MULTIPLY))
        assertTrue(results.getValue(AlgorithmAnalysis.TRIANGLE).contains("[0,1,2]"))
        assertTrue(results.getValue(AlgorithmAnalysis.SHORTEST).contains("[0,1,3,4]"))
        assertTrue(results.getValue(AlgorithmAnalysis.SPANNING).endsWith("Total weight: 4"))
        assertTrue(results.getValue(AlgorithmAnalysis.B92).contains("Mismatches: 0"))
        assertTrue(results.getValue(AlgorithmAnalysis.ROUTING).contains("[0,1,2]"))
        assertTrue(results.getValue(AlgorithmAnalysis.GRAPH_SEARCH).endsWith("2"))
        for (code in listOf(AlgorithmAnalysis.FIVE_QUBIT, AlgorithmAnalysis.STEANE, AlgorithmAnalysis.SHOR_NINE)) {
            assertEquals(code.title, 1.0, results.getValue(code).substringAfterLast(": ").toDouble(), 1e-7)
        }
        for (decoder in listOf(AlgorithmAnalysis.MATCHING, AlgorithmAnalysis.UNION_FIND, AlgorithmAnalysis.BELIEF)) {
            assertTrue(decoder.title, results.getValue(decoder).startsWith("Syndrome satisfied: yes"))
        }
        assertEquals("x = 3\ny = 2", results.getValue(AlgorithmAnalysis.PELL))
        assertTrue(results.getValue(AlgorithmAnalysis.MINIMUM).startsWith("Minimum candidate: 1\n"))
        assertTrue(results.getValue(AlgorithmAnalysis.MAXIMUM).startsWith("Maximum candidate: 4\n"))
        assertTrue(results.getValue(AlgorithmAnalysis.ITERATIVE).contains("95% confidence interval"))
        val expected = mapOf(AlgorithmAnalysis.ITERATIVE to 0.35, AlgorithmAnalysis.LIKELIHOOD to 0.35,
            AlgorithmAnalysis.FASTER to 0.35, AlgorithmAnalysis.MONTE_CARLO to 0.5, AlgorithmAnalysis.RISK to 0.5)
        for ((example, target) in expected) {
            val estimate = results.getValue(example).lineSequence().first().substringAfter(": ").toDouble()
            assertEquals(example.title, target, estimate, 0.12)
        }
        assertEquals(14.25, results.getValue(AlgorithmAnalysis.OPTION).substringAfter(": ").toDouble(), 1.5)
        assertThrows(IllegalArgumentException::class.java) {
            LocalSimulator.runAnalysis(AlgorithmAnalysis.PELL, listOf(4.0, 64.0), 51uL)
        }
    }
}

