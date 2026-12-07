package com.kdei.qubitica

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class NativeAuditRegressionTest {
    @Test
    fun nativeTrotterRejectsThirdOrder() {
        // Public callers reject this input in Kotlin. Invoke the JNI description
        // entry point to exercise the independent C++ validation.
        val describe = LocalSimulator::class.java
            .getDeclaredMethod("describeNative", String::class.java, DoubleArray::class.java)
            .apply { isAccessible = true }
        val invalid = JSONObject(describe.invoke(LocalSimulator, "trotter", doubleArrayOf(0.7, 4.0, 3.0)) as String)
        assertEquals("Trotter order must be 1, 2, or 4", invalid.getString("error"))
        for (order in listOf(1.0, 2.0, 4.0)) {
            val valid = JSONObject(describe.invoke(LocalSimulator, "trotter", doubleArrayOf(0.7, 4.0, order)) as String)
            assertFalse(valid.has("error"))
        }
    }

    @Test
    fun terminalBackendsAccountForEveryShot() {
        val shots = 100_000
        val circuit = CircuitDocument.bellPair()
        val noise = SimulationNoise().with(NoiseChannel.READOUT_ZERO_TO_ONE, 0.02)
        for (backend in listOf(SimulatorBackend.STATE_VECTOR, SimulatorBackend.DENSITY_MATRIX)) {
            val result = LocalSimulator.run(circuit, backend, shots, noise, seed = 26uL)
            assertEquals(0, result.omittedShots)
            assertEquals(shots, result.outcomes.sumOf(Outcome::count))
        }
    }
}
