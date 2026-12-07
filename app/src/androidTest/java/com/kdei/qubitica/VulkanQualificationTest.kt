package com.kdei.qubitica

import android.util.Log
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assume.assumeTrue
import org.junit.Test

class VulkanQualificationTest {
    @Test
    fun automaticUsesMeasuredVulkanAndGlesTargets() {
        assumeTrue(BuildConfig.NATIVE_VULKAN_ENABLED && BuildConfig.NATIVE_GPU_ENABLED)
        assumeTrue(LocalSimulator.vulkanStatus().startsWith("Vulkan compute available"))
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val cpu = ExecutionTarget.CPU_STATE_VECTOR
        val gles = ExecutionTarget.GPU_STATE_VECTOR
        val vulkan = ExecutionTarget.VULKAN_STATE_VECTOR
        val activityManager = context.getSystemService(android.app.ActivityManager::class.java)
        val supportsGlesCompute = (activityManager?.deviceConfigurationInfo?.reqGlEsVersion ?: 0) >= 0x00030001
        val targets = if (supportsGlesCompute) listOf(cpu, gles, vulkan) else listOf(cpu, vulkan)
        val noise = SimulationNoise()
        fun circuit(layers: Int, offset: Int) = CircuitDocument(qubits = 14, steps = buildList {
            repeat(layers) { layer ->
                repeat(14) { wire ->
                    add(CircuitStep(CircuitGate.H, wire))
                    add(CircuitStep(CircuitGate.T, wire))
                }
                repeat(7) { wire ->
                    val target = (wire + layer + offset) % 14
                    add(CircuitStep(CircuitGate.CX, target, control = (target + 7) % 14))
                }
            }
        })
        fun measure(document: CircuitDocument): Map<ExecutionTarget, Long> {
            val samples = targets.associateWith { mutableListOf<Long>() }
            repeat(8) { round ->
                repeat(targets.size) { slot ->
                    val target = targets[(slot + round) % targets.size]
                    val timing = LocalSimulator.profile(document, SimulatorBackend.STATE_VECTOR, 32, noise,
                        37uL, false, StateSelection(), forceCpu = target == cpu, preferVulkan = target == vulkan)
                    assertEquals(target != cpu, timing.usedGpu)
                    assertEquals(target == vulkan, timing.usedVulkan)
                    if (round >= 2) samples.getValue(target).add(timing.endToEndNanos)
                }
            }
            return samples.mapValues { (_, values) ->
                val sorted = values.sorted()
                (sorted[2] + sorted[3]) / 2
            }
        }
        val calibration = listOf(circuit(2, 0), circuit(4, 0)).flatMap { training ->
            val workload = SimulationWorkload.describe(training, 32, noise, false)
            measure(training).map { (target, median) ->
                ExecutionMeasurement(LocalSimulator.calibrationDeviceId(), target, workload, median, 6)
            }
        }
        val heldOut = circuit(3, 2)
        val measured = measure(heldOut)
        val result = LocalSimulator.runAutomatic(context, heldOut, 32, seed = 37uL, measurements = calibration)
        assertEquals(result.planned, result.executed)
        val regret = measured.getValue(result.executed).toDouble() / measured.values.min()
        Log.i("QubiticaVulkanPlan", "calibration=$calibration heldOut=$measured chosen=${result.executed} regret=$regret")
    }
}
