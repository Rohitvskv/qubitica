package com.kdei.qubitica

import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class ComputationStrategyTest {
    @Test
    fun eligibleCircuitAgreesWithCpuAndReplaysSeed() {
        val steps = buildList {
            add(CircuitStep(CircuitGate.H, 0))
            add(CircuitStep(CircuitGate.CX, 1, control = 0))
            add(CircuitStep(CircuitGate.CZ, 1, control = 0))
            add(CircuitStep(CircuitGate.H, 0))
            add(CircuitStep(CircuitGate.H, 1))
            add(CircuitStep(CircuitGate.H, 3))
            add(CircuitStep(CircuitGate.T, 3))
            add(CircuitStep(CircuitGate.S, 3))
            add(CircuitStep(CircuitGate.Z, 3))
            add(CircuitStep(CircuitGate.H, 3))
            add(CircuitStep(CircuitGate.X, 4))
            repeat(16) {
                add(CircuitStep(CircuitGate.T, 1))
                add(CircuitStep(CircuitGate.SWAP, 1, secondTarget = 2))
            }
        }
        val circuit = CircuitDocument("Computation check", 14, steps)
        val reference = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = 123uL, includeState = true)
        val preferred = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = 123uL)
        assertFalse(reference.usedGpu)
        val requireGpu = InstrumentationRegistry.getArguments().getString("requireGpu") == "true"
        if (requireGpu) assertTrue("Expected GLES acceleration on this test device", preferred.usedGpu)
        Log.i("QubiticaCompute", "GPU dispatched=${preferred.usedGpu}")
        assertEquals(preferred.outcomes,
            LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = 123uL).outcomes)
        val expected = checkNotNull(reference.exactProbabilities)
        val actual = checkNotNull(preferred.exactProbabilities)
        for (label in expected.keys + actual.keys) {
            assertEquals(expected[label] ?: 0.0, actual[label] ?: 0.0, 1e-5)
        }

        val unsupported = circuit.copy(steps = circuit.steps + CircuitStep(CircuitGate.Y, 3))
        assertFalse(LocalSimulator.run(unsupported, SimulatorBackend.STATE_VECTOR, 8).usedGpu)
        assertFalse(LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 8,
            noise = SimulationNoise().with(NoiseChannel.DEPOLARIZING, .01)).usedGpu)
        val dynamic = CircuitDocument("Dynamic fallback", 14, List(32) { CircuitStep(CircuitGate.I, 0) } + listOf(
            CircuitStep(CircuitGate.X, 0),
            CircuitStep(CircuitGate.MEASURE, 0),
            CircuitStep(CircuitGate.X, 1, condition = ClassicalCondition(0, true)),
            CircuitStep(CircuitGate.MEASURE, 1, measurementBit = 0)
        ), classicalBits = 1)
        val dynamicResult = LocalSimulator.run(dynamic, SimulatorBackend.STATE_VECTOR, 32, seed = 123uL)
        assertFalse(dynamicResult.usedGpu)
        assertEquals(listOf(Outcome("1", 32)), dynamicResult.outcomes)

    }

    @Test
    fun profileVulkanNativeHeap() {
        val args = InstrumentationRegistry.getArguments()
        org.junit.Assume.assumeTrue(args.getString("profileVulkanHeap") == "true")
        val iterations = args.getString("heapIterations")?.toInt() ?: 2_000
        require(iterations in 100..10_000)
        val cpuOnly = args.getString("heapCpuOnly") == "true"
        val variedWidth = args.getString("heapVariedWidth") == "true"
        val widths = if (variedWidth) listOf(6, 7, 8) else listOf(6)
        val circuits = widths.map { width ->
            CircuitDocument("Native heap diagnostic", width, listOf(
                CircuitStep(CircuitGate.H, 0),
                CircuitStep(CircuitGate.CX, width - 1, control = 0)
            ))
        }
        val cpu = ExecutionTarget.CPU_STATE_VECTOR
        val vulkan = ExecutionTarget.VULKAN_STATE_VECTOR
        val outcomes = circuits.map { circuit ->
            LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = 7316uL, target = cpu).outcomes
        }
        val heapSamples = LongArray(iterations)
        var dispatched = 0
        repeat(iterations) { index ->
            val fixture = (index / 2) % circuits.size
            val target = if (cpuOnly || index % 2 == 0) cpu else vulkan
            val run = LocalSimulator.run(circuits[fixture], SimulatorBackend.STATE_VECTOR, 32, seed = 7316uL, target = target)
            assertEquals(outcomes[fixture], run.outcomes)
            assertEquals("Vulkan dispatch at cycle $index", target == vulkan, run.usedVulkan)
            if (run.usedVulkan) dispatched++
            heapSamples[index] = android.os.Debug.getNativeHeapAllocatedSize()
            if ((index + 1) % 25 == 0) {
                Log.i("QubiticaNativeHeap", "cpuOnly=$cpuOnly variedWidth=$variedWidth cycle=${index + 1} allocatedBytes=${heapSamples[index]}")
            }
        }
        val window = if (iterations == 1_000) 250 else 500
        if (iterations >= 1_000) {
            fun median(from: Int, until: Int): Long {
                val sorted = heapSamples.copyOfRange(from, until).sortedArray()
                return (sorted[sorted.size / 2 - 1] + sorted[sorted.size / 2]) / 2
            }
            val early = median(100, 100 + window)
            val late = median(iterations - window, iterations)
            val growth = late - early
            val evidence = android.os.Bundle().apply {
                putString("stream", "\ncycles=$iterations cpuOnly=$cpuOnly variedWidth=$variedWidth vulkanDispatches=$dispatched earlyHeap=$early lateHeap=$late growth=$growth threshold=262144\n")
            }
            InstrumentationRegistry.getInstrumentation().sendStatus(2, evidence)
            assertTrue("Native live heap grew by $growth bytes after warm-up", growth <= 262_144)
        }
    }

    @Test
    fun randomTerminalCircuitsAgreeWithCpu() {
        val args = InstrumentationRegistry.getArguments()
        org.junit.Assume.assumeTrue(args.getString("randomGpu") == "true")
        val cases = args.getString("randomCases")?.toInt() ?: 1000
        require(cases in 1..1000)
        val random = kotlin.random.Random(704921)
        val single = listOf(CircuitGate.H, CircuitGate.X, CircuitGate.Z, CircuitGate.S, CircuitGate.T)
        var worstError = 0.0
        repeat(cases) { index ->
            val wires = (0 until 14).shuffled(random).take(6)
            val steps = List(32 + index % 33) {
                val target = wires.random(random)
                if (random.nextInt(3) == 0) {
                    CircuitStep(CircuitGate.CX, target, control = wires.filter { it != target }.random(random))
                } else {
                    CircuitStep(single.random(random), target)
                }
            }
            val circuit = CircuitDocument("Random GPU case $index", 14,
                steps + wires.map { CircuitStep(CircuitGate.MEASURE, it) })
            val seed = index.toULong()
            val cpu = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = seed,
                includeState = true, stateSelection = StateSelection(listOf(wires.first())))
            val gpu = LocalSimulator.run(circuit, SimulatorBackend.STATE_VECTOR, 32, seed = seed)
            assertFalse(cpu.usedGpu)
            assertTrue("GPU dispatch for case $index", gpu.usedGpu)
            val expected = checkNotNull(cpu.exactProbabilities)
            val actual = checkNotNull(gpu.exactProbabilities)
            assertEquals("CPU probability mass for case $index", 1.0, expected.values.sum(), 1e-8)
            assertEquals("GPU probability mass for case $index", 1.0, actual.values.sum(), 1e-8)
            val distance = (expected.keys + actual.keys).sumOf { label ->
                kotlin.math.abs((expected[label] ?: 0.0) - (actual[label] ?: 0.0))
            } / 2
            assertTrue("Total variation distance $distance for case $index", distance <= 1e-5)
            worstError = maxOf(worstError, distance)
        }
        Log.i("QubiticaGpuDifferential", "cases=$cases circuit_seed=704921 worst_total_variation=$worstError")
    }
}
