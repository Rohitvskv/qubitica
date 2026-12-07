package com.kdei.qubitica

import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDisplayed
import androidx.compose.ui.test.isEnabled
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTextReplacement
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class WorkshopControlsTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun addConditionalOperationMoveBothWaysAndRemove() {
        click("File")
        click("New Circuit")
        loadBellCircuit()
        await("H on q0")
        await("CX on q1 · Controls q0")
        choose("Target: q0", "q1")
        click("Only run if a classical bit matches")
        node("Only run if a classical bit matches").assertIsOn()
        choose("Expected value: 1", "0")
        click("Add H to q1")
        await("H on q1 if c0 = 0")

        node("Move gate 1 up").assertIsNotEnabled()
        click("Move gate 1 down")
        assertEquals(listOf("CX on q1 · Controls q0", "H on q0", "H on q1 if c0 = 0"), operations())
        click("Move gate 2 up")
        assertEquals(listOf("H on q0", "CX on q1 · Controls q0", "H on q1 if c0 = 0"), operations())
        node("Move gate 3 down").assertIsNotEnabled()
        click("Delete gate 3")
        assertEquals(listOf("H on q0", "CX on q1 · Controls q0"), operations())
    }

    @Test
    fun simulationSettingsRejectInvalidSeedResetNoiseAndShowState() {
        click("Simulation options")
        enter("Shots", "128")
        enter("Random seed (optional)", "-1")
        await("Enter a whole number from 0 to 18446744073709551615.")
        click("Done")
        node("Run simulation").assertIsNotEnabled()
        click("Simulation options")
        enter("Random seed (optional)", "41")
        click("Done")
        click("Noise options")
        node("Reset noise").assertIsNotEnabled()
        reveal(compose.onNode(hasContentDescription("Depolarizing")))
            .performSemanticsAction(SemanticsActions.SetProgress) { it(35f) }
        await("Depolarizing · 35%")
        click("Reset noise")
        await("Depolarizing · 0%")
        click("Done")
        click("Simulation options")
        enter("Retained qubits (optional)", "0")
        click("Done")
        clickEnabled("Run simulation")
        click("Values")
        await("Reduced state before readout")
        await("Retained qubits (rightmost bit first): q0")
        click("Measurement results")
        click("Reuse seed")
        click("Simulation options")
        await("41")
        enter("Retained qubits (optional)", "")
        click("Done")
        clickEnabled("Run simulation")
        click("Values")
        await("Full state before readout")
        node("|01⟩").assertDoesNotExist()
        click("Show zero amplitudes")
        await("|01⟩")
        click("Show zero amplitudes")
        node("|01⟩").assertDoesNotExist()
        click("Simulation options")
        click("Include state data")
        node("Retained qubits (optional)").assertDoesNotExist()
    }


    @Test
    fun qasmDraftSurvivesBackgroundAndActivityRecreation() {
        val source = "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[2] q;\nx q[1];"
        click("QASM 3 Editor")
        enter("Circuit source", source)
        val scenario = compose.activityRule.scenario
        scenario.moveToState(androidx.lifecycle.Lifecycle.State.CREATED)
        scenario.moveToState(androidx.lifecycle.Lifecycle.State.RESUMED)
        await(source)
        scenario.recreate()
        await(source)
        click("Apply circuit")
        await("X on q1")
    }
    @Test
    fun qasmRejectsBadInputAndCancelPreservesDraft() {
        loadBellCircuit()
        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\nqubit[2] q;\nunknown q[0];")
        click("Apply circuit")
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText("Line 3", substring = true, ignoreCase = true)).fetchSemanticsNodes().isNotEmpty()
        }
        click("Cancel")
        node("Circuit source").assertDoesNotExist()
        await("H on q0")
        await("CX on q1 · Controls q0")
    }

    @Test
    fun algorithmControlsValidateRunAndLoadEditableCircuit() {
        click("Algorithm")
        choose("Choose an algorithm example", "Grover search")
        enter("Marked state (decimal)", "100000")
        node("Run example").assertIsNotEnabled()
        node("Load editable circuit").assertIsNotEnabled()
        enter("Marked state (decimal)", "2")
        clickEnabled("Run example")
        await("Marked-state hit rate")
        click("Algorithm")
        clickEnabled("Load editable circuit")
        click("Open circuit")
        click("File")
        click("Save Circuit")
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText("Grover search", substring = true) and hasSetTextAction())
                .fetchSemanticsNodes().isNotEmpty()
        }
        click("Cancel")
        clickEnabled("Run simulation")
        await("Measurement results")
    }

    @Test
    fun densityCellSelectionAndOutcomeExpansion() {
        click("Simulation options")
        choose("State vector", "Density matrix")
        click("Done")
        clickEnabled("Run simulation")
        click("Values")
        val cell = androidx.compose.ui.test.hasContentDescription("Row 00, column 11", substring = true)
        compose.waitUntil(20_000) { compose.onAllNodes(cell).fetchSemanticsNodes().isNotEmpty() }
        val matrixCell = compose.onNode(cell)
        compose.onNode(hasText("⟨00|ρ|00⟩", substring = true)).performScrollTo()
        matrixCell.assertIsDisplayed().performClick()
        matrixCell.assertIsSelected()
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText("⟨00|ρ|11⟩", substring = true)).fetchSemanticsNodes().isNotEmpty()
        }

        click("Simulation options")
        click("Include state data")
        choose("Density matrix", "State vector")
        click("Done")
        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[5] q;\nh q;")
        click("Apply circuit")
        clickEnabled("Run simulation")
        click("Show all 32 listed outcomes")
        await("11111")
        click("Show fewer outcomes")
        node("11111").assertDoesNotExist()
    }

    @Test
    fun longSimulationCanBeCancelledFromTheWorkshop() {
        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[64] q;\nh q;\nh q;")
        click("Apply circuit")
        click("Simulation options")
        choose("State vector", "Stabilizer")
        enter("Shots", "100000")
        click("Run in background")
        click("Done")
        clickEnabled("Run simulation")
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText("Sampling shots · ", substring = true)).fetchSemanticsNodes().isNotEmpty()
        }
        click("Pause")
        await("Resume")
        compose.activityRule.scenario.moveToState(androidx.lifecycle.Lifecycle.State.CREATED)
        if (androidx.test.platform.app.InstrumentationRegistry.getArguments().getString("lockScreen") == "true") {
            val automation = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().uiAutomation
            fun shell(command: String) {
                android.os.ParcelFileDescriptor.AutoCloseInputStream(automation.executeShellCommand(command))
                    .use { it.readBytes() }
            }
            shell("input keyevent KEYCODE_SLEEP")
            try {
                android.os.SystemClock.sleep(1200)
            } finally {
                shell("input keyevent KEYCODE_WAKEUP")
                shell("wm dismiss-keyguard")
            }
        }
        compose.activityRule.scenario.moveToState(androidx.lifecycle.Lifecycle.State.RESUMED)
        await("Resume")
        click("Resume")
        await("Pause")
        click("Pause")
        await("Resume")
        click("Cancel run")
        await("Simulation cancelled.")
        await("Run simulation")
        loadBellCircuit()
        click("Simulation options")
        enter("Shots", "10")
        click("Done")
        clickEnabled("Run simulation")
        await("Measurement results")
    }

    @Test
    fun registerSizesAndBothDiagramPagersUpdateVisibleCircuit() {
        click("Simulation options")
        enter("Qubits", "0")
        node("Done").assertIsNotEnabled()
        enter("Qubits", "12")
        enter("Bits", "3")
        click("Done")
        choose("Qubits 0–9", "10–11")
        await("Qubits 10–11")
        await("q11 |0⟩")
        node("q0 |0⟩").assertDoesNotExist()

        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[12] q;\nbit[3] c;\nh q;\nx q;")
        click("Apply circuit")
        choose("Step page 1 of 2", "Steps 17–24")
        await("Step page 2 of 2")
        choose("Step page 2 of 2", "Steps 1–16")
        await("Step page 1 of 2")
    }

    @Test
    fun registerGatesAcceptOrderedInputsAndGrowTheCircuit() {
        click("File")
        click("New Circuit")
        selectGate("LogicalX")
        click("Set circuit to 3 qubits")
        node("Add LogicalX").performSemanticsAction(SemanticsActions.OnClick)
        await("LogicalX on q0, q1, q2")

        selectGate("LogicalCnot")
        click("Set circuit to 6 qubits")
        node("Add LogicalCnot").performSemanticsAction(SemanticsActions.OnClick)
        await("LogicalCnot on q0, q1, q2, q3, q4, q5")

        selectGate("Comparator")
        enter("Target qubits in order", "q3, 1, Q4, 0")
        node("Add Comparator").assertIsNotEnabled()
        enter("Target qubits in order", "q3, 1, Q4, 0, q5")
        node("Add Comparator").performSemanticsAction(SemanticsActions.OnClick)
        await("Comparator on q3, q1, q4, q0, q5")

        selectGate("QFT")
        enter("Target qubits in order", "q4 2 q0")
        node("Add QFT").performSemanticsAction(SemanticsActions.OnClick)
        await("QFT on q4, q2, q0")
        clickEnabled("Run simulation")
        await("Measurement results")
    }

    @Test
    fun engineAndAccelerationCanBeSelectedIndependently() {
        val allowCpuFallback = androidx.test.platform.app.InstrumentationRegistry.getArguments()
            .getString("allowCpuFallback") == "true"
        val context = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        val activityManager = context.getSystemService(android.app.ActivityManager::class.java)
        val supportsGlesCompute = (activityManager?.deviceConfigurationInfo?.reqGlEsVersion ?: 0) >= 0x00030001
        val engines = listOf("State vector", "Density matrix", "Stabilizer", "Matrix product state")
        val modes = listOf("Off", "OpenGL ES", "Vulkan")
        var activeEngine = engines.first()
        var activeAcceleration = modes.first()
        for (engine in engines) {
            if (engine == "State vector") {
                click("QASM 3 Editor")
                enter("Circuit source", buildString {
                    append("OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[14] q;\n")
                    repeat(34) { append("h q[0];\n") }
                    append("h q[1];\ncx q[1], q[13];")
                })
                click("Apply circuit")
            } else {
                loadBellCircuit()
            }
            click("Simulation options")
            await("Engine")
            await("Acceleration")
            if (activeEngine != engine) {
                choose(activeEngine, engine)
                activeEngine = engine
            }
            await(activeAcceleration)
            click("Done")
            for (mode in modes) {
                click("Simulation options")
                if (activeAcceleration != mode) choose(activeAcceleration, mode)
                activeAcceleration = mode
                await(engine)
                click("Done")
                clickEnabled("Run simulation")
                await("Engine used · $engine")
                val expected = if (mode == "Off") "CPU" else mode
                val actual = compose.onAllNodes(hasText("Acceleration used · ", substring = true))
                    .fetchSemanticsNodes().single().config[androidx.compose.ui.semantics.SemanticsProperties.Text]
                    .single().text
                val fallbackExpected = allowCpuFallback || (mode == "OpenGL ES" && !supportsGlesCompute)
                if (!fallbackExpected || actual != "Acceleration used · CPU")
                    assertEquals("Acceleration used · $expected", actual)
                android.util.Log.i("QubiticaEngineMatrix", "$engine,$mode,${actual.substringAfter("· ")}")
            }
        }
    }

    @Test
    fun largeCircuitUsesPagedOperationsAndExplainsGpuFallback() {
        click("QASM 3 Editor")
        enter("Circuit source", buildString {
            append("OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[2] q;\nbit[2] c;\n")
            repeat(2000) { append("h q[0];\n") }
        })
        click("Apply circuit")
        await("Operations 1–32 of 2000")
        click("Next")
        await("Operations 33–64 of 2000")
        click("Simulation options")
        choose("Off", "Auto")
        choose("Balanced", "Battery saving")
        await("Uses one CPU worker and keeps Auto on CPU.")
        click("Done")
        clickEnabled("Run simulation")
        await("Acceleration used · CPU")
        click("Simulation options")
        choose("Auto", "OpenGL ES")
        click("Done")
        clickEnabled("Run simulation")
        await("GPU fallback · OpenGL ES State vector acceleration requires at least 14 qubits.")
        await("Acceleration used · CPU")
    }

    @Test
    fun restoresSavedCircuitAndSeedAfterAnInterruptedRun() {
        val context = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        val recovery = SimulationRecovery(context)
        val circuit = CircuitDocument(qubits = 3, steps = listOf(CircuitStep(CircuitGate.H, 0)))
        val snapshot = InterruptedSimulation(circuit, SimulatorBackend.STABILIZER, AccelerationMode.OFF,
            SimulationPreset.BATTERY_SAVING, 128, 731uL,
            SimulationNoise().with(NoiseChannel.READOUT_ZERO_TO_ONE, 0.01),
            false, StateSelection(), 0.0)
        try {
            recovery.save(snapshot)
            assertEquals(snapshot, recovery.read())
            click("File")
            click("Restore Interrupted Run")
            await("Run settings restored. Run simulation to restart from the beginning.")
            click("Simulation options")
            await("731")
            await("128")
            await("Stabilizer")
        } finally {
            recovery.clear()
        }
    }

    @Test
    fun stageRealProcessInterruption() {
        org.junit.Assume.assumeTrue(androidx.test.platform.app.InstrumentationRegistry.getArguments().getString("interruptProcess") == "true")
        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[64] q;\nh q;\nh q;")
        click("Apply circuit")
        click("Simulation options")
        choose("State vector", "Stabilizer")
        enter("Shots", "100000")
        enter("Random seed (optional)", "731")
        click("Done")
        clickEnabled("Run simulation")
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText("Sampling shots · ", substring = true)).fetchSemanticsNodes().isNotEmpty()
        }
        android.util.Log.i("QubiticaInterruption", "Interrupting after recovery data was persisted")
        android.os.Process.killProcess(android.os.Process.myPid())
    }

    @Test
    fun readsRecoveryAfterRealProcessInterruption() {
        org.junit.Assume.assumeTrue(androidx.test.platform.app.InstrumentationRegistry.getArguments().getString("verifyInterruption") == "true")
        val recovery = SimulationRecovery(androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext)
        try {
            val snapshot = checkNotNull(recovery.read())
            assertEquals(731uL, snapshot.seed)
            assertEquals(100000, snapshot.shots)
            assertEquals(64, snapshot.circuit.qubits)
            click("File")
            click("Restore Interrupted Run")
            await("Run settings restored. Run simulation to restart from the beginning.")
        } finally {
            recovery.clear()
        }
    }

    @Test
    fun triggerIsolatedQaCrash() {
        val mode = androidx.test.platform.app.InstrumentationRegistry.getArguments().getString("qaCrash")
        org.junit.Assume.assumeTrue(mode == "android" || mode == "native")
        check(BuildConfig.APPLICATION_ID.endsWith(".candidate"))
        android.util.Log.i("QubiticaCrashReport", "Triggering QA crash: $mode")
        if (mode == "native") {
            android.os.Process.sendSignal(android.os.Process.myPid(), 6)
            android.os.SystemClock.sleep(2000)
        } else {
            android.os.Handler(android.os.Looper.getMainLooper()).post {
                throw IllegalStateException("Isolated Qubitica QA crash")
            }
            android.os.SystemClock.sleep(2000)
        }
    }

    @Test
    @androidx.test.filters.SdkSuppress(minSdkVersion = 30)
    fun exportsRecordedAndroidAndNativeCrashes() {
        val registryArgs = androidx.test.platform.app.InstrumentationRegistry.getArguments()
        org.junit.Assume.assumeTrue(registryArgs.getString("verifyQaCrashes") == "true")
        val target = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        check(BuildConfig.APPLICATION_ID.endsWith(".candidate"))
        val data = java.io.ByteArrayOutputStream()
        LocalCrashReport.write(target, data)
        java.util.zip.ZipInputStream(data.toByteArray().inputStream()).use { zip ->
            var entry = zip.nextEntry
            while (entry != null && entry.name != "report.json") entry = zip.nextEntry
            check(entry != null)
            val report = org.json.JSONObject(zip.readBytes().decodeToString())
            val records = report.getJSONArray("processExits")
            val reasons = (0 until records.length()).map { records.getJSONObject(it).getString("reason") }.toSet()
            assertEquals(true, "android_crash" in reasons)
            assertEquals(true, "native_crash" in reasons)
        }
    }

    private fun loadBellCircuit() {
        click("QASM 3 Editor")
        enter("Circuit source", "OPENQASM 3.0;\ninclude \"stdgates.inc\";\nqubit[2] q;\nbit[2] c;\nh q[0];\ncx q[0], q[1];")
        click("Apply circuit")
    }

    private fun selectGate(id: String) {
        enter("Search gates", id)
        val tile = node("Select gate $id")
        tile.performSemanticsAction(SemanticsActions.OnClick)
        tile.assertIsSelected()
    }

    private fun operations(): List<String> =
        compose.onAllNodes(hasText(" on q", substring = true)).fetchSemanticsNodes()
            .flatMap { it.config[androidx.compose.ui.semantics.SemanticsProperties.Text] }
            .map { it.text }
            .filter { it.startsWith("H on ") || it.startsWith("CX on ") }

    private fun choose(button: String, value: String) {
        click(button)
        click(value)
    }

    private fun node(text: String) = compose.onNode(hasText(text) or hasContentDescription(text))

    private fun await(text: String) {
        compose.waitUntil(20_000) { compose.onAllNodes(hasText(text) or hasContentDescription(text)).fetchSemanticsNodes().isNotEmpty() }
    }

    private fun click(text: String) {
        await(text)
        reveal(compose.onNode((hasText(text) or hasContentDescription(text)) and hasClickAction())).performClick()
    }

    private fun clickEnabled(text: String) {
        val target = (hasText(text) or hasContentDescription(text)) and hasClickAction() and isEnabled()
        compose.waitUntil(20_000) { compose.onAllNodes(target).fetchSemanticsNodes().isNotEmpty() }
        reveal(compose.onNode(target)).performClick()
    }

    private fun enter(label: String, value: String) {
        reveal(compose.onNode(hasText(label) and hasSetTextAction())).performTextReplacement(value)
    }

    private fun reveal(node: SemanticsNodeInteraction): SemanticsNodeInteraction {
        if (!node.isDisplayed()) node.performScrollTo()
        return node
    }
}
