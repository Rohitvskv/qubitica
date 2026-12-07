package com.kdei.qubitica

import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import java.io.ByteArrayOutputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class OpenQasmGateCatalogTest {
    @Test
    fun eachGateCanBeExportedReopenedAndSimulated() {
        for (gate in CircuitGate.entries) {
            val step = sample(gate)
            val wires = step.targets + step.controls
            val width = wires.max() + 1
            val preparation = (0 until width).flatMap {
                listOf(CircuitStep(CircuitGate.RY, it, angleRadians = 0.61 + it * 0.17),
                    CircuitStep(CircuitGate.P, it, angleRadians = 0.23 + it * 0.11))
            }
            val document = CircuitDocument(gate.id, width, preparation + step, width + 1)
            val file = ByteArrayOutputStream()
            OpenQasmFile.write(file, OpenQasm.generate(document))
            val imported = OpenQasmFile.read(file.toByteArray().inputStream(), document.title)
            assertEquals(gate.id, document, imported)

            fun simulate(circuit: CircuitDocument) =
                LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 64, seed = 914uL, includeState = true)

            val original = try {
                simulate(document)
            } catch (failure: IllegalArgumentException) {
                throw AssertionError("${gate.id}: original circuit could not run", failure)
            }
            val replay = simulate(imported)
            assertEquals(gate.id, 64, original.outcomes.sumOf { it.count })
            assertEquals(gate.id, original.outcomes, replay.outcomes)
            if (gate != CircuitGate.RESET && gate != CircuitGate.MEASURE) assertNotNull(gate.id, original.state)
            assertEquals(gate.id, original.state?.values, replay.state?.values)
            Log.i("QubiticaQasmCatalog", "PASS ${gate.id}")
        }
        Log.i("QubiticaQasmCatalog", "Passed ${CircuitGate.entries.size} gates")
    }

    private fun sample(gate: CircuitGate): CircuitStep {
        val targetCount = when {
            gate.minExtraTargets > 0 -> 1 + gate.minExtraTargets + if (gate.usesSecondTarget) 1 else 0
            gate == CircuitGate.ADDER || gate == CircuitGate.SUBTRACTOR -> 4
            gate.extraTargetsAllowed -> 3
            gate.usesSecondTarget -> 2
            else -> 1
        }
        val targets = (targetCount - 1 downTo 0).toList()
        val parameters = when (gate) {
            CircuitGate.BRAID, CircuitGate.ANYON_BRAID -> listOf(2.0, 1.0)
            CircuitGate.MAJORANA_BRAID -> listOf(1.0, -1.0)
            else -> if (gate.usesAngle) List(1 + gate.extraAngleCount) { 0.37 + 0.11 * it } else emptyList()
        }
        return CircuitStep(
            gate = gate,
            target = targets.first(),
            secondTarget = targets.getOrNull(1).takeIf { gate.usesSecondTarget },
            additionalTargets = targets.drop(if (gate.usesSecondTarget) 2 else 1),
            control = targetCount.takeIf { gate.usesControl },
            secondControl = (targetCount + 1).takeIf { gate.usesSecondControl },
            additionalControls = if (gate.extraControlsAllowed) listOf(targetCount + 2, targetCount + 1) else emptyList(),
            angleRadians = parameters.firstOrNull(),
            additionalAngles = parameters.drop(1),
            measurementBit = 1.takeIf { gate == CircuitGate.MEASURE },
            markedInputs = if (gate.usesMarkedInputs) listOf(0, 3) else emptyList(),
            reflectionAxis = if (gate.usesReflectionAxis) List(1 shl targetCount) {
                ComplexStateValue(0.0, if (it == 3) 1.0 else 0.0)
            } else emptyList(),
        )
    }
}

