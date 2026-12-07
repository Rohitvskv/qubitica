package com.kdei.qubitica

import org.json.JSONObject
import com.kdei.qubitica.BuildConfig

data class Outcome(val bits: String, val count: Int)
data class ComplexStateValue(val real: Double, val imaginary: Double) {
    val magnitude get() = kotlin.math.hypot(real, imaginary)
}

enum class QuantumStateKind { VECTOR, DENSITY }

data class QuantumStateData(
    val kind: QuantumStateKind, val qubits: Int, val values: List<ComplexStateValue>,
    val retained: List<Int> = emptyList(), val branch: String? = null, val branchProbability: Double? = null
)

data class StateSelection(val retained: List<Int> = emptyList(), val branch: String = "")

data class StabilizerDiagnostics(
    val tableauBytes: Long, val randomMeasurements: Long, val deterministicMeasurements: Long
)

data class SimulationResult(
    val seed: String,
    val shots: Int,
    val outcomes: List<Outcome>,
    val exactProbabilities: Map<String, Double>? = null,
    val state: QuantumStateData? = null,
    val stateUnavailable: String? = null,
    val classicalReadout: Boolean = false,
    val example: AlgorithmExample? = null,
    val elapsedMillis: Long = 0,
    val omittedOutcomes: Int = 0,
    val omittedShots: Int = 0,
    val peakBondDimension: Int? = null,
    val discardedWeight: Double? = null,
    val algorithmSummary: AlgorithmSummary? = null,
    val stabilizerDiagnostics: StabilizerDiagnostics? = null,
    val peakMpsBytes: Long? = null,
    val usedGpu: Boolean = false,
    val usedVulkan: Boolean = false,
    val gpuFallbackReason: String? = null,
    val estimatedBytes: Long? = null,
    val peakProcessKiB: Long? = null
)

internal data class SimulationTiming(
    val preparationNanos: Long,
    val shotsNanos: Long,
    val snapshotNanos: Long,
    val responseNanos: Long,
    val endToEndNanos: Long,
    val usedGpu: Boolean,
    val usedVulkan: Boolean
)

object LocalSimulator {
    init {
        System.loadLibrary("qubitica")
    }

    private external fun nativeVulkanStatus(): String

    fun vulkanStatus(): String = nativeVulkanStatus()

    fun run(
        document: CircuitDocument, backend: SimulatorBackend, shots: Int,
        noise: SimulationNoise = SimulationNoise(),
        seed: ULong? = null,
        includeState: Boolean = false, stateSelection: StateSelection = StateSelection(), cancellation: SimulationCancellation? = null,
        target: ExecutionTarget? = null, memoryBudgetBytes: Long = 0, mpsTruncation: Double = 0.0, cpuWorkers: Int = 4
    ): SimulationResult = execute(document, backend, shots, noise, seed, includeState, null,
        stateSelection = stateSelection, cancellation = cancellation,
        forceCpu = target == ExecutionTarget.CPU_STATE_VECTOR, preferVulkan = target == ExecutionTarget.VULKAN_STATE_VECTOR,
        explicitGles = target == ExecutionTarget.GPU_STATE_VECTOR, memoryBudgetBytes = memoryBudgetBytes, mpsTruncation = mpsTruncation, cpuWorkers = cpuWorkers)

    internal fun profile(
        document: CircuitDocument, backend: SimulatorBackend, shots: Int,
        noise: SimulationNoise, seed: ULong, includeState: Boolean, stateSelection: StateSelection,
        forceCpu: Boolean = false, preferVulkan: Boolean = false
    ): SimulationTiming {
        lateinit var timing: SimulationTiming
        execute(document, backend, shots, noise, seed, includeState, null, stateSelection = stateSelection, forceCpu = forceCpu, preferVulkan = preferVulkan, onTiming = { timing = it })
        return timing
    }

    fun runExample(
        example: AlgorithmExample, backend: SimulatorBackend, shots: Int,
        noise: SimulationNoise = SimulationNoise(), seed: ULong? = null, includeState: Boolean = false,
        parameters: List<Double> = example.defaults(), stateSelection: StateSelection = StateSelection(), cancellation: SimulationCancellation? = null,
        target: ExecutionTarget? = null, memoryBudgetBytes: Long = 0, mpsTruncation: Double = 0.0, cpuWorkers: Int = 4
    ): SimulationResult {
        validateExample(example, parameters)
        val run = execute(CircuitDocument(), backend, shots, noise, seed, includeState, example,
            exampleParameters = parameters, stateSelection = stateSelection, cancellation = cancellation,
            forceCpu = target == ExecutionTarget.CPU_STATE_VECTOR, preferVulkan = target == ExecutionTarget.VULKAN_STATE_VECTOR,
            explicitGles = target == ExecutionTarget.GPU_STATE_VECTOR, memoryBudgetBytes = memoryBudgetBytes, mpsTruncation = mpsTruncation, cpuWorkers = cpuWorkers)
        return run.copy(algorithmSummary = example.summarize(run, parameters))
    }

    fun buildExample(example: AlgorithmExample, parameters: List<Double> = example.defaults()): CircuitDocument {
        validateExample(example, parameters)
        val data = JSONObject(describeNative(example.id, parameters.toDoubleArray()))
        if (data.has("error")) throw IllegalArgumentException(data.getString("error"))
        val width = data.getInt("qubits")
        val classical = data.getInt("classicalBits")
        val steps = data.getJSONArray("steps")
        val operations = List(steps.length()) { index ->
            val item = steps.getJSONObject(index)
            val gate = CircuitGate.entries.first { it.id == item.getString("gate") }
            fun indices(key: String) = item.optJSONArray(key)?.let { array ->
                List(array.length()) { array.getInt(it) }
            }.orEmpty()
            val targets = indices("targets")
            val controls = indices("controls")
            val angles = item.optJSONArray("angles")?.let { array ->
                List(array.length()) { array.getDouble(it) }
            }.orEmpty()
            val axis = item.optJSONArray("axis")?.let { array ->
                List(array.length()) { entry ->
                    val pair = array.getJSONArray(entry)
                    ComplexStateValue(pair.getDouble(0), pair.getDouble(1))
                }
            }.orEmpty()
            CircuitStep(
                gate = gate, target = targets.first(), control = controls.firstOrNull(),
                angleRadians = angles.firstOrNull(),
                secondTarget = targets.getOrNull(1).takeIf { gate.usesSecondTarget },
                condition = if (item.has("conditionBit")) ClassicalCondition(
                    item.getInt("conditionBit"), item.getBoolean("conditionValue")) else null,
                secondControl = controls.getOrNull(1).takeIf { gate.usesSecondControl },
                additionalTargets = targets.drop(if (gate.usesSecondTarget) 2 else 1),
                additionalControls = controls.drop(if (gate.usesSecondControl) 2 else 1),
                additionalAngles = angles.drop(1),
                measurementBit = if (item.has("measurementBit"))
                    item.getInt("measurementBit").takeIf { it != targets.first() } else null,
                markedInputs = indices("markedInputs"), reflectionAxis = axis
            ).also { it.validate(width, classical) }
        }
        return CircuitDocument(example.title, width, operations, classical)
    }

    private fun validateExample(example: AlgorithmExample, parameters: List<Double>) {
        example.problem(parameters)?.let { throw IllegalArgumentException(it) }
    }

    fun check(document: CircuitDocument, backend: SimulatorBackend, shots: Int, noise: SimulationNoise) {
        execute(document, backend, shots, noise, null, false, null, validateOnly = true)
    }

    data class AutomaticResult(val planned: ExecutionTarget, val executed: ExecutionTarget, val result: SimulationResult)

    fun runAutomatic(
        context: android.content.Context, document: CircuitDocument, shots: Int,
        noise: SimulationNoise = SimulationNoise(), seed: ULong? = null,
        includeState: Boolean = false, stateSelection: StateSelection = StateSelection(),
        measurements: List<ExecutionMeasurement> = emptyList(), cancellation: SimulationCancellation? = null
    ): AutomaticResult {
        val (plan, bytes) = automaticPlan(context, document, shots, noise, includeState, measurements)
        val initial = plan.first().target
        for (candidate in plan) {
            val target = candidate.target
            try {
                val result = execute(document, target.backend, shots, noise, seed, includeState, null,
                    stateSelection = stateSelection, cancellation = cancellation,
                    forceCpu = target != ExecutionTarget.GPU_STATE_VECTOR,
                    preferVulkan = target == ExecutionTarget.VULKAN_STATE_VECTOR, memoryBudgetBytes = bytes)
                val executed = if ((target == ExecutionTarget.GPU_STATE_VECTOR && !result.usedGpu) ||
                    (target == ExecutionTarget.VULKAN_STATE_VECTOR && !result.usedVulkan))
                    ExecutionTarget.CPU_STATE_VECTOR else target
                return AutomaticResult(initial, executed, result)
            } catch (_: SimulationMemoryException) {
                // Only allocation failures may fall through to a smaller eligible backend.
            }
        }
        throw SimulationMemoryException()
    }

    fun checkAutomatic(
        context: android.content.Context, document: CircuitDocument, shots: Int,
        noise: SimulationNoise, includeState: Boolean
    ) {
        automaticPlan(context, document, shots, noise, includeState, emptyList())
    }

    private fun automaticPlan(
        context: android.content.Context, document: CircuitDocument, shots: Int,
        noise: SimulationNoise, includeState: Boolean, measurements: List<ExecutionMeasurement>
    ): Pair<List<PlannedExecution>, Long> {
        val memoryService = checkNotNull(context.getSystemService(android.app.ActivityManager::class.java))
        val memory = android.app.ActivityManager.MemoryInfo().also(memoryService::getMemoryInfo)
        val bytes = if (memory.lowMemory) 0 else (memory.availMem - memory.threshold).coerceAtLeast(0) / 4
        val workload = SimulationWorkload.describe(document, shots, noise, includeState)
        val eligible = ExecutionTarget.entries.filter { target ->
            workload.width <= target.backend.maxQubits &&
                workload.noiseChannels.all { it.supports(target.backend) } &&
                try {
                    check(document, target.backend, shots, noise)
                    true
                } catch (_: IllegalArgumentException) {
                    false
                }
        }.toSet()
        val plan = SimulationPlanner.rank(workload, calibrationDeviceId(), bytes, measurements, eligible,
            BuildConfig.NATIVE_GPU_ENABLED, vulkanAvailable = BuildConfig.NATIVE_VULKAN_ENABLED &&
                measurements.any { it.target == ExecutionTarget.VULKAN_STATE_VECTOR } &&
                vulkanStatus().startsWith("Vulkan compute available"))
        require(plan.isNotEmpty()) { "No compatible simulation backend fits the current memory budget." }
        return plan to bytes
    }

    fun calibrationDeviceId(): String =
        "${android.os.Build.FINGERPRINT}/${android.os.Build.SUPPORTED_ABIS.firstOrNull().orEmpty()}/${BuildConfig.NATIVE_GPU_ENABLED}/${BuildConfig.NATIVE_VULKAN_ENABLED}/${BuildConfig.NATIVE_VULKAN_FAST_PAIRS}"

    internal fun workshopQubitLimit(
        context: android.content.Context, backend: SimulatorBackend, shots: Int,
        target: ExecutionTarget
    ): Int {
        val budget = workshopMemoryBudget(context)
        if (budget == 0L) return backend.maxQubits
        val memoryTarget = if (backend == SimulatorBackend.STATE_VECTOR) target
            else ExecutionTarget.entries.first { it.backend == backend }
        val workload = SimulationWorkload(1, 0, 0, 0, shots, false, false, false)
        return (backend.maxQubits downTo 1).firstOrNull { width ->
            SimulationPlanner.estimateBytes(memoryTarget, workload.copy(width = width)) <= budget
        } ?: 0
    }

    internal fun recommendBackend(
        context: android.content.Context, document: CircuitDocument, shots: Int,
        noise: SimulationNoise, includeState: Boolean
    ): SimulatorBackend? = try {
        automaticPlan(context, document, shots, noise, includeState, emptyList()).first.first().target.backend
    } catch (_: IllegalArgumentException) {
        null
    }

    internal fun workshopMemoryBudget(context: android.content.Context): Long {
        val service = context.getSystemService(android.app.ActivityManager::class.java) ?: return 0
        val memory = android.app.ActivityManager.MemoryInfo().also(service::getMemoryInfo)
        if (memory.lowMemory) return 1
        return ((memory.availMem - memory.threshold) / 4).coerceAtLeast(1)
    }

    internal class SimulationMemoryException : IllegalStateException("Simulation memory allocation failed.")

    private fun execute(
        document: CircuitDocument, backend: SimulatorBackend, shots: Int,
        noise: SimulationNoise, seed: ULong?, includeState: Boolean, example: AlgorithmExample?, validateOnly: Boolean = false, exampleParameters: List<Double> = emptyList(), stateSelection: StateSelection = StateSelection(), cancellation: SimulationCancellation? = null,
        forceCpu: Boolean = false,
        preferVulkan: Boolean = false,
        explicitGles: Boolean = false,
        memoryBudgetBytes: Long = 0,
        mpsTruncation: Double = 0.0,
        cpuWorkers: Int = 4,
        onTiming: ((SimulationTiming) -> Unit)? = null
    ): SimulationResult {
        val started = if (onTiming != null) System.nanoTime() else 0L
        require(document.qubits in 1..backend.maxQubits) {
            "${backend.title} supports up to ${backend.maxQubits} qubits in the Android app."
        }
        val steps = document.steps
        val classical = document.classicalWidth
        require(classical in 0..CircuitDocument.MAX_CLASSICAL_BITS)
        steps.forEach { it.validate(document.qubits, classical) }
        fun invoke(handle: Long) = runNative(
            document.qubits, classical, backend.id, shots, seed?.toString(), noise.nativeProbabilities(),
            steps.map { it.gate.id }.toTypedArray(),
            steps.map { it.targets.toIntArray() }.toTypedArray(),
            steps.map { it.controls.toIntArray() }.toTypedArray(),
            steps.map { it.angles.toDoubleArray() }.toTypedArray(),
            steps.map { it.markedInputs.toIntArray() }.toTypedArray(),
            steps.map { step -> step.reflectionAxis.flatMap { listOf(it.real, it.imaginary) }.toDoubleArray() }.toTypedArray(),
            steps.map { if (it.gate == CircuitGate.MEASURE) it.recordedBit else -1 }.toIntArray(),
            steps.map { step ->
                step.condition?.let { 2 * it.bit + if (it.expected) 1 else 0 } ?: -1
            }.toIntArray(), includeState, example?.id, exampleParameters.toDoubleArray(), validateOnly, stateSelection.retained.toIntArray(), stateSelection.branch, handle, forceCpu, preferVulkan, explicitGles, memoryBudgetBytes, mpsTruncation, cpuWorkers
        )
        val response = JSONObject(if (cancellation == null) invoke(0L) else cancellation.useHandle(::invoke))
        if (response.optBoolean("allocationFailed")) throw SimulationMemoryException()
        if (response.optBoolean("cancelled")) throw SimulationCancelledException()
        if (response.has("error")) {
            throw IllegalArgumentException(response.getString("error"))
        }
        if (validateOnly) {
            check(response.getBoolean("valid"))
            return SimulationResult("", shots, emptyList())
        }
        val counts = response.getJSONObject("counts")
        val outcomes = counts.keys().asSequence().sorted().map { Outcome(it, counts.getInt(it)) }.toList()
        val exact = response.optJSONObject("probabilities")?.let { probabilities ->
            probabilities.keys().asSequence().associateWith { probabilities.getDouble(it) }
        }
        val state = response.optJSONObject("state")?.let { data ->
            val kind = if (data.getString("type") == "density") QuantumStateKind.DENSITY else QuantumStateKind.VECTOR
            val array = data.getJSONArray("values")
            val values = List(array.length()) { index ->
                val pair = array.getJSONArray(index)
                ComplexStateValue(pair.getDouble(0), pair.getDouble(1))
            }
            val retained = data.getJSONArray("retained")
            QuantumStateData(kind, data.getInt("width"), values,
                List(retained.length()) { retained.getInt(it) },
                if (data.has("branch")) data.getString("branch") else null,
                if (data.has("branchProbability")) data.getDouble("branchProbability") else null)
        }
        val unavailable = if (response.has("stateUnavailable")) response.getString("stateUnavailable") else null
        val result = SimulationResult(response.getString("seed"), shots, outcomes, exact, state, unavailable,
            response.getBoolean("classicalReadout"), example, response.getLong("elapsedMillis"),
            response.getInt("omittedOutcomes"), response.getInt("omittedShots"),
            if (response.has("peakBondDimension")) response.getInt("peakBondDimension") else null,
            if (response.has("discardedWeight")) response.getDouble("discardedWeight") else null,
            stabilizerDiagnostics = if (response.has("tableauBytes")) StabilizerDiagnostics(
                response.getLong("tableauBytes"), response.getLong("randomMeasurements"),
                response.getLong("deterministicMeasurements")) else null,
            peakMpsBytes = if (response.has("peakMpsBytes")) response.getLong("peakMpsBytes") else null,
            usedGpu = response.optBoolean("usedGpu"), usedVulkan = response.optBoolean("usedVulkan"),
            gpuFallbackReason = response.optString("gpuFallbackReason").takeIf { it.isNotBlank() },
            estimatedBytes = if (response.has("estimatedBytes")) response.getLong("estimatedBytes") else null,
            peakProcessKiB = response.optLong("peakProcessKiB").takeIf { it > 0 })
        if (onTiming != null) {
            val timing = response.getJSONObject("timing")
            onTiming(SimulationTiming(
                timing.getLong("preparation"), timing.getLong("shots"), timing.getLong("snapshot"),
                timing.getLong("response"), System.nanoTime() - started, result.usedGpu, result.usedVulkan
            ))
        }
        return result
    }

    fun runAnalysis(example: AlgorithmAnalysis, parameters: List<Double>, seed: ULong): String {
        require(parameters.size == example.parameters.size &&
            example.parameters.indices.all { example.parameters[it].valid(parameters[it]) }) {
            "Enter valid values for every algorithm parameter."
        }
        val result = JSONObject(runAnalysisNative(example.id, parameters.toDoubleArray(), seed.toLong()))
        if (result.has("error")) throw IllegalArgumentException(result.getString("error"))
        return result.getString("result")
    }

    private external fun runAnalysisNative(id: String, parameters: DoubleArray, seed: Long): String

    private external fun describeNative(example: String, parameters: DoubleArray): String

    private external fun runNative(
        qubits: Int, classicalBits: Int, backend: String, shots: Int, seed: String?, noise: DoubleArray, names: Array<String>,
        targets: Array<IntArray>, controls: Array<IntArray>, angles: Array<DoubleArray>,
        marks: Array<IntArray>, axes: Array<DoubleArray>, measurementBits: IntArray,
        conditions: IntArray, includeState: Boolean, example: String?, exampleParameters: DoubleArray, validateOnly: Boolean,
        retained: IntArray, branch: String, cancellation: Long, forceCpu: Boolean, preferVulkan: Boolean, explicitGles: Boolean, memoryBudgetBytes: Long, mpsTruncation: Double, cpuWorkers: Int
    ): String
}

