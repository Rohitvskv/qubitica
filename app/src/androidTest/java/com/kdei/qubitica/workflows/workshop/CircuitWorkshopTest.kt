package com.kdei.qubitica

import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isEnabled
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class CircuitWorkshopTest {
    @get:Rule
    val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun terminalReadoutUsesOneStateEvolution() {
        val width = 12
        val qubits = 0 until width
        val gates = qubits.map { CircuitStep(CircuitGate.H, it) }
        val terminal = CircuitDocument(qubits = width, steps = gates +
            qubits.map { CircuitStep(CircuitGate.MEASURE, it) })
        val early = terminal.copy(steps = listOf(CircuitStep(CircuitGate.MEASURE, 0)) + terminal.steps)
        val noise = SimulationNoise().with(NoiseChannel.READOUT_ZERO_TO_ONE, 0.02)
        val fast = LocalSimulator.run(terminal, SimulatorBackend.STATE_VECTOR, 2048, noise, seed = 26uL)
        val trajectory = LocalSimulator.run(early, SimulatorBackend.STATE_VECTOR, 2048, noise, seed = 26uL)
        assertEquals(2048, fast.outcomes.sumOf(Outcome::count) + fast.omittedShots)
        assertEquals(2048, trajectory.outcomes.sumOf(Outcome::count) + trajectory.omittedShots)
        android.util.Log.i("QubiticaPerf", "Readout-only: 12 qubits, 2048 shots, " +
            "terminal ${fast.elapsedMillis} ms; early measurement ${trajectory.elapsedMillis} ms")
    }

    @Test
    fun longRunCanBeCancelledAndFollowedByAnotherRun() {
        val circuit = CircuitDocument(qubits = 64, steps = List(128) { index ->
            CircuitStep(CircuitGate.H, index % 32)
        })
        val worker = java.util.concurrent.Executors.newFixedThreadPool(2)
        try {
            val args = androidx.test.platform.app.InstrumentationRegistry.getArguments()
            val cycles = args.getString("cancellationCycles")?.toInt() ?: 1
            require(cycles in 1..100)
            repeat(cycles) {
                SimulationCancellation().use { cancellation ->
                    val entered = java.util.concurrent.CountDownLatch(1)
                    val future = worker.submit<Boolean> {
                        entered.countDown()
                        try {
                            LocalSimulator.run(circuit, SimulatorBackend.STABILIZER, 100_000,
                                cancellation = cancellation)
                            false
                        } catch (_: SimulationCancelledException) {
                            true
                        }
                    }
                    assertTrue(entered.await(5, java.util.concurrent.TimeUnit.SECONDS))
                    Thread.sleep(70)
                    assertTrue(!future.isDone)
                    cancellation.cancel()
                    assertTrue(future.get(10, java.util.concurrent.TimeUnit.SECONDS))
                }
                assertEquals(32, LocalSimulator.run(CircuitDocument.bellPair(),
                    SimulatorBackend.STATE_VECTOR, 32).outcomes.sumOf(Outcome::count))
            }
            SimulationCancellation().use { cancellation ->
                cancellation.cancel()
                cancellation.setPaused(true)
                val future = worker.submit<Boolean> {
                    try {
                        LocalSimulator.run(circuit, SimulatorBackend.STABILIZER, 32,
                            cancellation = cancellation)
                        false
                    } catch (_: SimulationCancelledException) {
                        true
                    }
                }
                assertTrue("A pause after cancellation must not block the native worker",
                    future.get(5, java.util.concurrent.TimeUnit.SECONDS))
            }
            val sharedBudget = 48L * 1024 * 1024
            val bell = CircuitDocument.bellPair()
            SimulationCancellation().use { active ->
                val activeRun = worker.submit<SimulationResult> {
                    LocalSimulator.run(circuit, SimulatorBackend.STABILIZER, 100_000,
                        cancellation = active, memoryBudgetBytes = sharedBudget)
                }
                val deadline = System.nanoTime() + java.util.concurrent.TimeUnit.SECONDS.toNanos(5)
                while (active.progress() == -1 && !activeRun.isDone && System.nanoTime() < deadline) {
                    Thread.sleep(1)
                }
                assertTrue("First simulation must hold its reservation", active.progress() != -1 && !activeRun.isDone)
                active.setPaused(true)
                SimulationCancellation().use { queued ->
                    val waiting = worker.submit<Boolean> {
                        try {
                            LocalSimulator.run(bell, SimulatorBackend.STATE_VECTOR, 32,
                                cancellation = queued, memoryBudgetBytes = sharedBudget)
                            false
                        } catch (_: SimulationCancelledException) {
                            true
                        }
                    }
                    Thread.sleep(100)
                    assertTrue("The second simulation must wait for memory", !waiting.isDone && queued.progress() == -1)
                    queued.cancel()
                    assertTrue("A queued simulation must be cancellable", waiting.get(5, java.util.concurrent.TimeUnit.SECONDS))
                }
                active.cancel()
                val failure = assertThrows(java.util.concurrent.ExecutionException::class.java) {
                    activeRun.get(5, java.util.concurrent.TimeUnit.SECONDS)
                }
                assertTrue(failure.cause is SimulationCancelledException)
            }
            assertEquals(32, LocalSimulator.run(bell, SimulatorBackend.STATE_VECTOR, 32,
                memoryBudgetBytes = sharedBudget).outcomes.sumOf(Outcome::count))
        } finally {
            worker.shutdownNow()
        }
    }

    @Test
    fun representativeNoisyEntangledWorkloads() {
        val widths = mapOf(SimulatorBackend.STATE_VECTOR to 11, SimulatorBackend.DENSITY_MATRIX to 6,
            SimulatorBackend.STABILIZER to 24, SimulatorBackend.MPS to 12)
        for ((backend, width) in widths) {
            val steps = buildList {
                add(CircuitStep(CircuitGate.H, 0))
                for (wire in 1 until width) add(CircuitStep(CircuitGate.CX, wire, control = wire - 1))
                repeat(4) { layer ->
                    for (wire in 0 until width - 1) {
                        add(CircuitStep(if (layer % 2 == 0) CircuitGate.H else CircuitGate.S, wire))
                        add(CircuitStep(CircuitGate.CX, wire + 1, control = wire))
                    }
                }
            }
            val noise = SimulationNoise().with(NoiseChannel.DEPOLARIZING, 0.002)
                .with(NoiseChannel.READOUT_ZERO_TO_ONE, 0.01)
            val result = LocalSimulator.run(CircuitDocument(qubits = width, steps = steps),
                backend, 32, noise, seed = 26uL)
            assertEquals(32, result.outcomes.sumOf(Outcome::count) + result.omittedShots)
            android.util.Log.i("QubiticaPerf", "${android.os.Build.MODEL} · ${backend.title}: " +
                "$width qubits, ${steps.size} gates, 32 shots, ${result.elapsedMillis} ms")
        }
    }

    @Test
    fun reducedStatesRespectTraceAndKeepSelectedWireOrder() {
        val largeBell = CircuitDocument(qubits = 9, steps = listOf(
            CircuitStep(CircuitGate.H, 0), CircuitStep(CircuitGate.CX, 8, control = 0)
        ))
        for (backend in listOf(SimulatorBackend.STATE_VECTOR, SimulatorBackend.DENSITY_MATRIX)) {
            val snapshot = LocalSimulator.run(largeBell, backend, 32, includeState = true,
                stateSelection = StateSelection(retained = listOf(8))).state!!
            assertEquals(QuantumStateKind.DENSITY, snapshot.kind)
            assertEquals(listOf(8), snapshot.retained)
            assertEquals(0.5, snapshot.values[0].real, 1e-12)
            assertEquals(0.0, snapshot.values[1].magnitude, 1e-12)
            assertEquals(0.5, snapshot.values[3].real, 1e-12)
        }
        val ordered = CircuitDocument(qubits = 4, steps = listOf(CircuitStep(CircuitGate.X, 0)))
        val reduced = LocalSimulator.run(ordered, SimulatorBackend.STATE_VECTOR, 16, includeState = true,
            stateSelection = StateSelection(retained = listOf(3, 0))).state!!
        assertEquals(1.0, reduced.values[10].real, 1e-12)
    }

    @Test
    fun branchSnapshotsFollowMeasurementFeedforward() {
        val circuit = CircuitDocument(qubits = 2, classicalBits = 3, steps = listOf(
            CircuitStep(CircuitGate.H, 0),
            CircuitStep(CircuitGate.MEASURE, 0, measurementBit = 2),
            CircuitStep(CircuitGate.X, 1, condition = ClassicalCondition(2, true))
        ))
        val branch = StateSelection(branch = "1")
        val vector = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 64, seed = 4uL,
            includeState = true, stateSelection = branch).state!!
        assertEquals("1", vector.branch)
        assertEquals(0.5, vector.branchProbability!!, 1e-12)
        assertEquals(1.0, vector.values[3].real, 1e-12)
        val density = LocalSimulator.run(circuit, SimulatorBackend.DENSITY_MATRIX, 64,
            includeState = true, stateSelection = StateSelection(listOf(1), "0")).state!!
        assertEquals(0.5, density.branchProbability!!, 1e-12)
        assertEquals(1.0, density.values[0].real, 1e-12)
        val deterministic = CircuitDocument(qubits = 1, steps = listOf(CircuitStep(CircuitGate.MEASURE, 0)))
        val impossible = LocalSimulator.run(deterministic, SimulatorBackend.STATE_VECTOR, 16,
            includeState = true, stateSelection = branch)
        assertEquals(null, impossible.state)
        assertTrue(impossible.stateUnavailable.orEmpty().contains("zero probability"))
    }

    @Test
    fun stabilizerAndMpsExposeBackendDiagnostics() {
        val bell = CircuitDocument.bellPair()
        val stabilizer = LocalSimulator.run(bell, SimulatorBackend.STABILIZER, 32).stabilizerDiagnostics!!
        assertTrue(stabilizer.tableauBytes > 0)
        assertEquals(32L, stabilizer.randomMeasurements)
        assertEquals(32L, stabilizer.deterministicMeasurements)
        val mps = LocalSimulator.run(bell, SimulatorBackend.MPS, 32)
        assertEquals(2, mps.peakBondDimension)
        assertTrue(mps.peakMpsBytes!! > 0)
    }

    @Test
    fun qasmFilesFlattenRegistersAndPreserveSeededVisualResults() {
        val source = """
            OPENQASM 3.0;
            include "stdgates.inc";
            qubit[2] controls;
            bit flag;
            qubit data;
            bit[2] measured;
            x controls;
            ctrl(2) @ x controls[0], controls[1], data;
            flag = measure data;
            if (flag != false) { inv @ p(pi/4) data; reset data; }
            measure controls -> measured;
        """.trimIndent()
        val imported = OpenQasmFile.read(source.byteInputStream(), "Imported")
        val expected = CircuitDocument("Imported", 3, listOf(
            CircuitStep(CircuitGate.X, 0), CircuitStep(CircuitGate.X, 1),
            CircuitStep(CircuitGate.CCX, 2, control = 0, secondControl = 1),
            CircuitStep(CircuitGate.MEASURE, 2, measurementBit = 0),
            CircuitStep(CircuitGate.P, 2, angleRadians = -Math.PI / 4,
                condition = ClassicalCondition(0, true)),
            CircuitStep(CircuitGate.RESET, 2, condition = ClassicalCondition(0, true)),
            CircuitStep(CircuitGate.MEASURE, 0, measurementBit = 1),
            CircuitStep(CircuitGate.MEASURE, 1, measurementBit = 2)
        ))
        assertEquals(expected, imported)
        val output = java.io.ByteArrayOutputStream()
        OpenQasmFile.write(output, OpenQasm.generate(imported))
        val roundTrip = OpenQasmFile.read(output.toByteArray().inputStream(), "Imported")
        assertEquals(expected, roundTrip)
        val options = SimulationNoise().with(NoiseChannel.READOUT_ONE_TO_ZERO, 0.2)
        val visual = LocalSimulator.run(expected, SimulatorBackend.STATE_VECTOR, 128, options, seed = 9uL)
        val qasm = LocalSimulator.run(roundTrip, SimulatorBackend.STATE_VECTOR, 128, options, seed = 9uL)
        assertEquals(visual.copy(elapsedMillis = 0, peakProcessKiB = null), qasm.copy(elapsedMillis = 0, peakProcessKiB = null))
        val invalid = assertThrows(QasmException::class.java) {
            OpenQasmFile.read(source.replace("measure controls -> measured", "measure controls -> flag").byteInputStream(), "Bad")
        }
        assertEquals(11, invalid.line)
    }

    @Test
    fun qasmHandlesNegativeControlsAndRejectsUnequalBroadcasts() {
        val head = "OPENQASM 3.0; include \"stdgates.inc\"; qubit[2] a; qubit[1] b;"
        val parsed = OpenQasm.parse(head + "\nnegctrl @ x a[0], b[0];")
        assertEquals(listOf(CircuitGate.X, CircuitGate.CX, CircuitGate.X), parsed.steps.map { it.gate })
        assertEquals(listOf(Outcome("100", 16)), LocalSimulator.run(parsed, SimulatorBackend.STATE_VECTOR, 16).outcomes)
        val invalid = assertThrows(QasmException::class.java) { OpenQasm.parse(head + "\ncx a, b;") }
        assertEquals(2, invalid.line)
    }

    @Test
    fun remainingNativeCatalogPreservesOraclePayloadsAndPreflightsBackend() {
        val axis = listOf(ComplexStateValue(0.0, 0.0), ComplexStateValue(1.0, 0.0))
        val document = CircuitDocument(qubits = 2, steps = listOf(
            CircuitStep(CircuitGate.BOOLEAN_ORACLE, 0, additionalTargets = listOf(1), markedInputs = listOf(0)),
            CircuitStep(CircuitGate.REFLECTION, 1, reflectionAxis = axis),
            CircuitStep(CircuitGate.INCREMENTER, 0, additionalTargets = listOf(1))
        ))
        val restored = PortableCircuitFile.read(PortableCircuitFile.encode(document).inputStream())
        assertEquals(document, restored)
        LocalSimulator.check(restored, SimulatorBackend.STATE_VECTOR, 16, SimulationNoise())
        assertEquals(listOf(Outcome("11", 16)),
            LocalSimulator.run(restored, SimulatorBackend.STATE_VECTOR, 16).outcomes)
        val failure = assertThrows(IllegalArgumentException::class.java) {
            LocalSimulator.check(restored, SimulatorBackend.STABILIZER, 16, SimulationNoise())
        }
        assertTrue(failure.message.orEmpty().startsWith("Step 1:"))
    }

    @Test
    fun specialOperationsRunAndSaveTheirOwnSetups() {
        val context = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        val store = SpecialSetupStore(context, "test-operation-setups")
        val photon = SpecialSetup(first = 1)
        store.save(SpecialGate.ADD, photon)
        assertEquals(photon, store.load(SpecialGate.ADD))
        val addition = SpecialSimulator.run(SpecialGate.ADD, photon)
        assertEquals(2.0, addition.weight, 1e-12)
        assertEquals("2", addition.states.single { it.value.magnitude > 1e-9 }.basis)
        val syndrome = SpecialSetup(first = 1, paulis = "ZI")
        store.save(SpecialGate.SYNDROME, syndrome)
        assertEquals(syndrome, store.load(SpecialGate.SYNDROME))
        val extracted = SpecialSimulator.run(SpecialGate.SYNDROME, syndrome)
        assertEquals("101", extracted.states.single { it.value.magnitude > 1e-9 }.basis)
        assertEquals(0.5, SpecialSimulator.run(SpecialGate.MAGIC, SpecialSetup()).weight, 1e-12)
    }

    @Test
    fun independentClassicalRegisterAndGeneralOperandsRoundTrip() {
        val circuit = CircuitDocument("General circuit", 4, listOf(
            CircuitStep(CircuitGate.U3, 0, angleRadians = Math.PI, additionalAngles = listOf(0.0, 0.0)),
            CircuitStep(CircuitGate.X, 1), CircuitStep(CircuitGate.X, 2),
            CircuitStep(CircuitGate.MCX, 3, control = 0, additionalControls = listOf(1, 2)),
            CircuitStep(CircuitGate.MEASURE, 3, measurementBit = 5),
            CircuitStep(CircuitGate.RESET, 2, condition = ClassicalCondition(5, true)),
            CircuitStep(CircuitGate.MEASURE, 2, measurementBit = 0)
        ), classicalBits = 6)
        val reopened = PortableCircuitFile.read(PortableCircuitFile.encode(circuit).inputStream())
        assertEquals(circuit, reopened)
        assertEquals(listOf(Outcome("100000", 32)),
            LocalSimulator.run(reopened, SimulatorBackend.STATE_VECTOR, 32, seed = 0uL).outcomes)
        val qasm = """
            OPENQASM 3.0;
            include "stdgates.inc";
            qubit[2] q;
            bit[5] c;
            x q[0];
            c[4] = measure q[0];
            if (c[4] == 1) { x q[1]; }
            c[1] = measure q[1];
        """.trimIndent()
        val parsed = OpenQasm.parse(qasm)
        assertEquals(5, parsed.classicalWidth)
        assertEquals(parsed, OpenQasm.parse(OpenQasm.generate(parsed)))
        assertEquals(listOf(Outcome("10010", 32)), LocalSimulator.run(parsed, SimulatorBackend.STATE_VECTOR, 32).outcomes)
        val legacy = """{"format":"qubitica-circuit","version":1,"circuit":{"title":"Legacy","qubits":2,"steps":[{"gate":"X","target":1},{"gate":"Measure","target":1}]}}"""
        val old = PortableCircuitFile.read(legacy.byteInputStream())
        assertEquals(2, old.classicalWidth)
        assertEquals(listOf(Outcome("10", 32)), LocalSimulator.run(old, SimulatorBackend.STATE_VECTOR, 32).outcomes)
    }

    @Test
    fun largerAndroidRunsRespectLimitsAndAccountForEveryShot() {
        for (backend in SimulatorBackend.entries) {
            val width = backend.maxQubits
            val circuit = CircuitDocument(qubits = width, steps = listOf(CircuitStep(CircuitGate.X, width - 1)))
            val result = LocalSimulator.run(circuit, backend, 32, seed = 3uL)
            assertEquals(listOf(Outcome("1".padEnd(width, '0'), 32)), result.outcomes)
            android.util.Log.i("QubiticaCapacity", "${backend.title}: $width qubits, 32 shots, ${result.elapsedMillis} ms")
            if (backend == SimulatorBackend.MPS) assertEquals(1, result.peakBondDimension)
            assertThrows(IllegalArgumentException::class.java) {
                LocalSimulator.run(circuit.copy(qubits = width + 1), backend, 1)
            }
        }
        val uniform = CircuitDocument(qubits = 10, steps = List(10) { CircuitStep(CircuitGate.H, it) })
        val result = LocalSimulator.run(uniform, SimulatorBackend.STATE_VECTOR, 100_000, seed = 4uL)
        assertEquals(256, result.outcomes.size)
        assertEquals(1024 - 256, result.omittedOutcomes)
        assertEquals(100_000, result.outcomes.sumOf(Outcome::count) + result.omittedShots)
        android.util.Log.i("QubiticaCapacity", "State vector: 10 qubits, 100000 shots, ${result.elapsedMillis} ms")
    }

    @Test
    fun expandedCatalogRunsNativeExamplesAndTwoControlGates() {
        val example = LocalSimulator.runExample(AlgorithmExample.BERNSTEIN_VAZIRANI,
            SimulatorBackend.STATE_VECTOR, 64, seed = 15uL)
        assertEquals(listOf(Outcome("101", 64)), example.outcomes)
        assertEquals(AlgorithmExample.BERNSTEIN_VAZIRANI, example.example)
        AlgorithmExample.entries.forEach {
            assertEquals(64, LocalSimulator.runExample(it, SimulatorBackend.STATE_VECTOR, 64,
                seed = 15uL).outcomes.sumOf(Outcome::count))
        }

        val circuit = CircuitDocument(qubits = 3, steps = listOf(
            CircuitStep(CircuitGate.X, 0), CircuitStep(CircuitGate.X, 1),
            CircuitStep(CircuitGate.CCX, 2, control = 0, secondControl = 1)
        ))
        val roundTrip = PortableCircuitFile.read(PortableCircuitFile.encode(circuit).inputStream())
        assertEquals(circuit, roundTrip)
        assertEquals(listOf(Outcome("111", 64)),
            LocalSimulator.run(roundTrip, SimulatorBackend.STATE_VECTOR, 64).outcomes)
    }

    @Test
    fun stateDataPreservesPhaseAndDensityCoherenceBeforeReadout() {
        val circuit = CircuitDocument(qubits = 1, steps = listOf(
            CircuitStep(CircuitGate.H, 0), CircuitStep(CircuitGate.S, 0),
            CircuitStep(CircuitGate.MEASURE, 0)
        ))
        val noise = SimulationNoise().with(NoiseChannel.READOUT_ONE_TO_ZERO, 1.0)
        val vector = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 64, noise, includeState = true)
        val amplitudes = requireNotNull(vector.state)
        assertEquals(QuantumStateKind.VECTOR, amplitudes.kind)
        assertEquals(kotlin.math.sqrt(0.5), amplitudes.values[1].imaginary, 1e-12)
        assertEquals(listOf(Outcome("0", 64)), vector.outcomes)
        val density = requireNotNull(LocalSimulator.run(
            circuit, SimulatorBackend.DENSITY_MATRIX, 64, includeState = true
        ).state)
        assertEquals(QuantumStateKind.DENSITY, density.kind)
        assertEquals(-0.5, density.values[1].imaginary, 1e-12)
        val branch = circuit.copy(steps = circuit.steps + CircuitStep(CircuitGate.X, 0))
        val data = LocalSimulator.run(branch, SimulatorBackend.STATE_VECTOR, 64, includeState = true)
        assertEquals(null, data.state)
        assertTrue(data.stateUnavailable.orEmpty().contains("end of the circuit"))
        assertEquals(64, data.outcomes.sumOf { it.count })
    }

    @Test
    fun qasmParsesVisualEquivalentAndReportsUnsupportedSyntax() {
        val body = """
            OPENQASM 3.0;
            include "stdgates.inc";
            qubit[2] work;
            bit[2] result;
            h work[0]; /* two statements on this line */ cx work[0], work[1];
            result[0] = measure work[0];
            if (result[0] == 1) { rz(-(pi/2 + pi/2)) work[1]; }
            measure work[1] -> result[1];
        """.trimIndent()
        val expected = CircuitDocument("QASM test", 2, CircuitDocument.bellPair().steps + listOf(
            CircuitStep(CircuitGate.MEASURE, 0),
            CircuitStep(CircuitGate.RZ, 1, angleRadians = -Math.PI, condition = ClassicalCondition(0, true)),
            CircuitStep(CircuitGate.MEASURE, 1)
        ))
        val parsed = OpenQasm.parse(body, expected.title)
        assertEquals(expected, parsed)
        assertEquals(expected, OpenQasm.parse(OpenQasm.generate(expected), expected.title))
        assertEquals(
            LocalSimulator.run(expected, SimulatorBackend.STATE_VECTOR, 128, seed = 12uL).copy(elapsedMillis = 0, peakProcessKiB = null),
            LocalSimulator.run(parsed, SimulatorBackend.STATE_VECTOR, 128, seed = 12uL).copy(elapsedMillis = 0, peakProcessKiB = null)
        )
        val unsupported = assertThrows(QasmException::class.java) {
            OpenQasm.parse(body + "\nwhile (true) { reset work[0]; }")
        }
        assertEquals(9, unsupported.line)
        assertThrows(QasmException::class.java) {
            OpenQasm.parse(body.replace("result[0] = measure work[0]", "result[2] = measure work[0]"))
        }
    }

    @Test
    fun qasmEditorAppliesGeneratedCircuit() {
        compose.onNodeWithText("QASM 3 Editor").performClick()
        compose.onNodeWithText("Circuit source").assertIsDisplayed()
        compose.onNodeWithText("Apply circuit").performClick()
        val runButton = androidx.compose.ui.test.hasContentDescription("Run simulation") and isEnabled()
        compose.waitUntil(10_000) { compose.onAllNodes(runButton).fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(runButton).performScrollTo().performClick()
        compose.waitUntil(10_000) {
            compose.onAllNodes(androidx.compose.ui.test.hasText("Measurement results"))
                .fetchSemanticsNodes().isNotEmpty()
        }
        compose.onNodeWithText("00").performScrollTo().assertIsDisplayed()
        compose.onNodeWithText("11").performScrollTo().assertIsDisplayed()
    }

    @Test
    fun portableCircuitRoundTripPreservesOperationsAndSeededResults() {
        val original = CircuitDocument("Bell pair • portable", 2, listOf(
            CircuitStep(CircuitGate.H, 0),
            CircuitStep(CircuitGate.RZ, 0, angleRadians = 0.25),
            CircuitStep(CircuitGate.SWAP, 0, secondTarget = 1),
            CircuitStep(CircuitGate.MEASURE, 1),
            CircuitStep(CircuitGate.RESET, 0),
            CircuitStep(CircuitGate.X, 0, condition = ClassicalCondition(1, true)),
            CircuitStep(CircuitGate.MEASURE, 0)
        ))
        val export = PortableCircuitFile.encode(original)
        val imported = PortableCircuitFile.read(export.inputStream())
        assertEquals(original, imported)
        val first = LocalSimulator.run(original, SimulatorBackend.STATE_VECTOR, 128, seed = 42uL)
        assertEquals(first.copy(elapsedMillis = 0, peakProcessKiB = null), LocalSimulator.run(imported, SimulatorBackend.STATE_VECTOR, 128, seed = 42uL).copy(elapsedMillis = 0, peakProcessKiB = null))

        val unsupported = org.json.JSONObject(export.toString(Charsets.UTF_8)).put("version", 99)
        assertThrows(IllegalArgumentException::class.java) {
            PortableCircuitFile.read(unsupported.toString().byteInputStream())
        }
        val invalid = org.json.JSONObject(export.toString(Charsets.UTF_8))
        invalid.getJSONObject("circuit").getJSONArray("steps").getJSONObject(0).put("target", 0.5)
        assertThrows(IllegalArgumentException::class.java) {
            PortableCircuitFile.read(invalid.toString().byteInputStream())
        }
    }

    @Test
    fun classicalConditionUsesTheRecordedBitAcrossBackends() {
        val controlled = CircuitStep(CircuitGate.X, 1, condition = ClassicalCondition(0, true))
        val circuit = CircuitDocument(steps = listOf(
            CircuitStep(CircuitGate.X, 0), CircuitStep(CircuitGate.MEASURE, 0),
            controlled, CircuitStep(CircuitGate.MEASURE, 1)
        ))
        val skipped = circuit.copy(steps = circuit.steps.drop(1))
        for (backend in SimulatorBackend.entries) {
            assertEquals(listOf(Outcome("11", 64)), LocalSimulator.run(circuit, backend, 64).outcomes)
            assertEquals(listOf(Outcome("00", 64)), LocalSimulator.run(skipped, backend, 64).outcomes)
        }
    }

    @Test
    fun measurementRecordsBeforeResetAndLaterMeasurementOverwrites() {
        val document = CircuitDocument(steps = listOf(
            CircuitStep(CircuitGate.X, 0),
            CircuitStep(CircuitGate.MEASURE, 0),
            CircuitStep(CircuitGate.RESET, 0),
            CircuitStep(CircuitGate.CX, 1, control = 0),
            CircuitStep(CircuitGate.MEASURE, 1)
        ))
        val overwrite = document.copy(steps = document.steps + CircuitStep(CircuitGate.MEASURE, 0))
        for (backend in SimulatorBackend.entries) {
            assertEquals(listOf(Outcome("01", 64)), LocalSimulator.run(document, backend, 64).outcomes)
            assertEquals(listOf(Outcome("00", 64)), LocalSimulator.run(overwrite, backend, 64).outcomes)
        }
    }

    @Test
    fun fixedSeedReplaysCountsAndExposesExactProbabilities() {
        val circuit = CircuitDocument.bellPair()
        val seed = ULong.MAX_VALUE
        val first = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 128, seed = seed)
        val replay = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 128, seed = seed)
        assertEquals(seed.toString(), first.seed)
        assertEquals(first.outcomes, replay.outcomes)
        val exact = requireNotNull(first.exactProbabilities)
        assertEquals(setOf("00", "11"), exact.keys)
        assertEquals(0.5, exact.getValue("00"), 1e-12)
        assertEquals(0.5, exact.getValue("11"), 1e-12)
    }

    @Test
    fun gateAndReadoutNoiseReachTheNativeSimulator() {
        val circuit = CircuitDocument(qubits = 1, steps = listOf(CircuitStep(CircuitGate.X, 0)))
        for (backend in SimulatorBackend.entries) {
            assertEquals(listOf(Outcome("1", 128)), LocalSimulator.run(circuit, backend, 128).outcomes)
            for (channel in listOf(NoiseChannel.BIT_FLIP, NoiseChannel.READOUT_ONE_TO_ZERO)) {
                val noise = SimulationNoise().with(channel, 1.0)
                assertEquals(listOf(Outcome("0", 128)), LocalSimulator.run(circuit, backend, 128, noise).outcomes)
            }
        }
    }

    @Test
    fun twoTargetGateUsesBothWires() {
        val document = CircuitDocument(steps = listOf(
            CircuitStep(CircuitGate.X, 0),
            CircuitStep(CircuitGate.SWAP, 0, secondTarget = 1)
        ))
        val result = LocalSimulator.run(document, SimulatorBackend.STATE_VECTOR, 128)
        assertEquals(listOf(Outcome("10", 128)), result.outcomes)
    }

    @Test
    fun savedCircuitSurvivesReopeningAndCanBeUpdated() = kotlinx.coroutines.runBlocking {
        val context = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        val directory = java.io.File(context.cacheDir, java.util.UUID.randomUUID().toString())
        val document = CircuitDocument.bellPair().copy(steps = CircuitDocument.bellPair().steps +
            listOf(CircuitStep(CircuitGate.RZ, 0, angleRadians = 0.75), CircuitStep(CircuitGate.SWAP, 0, secondTarget = 1, condition = ClassicalCondition(1, false))))
        try {
            val first = LocalCircuitRepository(directory).save(null, document)
            val reopened = LocalCircuitRepository(directory)
            assertEquals(first, reopened.list().single())
            val updated = document.copy(title = "Updated Bell pair")
            reopened.save(first.id, updated)
            assertEquals(updated, LocalCircuitRepository(directory).list().single().document)
        } finally {
            java.io.File(directory, "circuits.json").delete()
            directory.delete()
        }
    }

    @Test
    fun bellExampleRunsFromTheWorkshop() {
        val runButton = androidx.compose.ui.test.hasContentDescription("Run simulation") and isEnabled()
        compose.waitUntil(10_000) { compose.onAllNodes(runButton).fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(runButton).performScrollTo().performClick()
        compose.waitUntil(10_000) {
            compose.onAllNodes(androidx.compose.ui.test.hasText("Measurement results"))
                .fetchSemanticsNodes().isNotEmpty()
        }
        compose.onNodeWithText("00").performScrollTo().assertIsDisplayed()
        compose.onNodeWithText("11").performScrollTo().assertIsDisplayed()
    }

    @Test
    fun circuitBridgeRunsEveryBackendAndReportsAnUnsupportedGate() {
        for (backend in SimulatorBackend.entries) {
            val result = LocalSimulator.run(CircuitDocument.bellPair(), backend, 128)
            assertEquals(setOf("00", "11"), result.outcomes.map { it.bits }.toSet())
            assertEquals(128, result.outcomes.sumOf { it.count })
        }
        val circuit = CircuitDocument(steps = listOf(CircuitStep(CircuitGate.T, 0)))
        val error = assertThrows(IllegalArgumentException::class.java) {
            LocalSimulator.run(circuit, SimulatorBackend.STABILIZER, 128)
        }
        assertTrue(error.message.orEmpty().startsWith("Step 1:"))
    }
}
