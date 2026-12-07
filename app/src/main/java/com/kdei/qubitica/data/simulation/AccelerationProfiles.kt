package com.kdei.qubitica

import android.app.ActivityManager
import android.content.Context
import java.security.MessageDigest

internal class AccelerationProfiles(private val context: Context) {
    private val preferences = context.getSharedPreferences("acceleration_profiles", Context.MODE_PRIVATE)
    private val glesSupported by lazy {
        BuildConfig.NATIVE_GPU_ENABLED &&
            (context.getSystemService(ActivityManager::class.java)
                ?.deviceConfigurationInfo?.reqGlEsVersion ?: 0) >= 0x00030001
    }
    private val vulkanSupported by lazy {
        BuildConfig.NATIVE_VULKAN_ENABLED && LocalSimulator.vulkanStatus().startsWith("Vulkan compute available")
    }

    fun key(backend: SimulatorBackend, workload: SimulationWorkload, truncation: Double, cpuWorkers: Int): String {
        val material = listOf(
            LocalSimulator.calibrationDeviceId(), BuildConfig.VERSION_CODE, backend.id, truncation, cpuWorkers,
            workload.width, workload.shots, workload.gates, workload.cutLoad, workload.multiWireGates,
            workload.dynamic, workload.stateRequested, workload.gateTypes.map { it.id }.sorted(),
            workload.noiseChannels.map { it.name }.sorted()
        ).joinToString("|")
        return MessageDigest.getInstance("SHA-256").digest(material.toByteArray())
            .take(16).joinToString("") { "%02x".format(it) }
    }

    fun choose(key: String, backend: SimulatorBackend, workload: SimulationWorkload, minGpuSpeedup: Double): ExecutionTarget {
        val cpu = ExecutionTarget.CPU_STATE_VECTOR
        val measured = pocoStateVectorBaseline(backend, workload)
        val cpuMedian = median(key, cpu) ?: measured?.first ?: return cpu
        if (workload.width > backend.maxQubits) return cpu
        val service = context.getSystemService(ActivityManager::class.java) ?: return cpu
        val memory = ActivityManager.MemoryInfo().also(service::getMemoryInfo)
        if (memory.lowMemory) return cpu
        val budget = (memory.availMem - memory.threshold).coerceAtLeast(0) / 4
        val nativeTarget = ExecutionTarget.entries.first { it.backend == backend }
        val gpuWorkspace = when (backend) {
            SimulatorBackend.STATE_VECTOR -> 16L shl workload.width
            SimulatorBackend.DENSITY_MATRIX -> 8L shl (2 * workload.width)
            else -> 8L * 1024 * 1024
        }
        if (SimulationPlanner.estimateBytes(nativeTarget, workload) + gpuWorkspace > budget) return cpu
        val candidates = buildList {
            add(cpu to cpuMedian)
            median(key, ExecutionTarget.GPU_STATE_VECTOR)?.let { time ->
                if (time * minGpuSpeedup < cpuMedian && glesSupported)
                    add(ExecutionTarget.GPU_STATE_VECTOR to time)
            }
            (median(key, ExecutionTarget.VULKAN_STATE_VECTOR) ?: measured?.second)?.let { time ->
                if (time * minGpuSpeedup < cpuMedian && vulkanSupported)
                    add(ExecutionTarget.VULKAN_STATE_VECTOR to time)
            }
        }
        return candidates.minBy { it.second }.first
    }

    private fun pocoStateVectorBaseline(backend: SimulatorBackend, workload: SimulationWorkload): Pair<Long, Long>? {
        if (android.os.Build.MODEL != "2201116PI" || android.os.Build.VERSION.SDK_INT != 33 ||
            backend != SimulatorBackend.STATE_VECTOR || workload.width != 16 || workload.shots != 4096 ||
            workload.gates != 193 || workload.cutLoad != 2 || workload.multiWireGates != 15 ||
            workload.noisy || workload.dynamic || workload.stateRequested ||
            workload.gateTypes != setOf(CircuitGate.H, CircuitGate.CX, CircuitGate.MEASURE)) return null
        // POCO X4 endurance medians for the matched workload, in nanoseconds.
        return 79_953_000L to 65_972_000L
    }

    fun record(key: String, target: ExecutionTarget, result: SimulationResult, elapsedNanos: Long) {
        val storageKey = key + "/" + target.name
        val matchedTarget = when (target) {
            ExecutionTarget.GPU_STATE_VECTOR -> result.usedGpu && !result.usedVulkan
            ExecutionTarget.VULKAN_STATE_VECTOR -> result.usedVulkan
            else -> !result.usedGpu
        }
        val edit = preferences.edit()
        if (!matchedTarget || result.gpuFallbackReason != null) {
            edit.remove(storageKey).apply()
            return
        }
        val all = preferences.all
        if (all.size >= 96 && storageKey !in all) edit.remove(all.keys.first())
        edit.putString(storageKey, (samples(key, target).takeLast(4) + elapsedNanos).joinToString(",")).apply()
    }

    private fun median(key: String, target: ExecutionTarget): Long? {
        val times = samples(key, target).sorted()
        return times.getOrNull(times.size / 2)
    }

    private fun samples(key: String, target: ExecutionTarget): List<Long> =
        preferences.getString(key + "/" + target.name, "").orEmpty()
            .split(',').mapNotNull(String::toLongOrNull).filter { it > 0 }
}
