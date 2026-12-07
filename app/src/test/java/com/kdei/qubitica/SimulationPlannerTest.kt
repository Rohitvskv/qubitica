package com.kdei.qubitica

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SimulationPlannerTest {
    private val cpu = ExecutionTarget.CPU_STATE_VECTOR
    private val gpu = ExecutionTarget.GPU_STATE_VECTOR
    private val eligible = ExecutionTarget.entries.toSet()
    private val device = "physical-test"
    private val budget = 512L * 1024 * 1024
    private val workload = SimulationWorkload(14, 64, 8, 3, 32, false, false, false,
        setOf(CircuitGate.H, CircuitGate.CX))

    @Test
    fun gpuRequiresComparableCalibrationFromThisDevice() {
        val gpuSample = ExecutionMeasurement(device, gpu, workload, 100, 30)
        val cpuSample = ExecutionMeasurement(device, cpu, workload, 200, 30)
        fun rank(samples: List<ExecutionMeasurement>) =
            SimulationPlanner.rank(workload, device, budget, samples, eligible, true)
        assertFalse(rank(listOf(gpuSample)).any { it.target == gpu })
        assertFalse(rank(listOf(cpuSample, gpuSample.copy(device = "other"))).any { it.target == gpu })
        assertEquals(gpu, rank(listOf(cpuSample, gpuSample)).first().target)
    }

    @Test
    fun invalidGpuWorkloadsRespectManualEligibilityAndMemoryBudget() {
        val samples = listOf(ExecutionMeasurement(device, gpu, workload, 100, 30),
            ExecutionMeasurement(device, cpu, workload, 200, 30))
        for (request in listOf(workload.copy(dynamic = true), workload.copy(noisy = true),
            workload.copy(stateRequested = true), workload.copy(gateTypes = setOf(CircuitGate.TDG)))) {
            assertFalse(SimulationPlanner.rank(request, device, budget, samples, eligible, true)
                .any { it.target == gpu })
        }
        assertTrue(SimulationPlanner.rank(workload, device, 0, samples, eligible, true).isEmpty())
        assertTrue(SimulationPlanner.rank(workload, device, budget, samples, emptySet(), true).isEmpty())
    }

    @Test
    fun describesMeasurementsAndNonlocalEntanglement() {
        val circuit = CircuitDocument(qubits = 6, steps = listOf(
            CircuitStep(CircuitGate.CX, 5, control = 0),
            CircuitStep(CircuitGate.MEASURE, 0, measurementBit = 0),
            CircuitStep(CircuitGate.H, 3)
        ))
        val features = SimulationWorkload.describe(circuit, 32, SimulationNoise(), false)
        assertTrue(features.dynamic)
        assertEquals(2, features.cutLoad)
        assertEquals(1, features.multiWireGates)
    }

    @Test
    fun bracketsTheRequestedDepthWithComparableMeasurements() {
        val shallow = workload.copy(gates = 48)
        val deep = workload.copy(gates = 80)
        val samples = listOf(
            ExecutionMeasurement(device, cpu, shallow, 100, 30),
            ExecutionMeasurement(device, gpu, shallow, 120, 30),
            ExecutionMeasurement(device, cpu, deep, 400, 30),
            ExecutionMeasurement(device, gpu, deep, 200, 30)
        )
        val plan = SimulationPlanner.rank(workload, device, budget, samples, eligible, true)
        assertEquals(gpu, plan.first().target)
        assertEquals(160L, plan.first().predictedNanos)
        assertEquals(250L, plan.first { it.target == cpu }.predictedNanos)
    }
}
