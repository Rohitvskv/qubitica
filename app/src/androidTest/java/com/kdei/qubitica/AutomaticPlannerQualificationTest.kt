package com.kdei.qubitica

import android.util.Log
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AutomaticPlannerQualificationTest {
    @Test
    fun heldOutCircuitsUseCompatibleMeasuredBackends() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val noise = SimulationNoise()
        val device = LocalSimulator.calibrationDeviceId()
        for (nonClifford in listOf(false, true)) {
            fun circuit(layers: Int, offset: Int) = CircuitDocument(qubits = 6, steps = buildList {
                repeat(layers) { layer ->
                    val control = (layer + offset) % 5
                    add(CircuitStep(CircuitGate.H, control))
                    add(CircuitStep(CircuitGate.CX, control + 1, control = control))
                    if (nonClifford) add(CircuitStep(CircuitGate.T, control + 1))
                }
            })
            val training = circuit(7, 0)
            val heldOut = circuit(9, 2)
            val candidates = ExecutionTarget.entries.filter {
                it != ExecutionTarget.GPU_STATE_VECTOR &&
                    runCatching { LocalSimulator.check(training, it.backend, 32, noise) }.isSuccess
            }
            fun timings(document: CircuitDocument, shots: Int): Map<ExecutionTarget, Long> {
                data class Sample(val target: ExecutionTarget, val nanos: Long)
                val samples = (0..7).flatMap { round ->
                    val order = if (round % 2 == 0) candidates else candidates.reversed()
                    order.mapNotNull { target ->
                        val timing = LocalSimulator.profile(document, target.backend, shots, noise,
                            183uL, false, StateSelection(), forceCpu = true)
                        if (round < 2) null else Sample(target, timing.endToEndNanos)
                    }
                }
                return samples.groupBy { it.target }.mapValues { (_, values) ->
                    val sorted = values.map { it.nanos }.sorted()
                    (sorted[2] + sorted[3]) / 2
                }
            }
            val trainingWorkload = SimulationWorkload.describe(training, 32, noise, false)
            val calibration = timings(training, 32).map { (target, median) ->
                ExecutionMeasurement(device, target, trainingWorkload, median, 6)
            }
            val heldOutTimes = timings(heldOut, 48)
            val auto = LocalSimulator.runAutomatic(context, heldOut, 48, seed = 183uL, measurements = calibration)
            assertTrue(auto.executed in candidates)
            assertEquals(auto.planned, auto.executed)
            val selected = heldOutTimes.getValue(auto.executed)
            val best = heldOutTimes.values.min()
            Log.i("QualificationPlanner", "nonClifford=$nonClifford calibration=$calibration heldOutNanos=$heldOutTimes selected=${auto.executed} regret=${selected.toDouble() / best}")
            val state = LocalSimulator.runAutomatic(context, heldOut, 1, seed = 183uL, includeState = true)
            assertEquals(ExecutionTarget.CPU_STATE_VECTOR, state.executed)
        }
    }

    @Test
    fun heldOutGpuUsesThisPhonesCpuAndGpuCalibration() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val device = LocalSimulator.calibrationDeviceId()
        val activityManager = context.getSystemService(android.app.ActivityManager::class.java)
        org.junit.Assume.assumeTrue(
            "This benchmark requires OpenGL ES 3.1 compute",
            BuildConfig.NATIVE_GPU_ENABLED && (activityManager?.deviceConfigurationInfo?.reqGlEsVersion ?: 0) >= 0x00030001
        )
        val noise = SimulationNoise()
        val width = 14
        fun circuit(layers: Int, offset: Int) = CircuitDocument(qubits = width, steps = buildList {
            repeat(layers) { layer ->
                for (wire in 0 until width) {
                    add(CircuitStep(CircuitGate.H, wire))
                    add(CircuitStep(CircuitGate.T, wire))
                }
                for (wire in 0 until width / 2) {
                    val target = (wire + offset + layer) % width
                    val control = (target + width / 2) % width
                    add(CircuitStep(CircuitGate.CX, target, control = control))
                }
            }
        })

        val training = listOf(circuit(2, 0), circuit(4, 0))
        val heldOut = circuit(3, 2)
        val cpu = ExecutionTarget.CPU_STATE_VECTOR
        val gpu = ExecutionTarget.GPU_STATE_VECTOR
        fun measure(document: CircuitDocument): Map<ExecutionTarget, Long> {
            val samples = mutableMapOf(cpu to mutableListOf<Long>(), gpu to mutableListOf())
            repeat(8) { round ->
                val order = if (round % 2 == 0) listOf(cpu, gpu) else listOf(gpu, cpu)
                for (target in order) {
                    val result = LocalSimulator.profile(document, SimulatorBackend.STATE_VECTOR, 32, noise,
                        183uL, false, StateSelection(), forceCpu = target == cpu)
                    assertEquals(target == gpu, result.usedGpu)
                    if (round >= 2) samples.getValue(target).add(result.endToEndNanos)
                }
            }
            return samples.mapValues { (_, values) ->
                val sorted = values.sorted()
                (sorted[2] + sorted[3]) / 2
            }
        }

        val calibrations = training.flatMap { document ->
            val workload = SimulationWorkload.describe(document, 32, noise, false)
            measure(document).map { (target, median) ->
                ExecutionMeasurement(device, target, workload, median, 6)
            }
        }
        val heldOutTimes = measure(heldOut)
        val auto = LocalSimulator.runAutomatic(context, heldOut, 32, seed = 183uL, measurements = calibrations)
        assertTrue(auto.executed in heldOutTimes.keys)
        assertEquals(auto.planned, auto.executed)
        val ratio = heldOutTimes.getValue(auto.executed).toDouble() / heldOutTimes.values.min()
        Log.i("QualificationPlanner", "gpuHeldOutWidth=$width training=$calibrations heldOutNanos=$heldOutTimes selected=${auto.executed} regret=$ratio")
    }
}
