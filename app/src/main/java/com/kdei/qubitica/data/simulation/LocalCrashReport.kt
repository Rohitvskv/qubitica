package com.kdei.qubitica

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.os.Build
import org.json.JSONArray
import org.json.JSONObject
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

internal object LocalCrashReport {
    private val vulkanDriver by lazy { LocalSimulator.vulkanStatus() }
    fun setSimulationContext(context: Context, backend: SimulatorBackend?, target: ExecutionTarget?) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return
        val manager = context.getSystemService(ActivityManager::class.java) ?: return
        try {
            val state = if (backend == null || target == null) null else {
                val driver = if (target == ExecutionTarget.VULKAN_STATE_VECTOR)
                    vulkanDriver else Build.FINGERPRINT
                "${backend.id}|$target|$driver".toByteArray(Charsets.UTF_8).take(128).toByteArray()
            }
            manager.setProcessStateSummary(state)
        } catch (_: RuntimeException) {
            // Android may throttle diagnostic updates. Simulation remains available.
        }
    }

    @androidx.annotation.RequiresApi(30)
    fun write(context: Context, output: OutputStream) {
        check(Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
        val manager = checkNotNull(context.getSystemService(ActivityManager::class.java))
        val exits = manager.getHistoricalProcessExitReasons(context.packageName, 0, 20)
            .filter {
                it.reason == ApplicationExitInfo.REASON_CRASH ||
                    it.reason == ApplicationExitInfo.REASON_CRASH_NATIVE ||
                    it.reason == ApplicationExitInfo.REASON_ANR
            }.take(5)
        ZipOutputStream(output).use { zip ->
            val records = JSONArray()
            for ((index, exit) in exits.withIndex()) {
                val native = exit.reason == ApplicationExitInfo.REASON_CRASH_NATIVE
                val record = JSONObject().put("timestamp", exit.timestamp)
                    .put("reason", when (exit.reason) {
                        ApplicationExitInfo.REASON_CRASH_NATIVE -> "native_crash"
                        ApplicationExitInfo.REASON_ANR -> "anr"
                        else -> "android_crash"
                    }).put("status", exit.status)
                exit.processStateSummary?.decodeToString()?.split("|", limit = 3)?.let { state ->
                    if (state.size == 3) record.put("simulationEngine", state[0])
                        .put("requestedExecutionTarget", state[1]).put("driverOrBuild", state[2])
                }
                val trace = try {
                    exit.traceInputStream
                } catch (_: java.io.IOException) {
                    null
                }
                trace?.use {
                    val name = "trace-" + (index + 1) + if (native) ".pb" else ".txt"
                    zip.putNextEntry(ZipEntry(name))
                    val buffer = ByteArray(8192)
                    var remaining = 4 * 1024 * 1024
                    while (remaining > 0) {
                        val read = it.read(buffer, 0, minOf(buffer.size, remaining))
                        if (read <= 0) break
                        zip.write(buffer, 0, read)
                        remaining -= read
                    }
                    zip.closeEntry()
                    record.put("trace", name).put("sizeLimitReached", remaining == 0)
                }
                records.put(record)
            }
            val manifest = JSONObject().put("package", context.packageName)
                .put("version", BuildConfig.VERSION_NAME)
                .put("androidApi", Build.VERSION.SDK_INT)
                .put("processExits", records)
            zip.putNextEntry(ZipEntry("report.json"))
            zip.write(manifest.toString(2).toByteArray(Charsets.UTF_8))
            zip.closeEntry()
        }
    }
}
