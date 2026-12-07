package com.kdei.qubitica

import android.content.Context
import android.util.AtomicFile
import org.json.JSONArray
import org.json.JSONObject

internal data class InterruptedSimulation(
    val circuit: CircuitDocument,
    val backend: SimulatorBackend,
    val acceleration: AccelerationMode,
    val preset: SimulationPreset,
    val shots: Int,
    val seed: ULong,
    val noise: SimulationNoise,
    val includeState: Boolean,
    val selection: StateSelection,
    val truncation: Double
)

internal class SimulationRecovery(context: Context) {
    private val file = AtomicFile(context.noBackupFilesDir.resolve("interrupted-simulation.json"))

    fun save(run: InterruptedSimulation) {
        val payload = JSONObject()
            .put("version", 1)
            .put("circuit", CircuitJson.encode(run.circuit))
            .put("engine", run.backend.name)
            .put("acceleration", run.acceleration.name)
            .put("preset", run.preset.name)
            .put("shots", run.shots)
            .put("seed", run.seed.toString())
            .put("noise", JSONObject().apply { NoiseChannel.entries.forEach { put(it.name, run.noise[it]) } })
            .put("includeState", run.includeState)
            .put("retained", JSONArray(run.selection.retained))
            .put("branch", run.selection.branch)
            .put("truncation", run.truncation)
            .toString().toByteArray(Charsets.UTF_8)
        val stream = file.startWrite()
        try {
            stream.write(payload)
            file.finishWrite(stream)
        } catch (failure: java.io.IOException) {
            file.failWrite(stream)
            throw failure
        }
    }

    fun read(): InterruptedSimulation? {
        val input = try {
            file.openRead()
        } catch (_: java.io.FileNotFoundException) {
            return null
        }
        val payload = input.bufferedReader(Charsets.UTF_8).use { JSONObject(it.readText()) }
        require(payload.getInt("version") == 1)
        val circuit = CircuitJson.decode(payload.getJSONObject("circuit"))
        val state = payload.getJSONArray("retained")
        require(state.length() <= 4)
        val retained = List(state.length()) { state.getInt(it) }
        require(retained.distinct().size == retained.size && retained.all { it in 0 until circuit.qubits })
        val branch = payload.getString("branch")
        require(branch.length <= CircuitDocument.MAX_STEPS && branch.all { it == '0' || it == '1' })
        val truncation = payload.getDouble("truncation").also { require(it >= 0 && it < 1) }
        val noise = payload.getJSONObject("noise")
        return InterruptedSimulation(circuit,
            SimulatorBackend.valueOf(payload.getString("engine")),
            AccelerationMode.valueOf(payload.getString("acceleration")),
            SimulationPreset.valueOf(payload.getString("preset")),
            payload.getInt("shots").also { require(it in 1..100_000) },
            payload.getString("seed").toULong(),
            NoiseChannel.entries.fold(SimulationNoise()) { settings, channel ->
                settings.with(channel, noise.getDouble(channel.name))
            },
            payload.getBoolean("includeState"), StateSelection(retained, branch), truncation)
    }

    fun clear() = file.delete()
}
