package com.kdei.qubitica

import kotlin.math.abs
import kotlin.math.ln

enum class ExecutionTarget(val backend: SimulatorBackend) {
    CPU_STATE_VECTOR(SimulatorBackend.STATE_VECTOR),
    GPU_STATE_VECTOR(SimulatorBackend.STATE_VECTOR),
    VULKAN_STATE_VECTOR(SimulatorBackend.STATE_VECTOR),
    STABILIZER(SimulatorBackend.STABILIZER),
    DENSITY_MATRIX(SimulatorBackend.DENSITY_MATRIX),
    MPS(SimulatorBackend.MPS)
}

data class SimulationWorkload(
    val width: Int, val gates: Int, val multiWireGates: Int, val cutLoad: Int,
    val shots: Int, val noisy: Boolean, val dynamic: Boolean, val stateRequested: Boolean,
    val gateTypes: Set<CircuitGate> = emptySet(), val noiseChannels: Set<NoiseChannel> = emptySet()
) {
    companion object {
        fun describe(document: CircuitDocument, shots: Int, noise: SimulationNoise, stateRequested: Boolean): SimulationWorkload {
            require(document.qubits in 1..CircuitDocument.MAX_QUBITS)
            require(shots in 1..100_000)
            val steps = document.steps
            require(steps.size <= CircuitDocument.MAX_STEPS)
            var measured = false
            var dynamic = false
            val cutLoad = IntArray(document.qubits - 1)
            var multi = 0
            for (step in steps) {
                step.validate(document.qubits, document.classicalWidth)
                if (step.condition != null || step.gate == CircuitGate.RESET ||
                    (measured && step.gate != CircuitGate.MEASURE)) dynamic = true
                if (step.gate == CircuitGate.MEASURE) measured = true
                val wires = step.targets + step.controls
                if (wires.size > 1) {
                    multi++
                    // A gate across a cut can increase Schmidt rank by at most 4^min(left,right).
                    val first = wires.minOrNull()!!
                    val last = wires.maxOrNull()!!
                    for (cut in first until last) {
                        val left = wires.count { it <= cut }
                        cutLoad[cut] += 2 * minOf(left, wires.size - left)
                    }
                }
            }
            val bound = cutLoad.indices.maxOfOrNull { minOf(cutLoad[it], it + 1, document.qubits - it - 1) } ?: 0
            val channels = NoiseChannel.entries.filter { noise[it] != 0.0 }.toSet()
            return SimulationWorkload(document.qubits, steps.size, multi, bound, shots,
                channels.isNotEmpty(), dynamic, stateRequested, steps.map { it.gate }.toSet(), channels)
        }
    }
}

data class ExecutionMeasurement(
    val device: String,
    val target: ExecutionTarget,
    val workload: SimulationWorkload,
    val medianNanos: Long,
    val trials: Int
)

data class PlannedExecution(val target: ExecutionTarget, val estimatedBytes: Long, val predictedNanos: Long?)

object SimulationPlanner {
    private const val MIB = 1024L * 1024
    private val defaultOrder = listOf(ExecutionTarget.CPU_STATE_VECTOR, ExecutionTarget.STABILIZER,
        ExecutionTarget.DENSITY_MATRIX, ExecutionTarget.MPS)
    private val gpuGates = setOf(CircuitGate.I, CircuitGate.X, CircuitGate.H, CircuitGate.Z,
        CircuitGate.S, CircuitGate.T, CircuitGate.CX, CircuitGate.CZ, CircuitGate.SWAP, CircuitGate.MEASURE)

    fun estimateBytes(target: ExecutionTarget, workload: SimulationWorkload): Long {
        val width = workload.width
        require(width in 1..target.backend.maxQubits)
        require(workload.shots in 1..100_000)
        val workspace = when (target) {
            ExecutionTarget.CPU_STATE_VECTOR -> 4L * 16 * (1L shl width)
            ExecutionTarget.GPU_STATE_VECTOR, ExecutionTarget.VULKAN_STATE_VECTOR -> 4L * 16 * (1L shl width) + 2L * 8 * (1L shl width)
            ExecutionTarget.DENSITY_MATRIX -> 4L * 16 * (1L shl (2 * width))
            ExecutionTarget.STABILIZER -> 4L * (2L * width + 1) * ((2L * width + 63) / 64) * 8
            ExecutionTarget.MPS -> 96 * MIB + width * 2L * 64 * 64 * 16
        }
        return workspace + 24 * MIB + 128L * workload.shots
    }

    fun rank(
        workload: SimulationWorkload, device: String, availableBytes: Long,
        measurements: List<ExecutionMeasurement>, nativeEligible: Set<ExecutionTarget>,
        gpuAvailable: Boolean, allowApproximateMps: Boolean = false, vulkanAvailable: Boolean = false
    ): List<PlannedExecution> {
        require(availableBytes >= 0)
        val candidates = ExecutionTarget.entries.filter { target ->
            target in nativeEligible && workload.width <= target.backend.maxQubits &&
                (!workload.stateRequested || target == ExecutionTarget.CPU_STATE_VECTOR || target == ExecutionTarget.VULKAN_STATE_VECTOR || (workload.noisy && target == ExecutionTarget.DENSITY_MATRIX)) &&
                (target != ExecutionTarget.MPS || allowApproximateMps || (!workload.noisy && workload.cutLoad <= 6)) &&
                (target != ExecutionTarget.GPU_STATE_VECTOR ||
                    (gpuAvailable && workload.width in 14..20 && !workload.dynamic && !workload.noisy &&
                        workload.gates >= 32 && workload.gateTypes.all { it in gpuGates })) &&
                (target != ExecutionTarget.VULKAN_STATE_VECTOR ||
                    (vulkanAvailable && workload.width in 2..20 && !workload.dynamic && !workload.noisy)) &&
                estimateBytes(target, workload) <= availableBytes
        }
        val ranked = candidates.map { target ->
            val comparable = measurements.asSequence()
                .filter { it.device == device && it.target == target && it.trials >= 5 && it.medianNanos > 0 }
                .map { it to distance(workload, it.workload) }
                .filter { it.second.isFinite() }
                .sortedBy { it.second }
                .map { it.first }
                .toList()
            PlannedExecution(target, estimateBytes(target, workload), predict(workload, comparable))
        }
        val cpuPrediction = ranked.firstOrNull { it.target == ExecutionTarget.CPU_STATE_VECTOR }?.predictedNanos
        return ranked.filter { (it.target != ExecutionTarget.GPU_STATE_VECTOR && it.target != ExecutionTarget.VULKAN_STATE_VECTOR) ||
            (cpuPrediction != null && it.predictedNanos != null) }.sortedWith(compareBy<PlannedExecution> { it.predictedNanos ?: Long.MAX_VALUE }
            .thenBy { defaultOrder.indexOf(it.target) })
    }

    private fun predict(workload: SimulationWorkload, measurements: List<ExecutionMeasurement>): Long? {
        val matched = measurements.filter {
            it.workload.width == workload.width && it.workload.shots == workload.shots &&
                it.workload.cutLoad == workload.cutLoad
        }
        val sameDepth = matched.firstOrNull { it.workload.gates == workload.gates }
        if (sameDepth != null) return sameDepth.medianNanos
        val lower = matched.filter { it.workload.gates < workload.gates }.maxByOrNull { it.workload.gates }
        val upper = matched.filter { it.workload.gates > workload.gates }.minByOrNull { it.workload.gates }
        if (lower == null || upper == null) return measurements.firstOrNull()?.medianNanos
        val position = (workload.gates - lower.workload.gates).toDouble() /
            (upper.workload.gates - lower.workload.gates)
        return (lower.medianNanos + position * (upper.medianNanos - lower.medianNanos)).toLong()
    }

    private fun distance(a: SimulationWorkload, b: SimulationWorkload): Double {
        if (a.noisy != b.noisy || a.dynamic != b.dynamic || a.stateRequested != b.stateRequested ||
            a.noiseChannels != b.noiseChannels || a.gateTypes != b.gateTypes || abs(a.width - b.width) > 2) {
            return Double.POSITIVE_INFINITY
        }
        val shots = abs(ln(a.shots.toDouble() / b.shots))
        val depth = abs(ln((a.gates + 1.0) / (b.gates + 1.0)))
        if (shots > ln(4.0) || depth > ln(4.0)) return Double.POSITIVE_INFINITY
        return abs(a.width - b.width) * 2 + shots + depth +
            abs(a.multiWireGates - b.multiWireGates).toDouble() / maxOf(1, a.gates) +
            abs(a.cutLoad - b.cutLoad)
    }
}
