package com.kdei.qubitica

import android.util.Log
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class GateEditorCatalogTest {
    @get:Rule val compose = createComposeRule()

    @Test
    fun everyCircuitGateCanBeAddedWithValidInputsAndExecuted() {
        val captures = mutableListOf<CircuitStep>()
        compose.setContent {
            MaterialTheme(colorScheme = WorkshopColors) {
                var document by remember { mutableStateOf(CircuitDocument(qubits = 6, classicalBits = 6)) }
                Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    GateEditor(document, editable = true, maxQubits = 20,
                        onResize = { document = document.copy(qubits = it) },
                        onAdd = {
                            captures += it
                            document = document.copy(steps = document.steps + it)
                        })
                }
            }
        }

        var current = CircuitGate.H
        val cases = listOf(CircuitGate.H) + CircuitGate.entries.filter { it != CircuitGate.H }
        for (gate in cases) {
            Log.i("GateEditorCatalog", "Checking ${gate.id}")
            try {
                if (gate != current) {
                    tap("Operation: ${current.id}")
                    tap(gate.id)
                    current = gate
                }
                compose.onNode(hasText("Operation: ${gate.id}") and hasClickAction()).assertExists()
                fillOperands(gate)
                val previousCount = compose.runOnIdle { captures.size }
                tap("Add operation")
                assertEquals(previousCount + 1, compose.runOnIdle { captures.size })
                val step = compose.runOnIdle { captures.lastOrNull() }
                assertNotNull("Add operation did not add ${gate.id}", step)
                checkNotNull(step)
                assertEquals(gate, step.gate)
                verifyOperands(gate, step)
                val result = LocalSimulator.run(
                    CircuitDocument(qubits = 6, classicalBits = 6, steps = listOf(step)),
                    SimulatorBackend.STATE_VECTOR, 1, seed = 37uL
                )
                assertEquals(1, result.outcomes.sumOf { it.count })
                Log.i("GateEditorCatalog", "Passed ${gate.id}")
            } catch (failure: Throwable) {
                throw AssertionError("Gate fixture failed for ${gate.id}", failure)
            }
        }
        assertEquals(cases, compose.runOnIdle { captures.map { it.gate } })
    }

    private fun fillOperands(gate: CircuitGate) {
        if (gate.extraTargetsAllowed) {
            val targets = targetsFor(gate)
            enter("Target qubits in order", targets.joinToString(", ") { "q$it" })
        }
        if (gate.extraControlsAllowed) enter("Additional controls, comma separated", "q4 q5")
        if (gate.usesAngle) enter("Angle in radians", parameterFor(gate))
        if (gate.extraAngleCount > 0) {
            compose.onNode(hasText("Add operation") and hasClickAction()).assertIsNotEnabled()
            val parameters = if (gate == CircuitGate.BRAID || gate == CircuitGate.ANYON_BRAID ||
                gate == CircuitGate.MAJORANA_BRAID) "-1" else List(gate.extraAngleCount) { "0.25" }.joinToString()
            enter("${gate.extraAngleCount} more angles, comma separated", parameters)
        }
        if (gate.usesMarkedInputs) {
            enter("Marked basis indices, comma separated", "1, 1")
            compose.onNode(hasText("Add operation") and hasClickAction()).assertIsNotEnabled()
            enter("Marked basis indices, comma separated", "1")
        }
        if (gate.usesReflectionAxis) {
            val axis = listOf("1:0", "0:0", "0:0", "0:0")
            enter("Normalized axis, real:imaginary pairs", axis.joinToString())
        }
    }

    private fun verifyOperands(gate: CircuitGate, step: CircuitStep) {
        if (gate.extraTargetsAllowed) assertEquals(targetsFor(gate), step.targets)
        if (gate.extraControlsAllowed) assertEquals(listOf(4, 5), step.additionalControls)
        if (gate.usesAngle) assertEquals(parameterFor(gate).toDouble(), step.angleRadians ?: Double.NaN, 0.0)
        assertEquals(gate.extraAngleCount, step.additionalAngles.size)
        if (gate.usesMarkedInputs) assertEquals(listOf(1), step.markedInputs)
        if (gate.usesReflectionAxis) assertEquals(4, step.reflectionAxis.size)
    }

    private fun targetsFor(gate: CircuitGate): List<Int> = when {
        gate == CircuitGate.COMPARATOR -> listOf(4, 0, 3, 1, 5)
        gate.minExtraTargets > 0 -> (0 until 1 + gate.minExtraTargets + if (gate.usesSecondTarget) 1 else 0).toList()
        else -> listOf(2, 0)
    }

    private fun parameterFor(gate: CircuitGate): String = when (gate) {
        CircuitGate.BRAID, CircuitGate.ANYON_BRAID -> "2"
        CircuitGate.MAJORANA_BRAID -> "1"
        else -> "0.375"
    }

    private fun tap(text: String) {
        val node = compose.onNode(hasText(text) and hasClickAction())
        if (!node.isDisplayed()) node.performScrollTo()
        node.performSemanticsAction(SemanticsActions.OnClick)
    }

    private fun enter(label: String, value: String) {
        val node = compose.onNode(hasText(label) and hasSetTextAction())
        if (!node.isDisplayed()) node.performScrollTo()
        node.performTextReplacement(value)
    }
}
