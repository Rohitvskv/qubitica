package com.kdei.qubitica

import kotlin.random.Random
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class OpenQasmRobustnessTest {
    private val source = """
        OPENQASM 3.0;
        include "stdgates.inc";
        qubit[3] q;
        bit[3] c;
        h q[0];
        cx q[0], q[2];
        rz(pi / 4) q[1];
        c[2] = measure q[2];
        if (c[2] == 1) x q[1];
    """.trimIndent()

    @Test
    fun seededMutationsEitherFailOnALineOrRoundTrip() {
        val random = Random(931704)
        val fragments = listOf("", ";", "!", "/*", "*/", "\n", "π", "1e900", "()", "[]", "  ")
        var accepted = 0
        var rejected = 0
        repeat(1500) {
            val start = random.nextInt(source.length + 1)
            val end = (start + random.nextInt(6)).coerceAtMost(source.length)
            val input = source.replaceRange(start, end, fragments.random(random))
            val parsed = try {
                OpenQasm.parse(input)
            } catch (failure: QasmException) {
                assertTrue(failure.line in 1..(input.count { it == '\n' } + 1))
                rejected++
                return@repeat
            }
            assertEquals(parsed, OpenQasm.parse(OpenQasm.generate(parsed)))
            accepted++
        }
        assertTrue(accepted > 0)
        assertTrue(rejected > 0)
    }

    @Test
    fun everyVisualGateSurvivesQasmRoundTrip() {
        val steps = CircuitGate.entries.map { gate ->
            val control = 12.takeIf { gate.usesControl }
            val secondControl = 11.takeIf { gate.usesSecondControl }
            val secondTarget = 2.takeIf { gate.usesSecondTarget }
            val extraTargets = when {
                gate.minExtraTargets > 0 -> (3 until 3 + gate.minExtraTargets).toList()
                gate.extraTargetsAllowed -> listOf(4, 0)
                else -> emptyList()
            }
            CircuitStep(
                gate = gate, target = 1, control = control, secondControl = secondControl,
                secondTarget = secondTarget, angleRadians = 0.25.takeIf { gate.usesAngle },
                additionalTargets = extraTargets, additionalControls = if (gate.extraControlsAllowed) listOf(9, 8) else emptyList(),
                additionalAngles = List(gate.extraAngleCount) { (it + 1) * -0.125 },
                condition = ClassicalCondition(2, false).takeUnless { gate == CircuitGate.MEASURE },
                measurementBit = 3.takeIf { gate == CircuitGate.MEASURE },
                markedInputs = if (gate.usesMarkedInputs) listOf(1, 3) else emptyList(),
                reflectionAxis = if (gate.usesReflectionAxis) List(1 shl (1 + extraTargets.size)) {
                    ComplexStateValue(0.0, if (it == 1) 1.0 else 0.0)
                } else emptyList(),
            ).also { it.validate(14, 5) }
        }
        val shortControls = listOf(CircuitGate.MCX, CircuitGate.MCY, CircuitGate.MCZ, CircuitGate.MCP, CircuitGate.MCU)
            .flatMap { gate ->
                val step = steps.first { it.gate == gate }
                listOf(step.copy(additionalControls = emptyList()), step.copy(additionalControls = listOf(9)))
            }
        val document = CircuitDocument("All gates", 14, steps + shortControls, 5)
        val code = OpenQasm.generate(document)
        assertTrue(code.contains(" U(0.25"))
        assertTrue(code.contains("pragma qubitica.gate MCU("))
        assertTrue(code.contains("pragma qubitica.gate QFT("))
        assertEquals(document, OpenQasm.parse(code, document.title))
    }

    @Test
    fun unsupportedOrMalformedExtensionsReportTheirLine() {
        for (operation in listOf(
            "pragma qubitica.gate Unknown() 0 q[0]",
            "pragma qubitica.gate QFT() 0 q[0],q[0]",
            "pragma qubitica.gate MCU(0,0,0) 1 q[0],q[1]",
            "pragma qubitica.gate QFT() 0 q[0] h q[1];",
        )) {
            val failure = assertThrows(QasmException::class.java) {
                OpenQasm.parse("OPENQASM 3.0;\nqubit[2] q;\n$operation")
            }
            assertEquals(3, failure.line)
        }
    }

    @Test(timeout = 3000)
    fun unterminatedBlockCommentReportsTheOpeningLine() {
        val input = "$source\n" + "/*x".repeat((OpenQasm.MAX_SOURCE_LENGTH - source.length - 1) / 3)
        val failure = assertThrows(QasmException::class.java) { OpenQasm.parse(input) }
        assertEquals(source.count { it == '\n' } + 2, failure.line)
        assertTrue(failure.message.orEmpty().contains("Unterminated block comment"))
    }

    @Test
    fun completeBlockCommentPreservesLineNumbers() {
        val input = "$source\n/* valid\n comment */\nunknown q[0];"
        val failure = assertThrows(QasmException::class.java) { OpenQasm.parse(input) }
        assertEquals(source.count { it == '\n' } + 4, failure.line)
    }
}
