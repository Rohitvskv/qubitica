package com.kdei.qubitica

import android.os.Build
import android.os.Debug
import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class SimulatorProfilingTest {
    @Test
    fun profileEndToEndSimulation() {
        Log.i(TAG, "device=${Build.MODEL} abi=${Build.SUPPORTED_ABIS.joinToString()} api=${Build.VERSION.SDK_INT}")
        val cases = listOf(
            ProfileCase(SimulatorBackend.STATE_VECTOR, 14, true),
            ProfileCase(SimulatorBackend.DENSITY_MATRIX, 7, true),
            ProfileCase(SimulatorBackend.MPS, 14, false)
        )
        for ((backend, width, snapshot) in cases) {
            val steps = buildList {
                add(CircuitStep(CircuitGate.H, 0))
                for (wire in 1 until width) add(CircuitStep(CircuitGate.CX, wire, control = wire - 1))
                repeat(3) {
                    for (wire in 0 until width) add(CircuitStep(CircuitGate.S, wire))
                }
            }
            val noise = if (backend == SimulatorBackend.DENSITY_MATRIX) {
                SimulationNoise().with(NoiseChannel.DEPOLARIZING, 0.002)
            } else SimulationNoise()
            val document = CircuitDocument("Performance fixture", width, steps)
            val selection = if (snapshot) StateSelection(listOf(0, width - 1)) else StateSelection()
            repeat(6) { trial ->
                val beforePss = Debug.getPss()
                val timing = LocalSimulator.profile(document, backend, 32, noise, 26uL, snapshot, selection)
                val afterPss = Debug.getPss()
                assertTrue(timing.shotsNanos > 0)
                assertTrue(timing.endToEndNanos >= timing.shotsNanos + timing.snapshotNanos)
                assertTrue(if (snapshot) timing.snapshotNanos > 0 else timing.snapshotNanos == 0L)
                if (trial > 0) Log.i(TAG, "${backend.id} width=$width trial=$trial shots=32 " +
                    "preparation_ns=${timing.preparationNanos} shots_ns=${timing.shotsNanos} " +
                    "snapshot_ns=${timing.snapshotNanos} response_ns=${timing.responseNanos} " +
                    "end_to_end_ns=${timing.endToEndNanos} pss_before_kib=$beforePss pss_after_kib=$afterPss")
            }
        }
    }

    @Test
    fun profilePhysicalArm64GpuAndCpu() {
        val args = InstrumentationRegistry.getArguments()
        assumeTrue(args.getString("profileGpu") == "true")
        assertEquals("arm64-v8a", Build.SUPPORTED_ABIS.first())
        for (width in listOf(14, 18, 20)) {
            val circuit = gpuProfileCircuit(width)
            repeat(6) { trial ->
                val order = if (trial % 2 == 0) listOf(true, false) else listOf(false, true)
                for (cpu in order) {
                    val timing = LocalSimulator.profile(circuit, SimulatorBackend.STATE_VECTOR, 32,
                        SimulationNoise(), 26uL, false, StateSelection(), forceCpu = cpu)
                    assertEquals("Expected GPU dispatch on the accelerated trial", !cpu, timing.usedGpu)
                    if (trial > 0) Log.i(TAG, "device=${Build.MODEL} width=$width trial=$trial " +
                        "gpu=${timing.usedGpu} shots_ns=${timing.shotsNanos} end_to_end_ns=${timing.endToEndNanos}")
                }
            }
        }
    }

    @Test
    fun profileShotScaling() {
        val args = InstrumentationRegistry.getArguments()
        assumeTrue(args.getString("profileShots") == "true")
        val width = args.getString("width")?.toInt() ?: 14
        val trials = args.getString("trials")?.toInt() ?: 30
        require(width in 14..20 && trials in 1..50)
        val counts = args.getString("shotCounts")?.split(",")?.map(String::toInt)
            ?: listOf(1, 32, 128, 1024, 4096, 16384, 65536)
        require(counts.isNotEmpty() && counts.distinct() == counts && counts.all { it in 1..100_000 })
        val circuit = gpuProfileCircuit(width)
        repeat(trials + 5) { trial ->
            for (shots in counts.drop(trial % counts.size) + counts.take(trial % counts.size)) {
                val order = if (trial % 2 == 0) listOf(true, false) else listOf(false, true)
                for (cpu in order) {
                    val timing = LocalSimulator.profile(circuit, SimulatorBackend.STATE_VECTOR, shots,
                        SimulationNoise(), 26uL, false, StateSelection(), forceCpu = cpu)
                    assertEquals("Expected GPU dispatch on the accelerated trial", !cpu, timing.usedGpu)
                    if (trial >= 5) Log.i("QubiticaShotScaling",
                        "width=$width shots=$shots trial=${trial - 4} gpu=${timing.usedGpu} " +
                            "shots_ns=${timing.shotsNanos} response_ns=${timing.responseNanos} end_to_end_ns=${timing.endToEndNanos}")
                }
            }
        }
    }

    private fun gpuProfileCircuit(width: Int) = CircuitDocument("GPU profile", width, buildList {
        repeat(4) { layer ->
            for (wire in 0 until width) {
                add(CircuitStep(CircuitGate.H, wire))
                add(CircuitStep(CircuitGate.T, wire))
            }
            for (wire in 1 until width step 2) {
                add(CircuitStep(CircuitGate.CX, (wire + layer) % width,
                    control = (wire + layer - 1) % width))
            }
        }
    })

    private data class ProfileCase(val backend: SimulatorBackend, val width: Int, val snapshot: Boolean)

    private companion object {
        const val TAG = "QubiticaProfile"
    }
}
