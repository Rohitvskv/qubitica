package com.kdei.qubitica

import android.util.AtomicFile
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID

data class SavedCircuit(val id: String, val document: CircuitDocument)

interface CircuitRepository {
    suspend fun list(): List<SavedCircuit>
    suspend fun save(id: String?, document: CircuitDocument): SavedCircuit
}

class LocalCircuitRepository(directory: File) : CircuitRepository {
    private val file = AtomicFile(File(directory, "circuits.json"))

    override suspend fun list(): List<SavedCircuit> = synchronized(lock) { read() }

    override suspend fun save(id: String?, document: CircuitDocument): SavedCircuit = synchronized(lock) {
        val circuits = read()
        val saved = SavedCircuit(id ?: UUID.randomUUID().toString(), document)
        val payload = JSONObject().put("version", 2).put("circuits", JSONArray().apply {
            circuits.filter { it.id != saved.id }.plus(saved).forEach { circuit ->
                put(CircuitJson.encode(circuit.document).put("id", circuit.id))
            }
        }).toString().toByteArray(Charsets.UTF_8)
        val stream = file.startWrite()
        try {
            stream.write(payload)
            file.finishWrite(stream)
        } catch (failure: Exception) {
            file.failWrite(stream)
            throw failure
        }
        saved
    }

    private fun read(): List<SavedCircuit> {
        val text = try {
            file.readFully().toString(Charsets.UTF_8)
        } catch (failure: java.io.FileNotFoundException) {
            if (file.baseFile.exists()) throw failure
            return emptyList()
        }
        val root = JSONObject(text)
        require(root.getInt("version") in 1..2) { "Unsupported circuit library version" }
        val circuits = root.getJSONArray("circuits")
        return List(circuits.length()) { index ->
            val item = circuits.getJSONObject(index)
            SavedCircuit(item.getString("id"), CircuitJson.decode(item))
        }
    }

    private companion object {
        val lock = Any()
    }
}
