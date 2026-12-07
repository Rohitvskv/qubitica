package com.kdei.qubitica

import org.json.JSONArray
import org.json.JSONObject
import org.json.JSONTokener
import java.io.ByteArrayOutputStream
import java.io.InputStream

internal object CircuitJson {
    fun encode(document: CircuitDocument): JSONObject = JSONObject()
        .put("title", document.title)
        .put("qubits", document.qubits).put("classicalBits", document.classicalBits)
        .put("steps", JSONArray().apply {
            document.steps.forEach { step ->
                put(JSONObject().put("gate", step.gate.id).put("target", step.target)
                    .put("secondTarget", step.secondTarget).put("control", step.control)
                    .put("angleRadians", step.angleRadians).put("secondControl", step.secondControl)
                    .put("measurementBit", step.measurementBit)
                    .put("additionalTargets", JSONArray(step.additionalTargets))
                    .put("additionalControls", JSONArray(step.additionalControls))
                    .put("additionalAngles", JSONArray(step.additionalAngles))
                    .put("markedInputs", JSONArray(step.markedInputs))
                    .put("reflectionAxis", JSONArray(step.reflectionAxis.map {
                        JSONArray(listOf(it.real, it.imaginary))
                    }))
                    .put("condition", step.condition?.let {
                        JSONObject().put("bit", it.bit).put("expected", it.expected)
                    }))
            }
        })

    fun decode(item: JSONObject): CircuitDocument {
        val width = item.integer("qubits")
        val classical = if (item.isNull("classicalBits")) null else item.integer("classicalBits")
        require(classical == null || classical in 0..CircuitDocument.MAX_CLASSICAL_BITS)
        val source = item.getJSONArray("steps")
        require(width in 1..CircuitDocument.MAX_QUBITS && source.length() <= CircuitDocument.MAX_STEPS)
        val steps = List(source.length()) { position ->
            val step = source.getJSONObject(position)
            val gate = CircuitGate.entries.first { it.id == step.get("gate") }
            fun optionalInt(key: String) = if (step.isNull(key)) null else step.integer(key)
            fun wireList(key: String) = step.optJSONArray(key)?.let { array ->
                require(array.length() <= CircuitDocument.MAX_QUBITS)
                List(array.length()) { index -> exactInt(array.get(index)) }
            }.orEmpty()
            val angle = if (step.isNull("angleRadians")) null else (step.get("angleRadians") as Number).toDouble()
            val condition = if (step.isNull("condition")) null else {
                val data = step.getJSONObject("condition")
                ClassicalCondition(data.integer("bit"), data.get("expected") as Boolean)
            }
            val extraAngles = step.optJSONArray("additionalAngles")?.let { array ->
                require(array.length() <= gate.extraAngleCount)
                List(array.length()) { index -> (array.get(index) as Number).toDouble() }
            }.orEmpty()
            CircuitStep(
                gate, step.integer("target"), optionalInt("control"), angle, optionalInt("secondTarget"),
                condition, optionalInt("secondControl"), wireList("additionalTargets"),
                wireList("additionalControls"), extraAngles, optionalInt("measurementBit"),
                step.optJSONArray("markedInputs")?.let { values ->
                    require(values.length() <= 4096)
                    List(values.length()) { exactInt(values.get(it)) }
                }.orEmpty(),
                step.optJSONArray("reflectionAxis")?.let { values ->
                    require(values.length() <= 256)
                    List(values.length()) { index ->
                        val pair = values.getJSONArray(index)
                        require(pair.length() == 2)
                        ComplexStateValue((pair.get(0) as Number).toDouble(), (pair.get(1) as Number).toDouble())
                    }
                }.orEmpty()
            ).also { it.validate(width, classical ?: width) }
        }
        return CircuitDocument(item.get("title") as String, width, steps, classical)
    }

    private fun JSONObject.integer(key: String) = exactInt(get(key))

    private fun exactInt(raw: Any): Int {
        val value = raw as Number
        val integer = value.toInt()
        require(value.toDouble() == integer.toDouble())
        return integer
    }
}

object PortableCircuitFile {
    private const val FORMAT = "qubitica-circuit"
    private const val VERSION = 2
    private const val MAX_BYTES = 2 * 1024 * 1024

    fun encode(document: CircuitDocument): ByteArray {
        val encoded = JSONObject().put("format", FORMAT).put("version", VERSION)
            .put("circuit", CircuitJson.encode(document)).toString(2).toByteArray(Charsets.UTF_8)
        require(encoded.size <= MAX_BYTES) { "Circuit file is too large." }
        return encoded
    }

    fun read(input: InputStream): CircuitDocument {
        val bytes = ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        while (true) {
            val count = input.read(buffer)
            if (count < 0) break
            require(bytes.size() + count <= MAX_BYTES) { "Circuit file is too large." }
            bytes.write(buffer, 0, count)
        }
        val parser = JSONTokener(bytes.toByteArray().toString(Charsets.UTF_8))
        val root = parser.nextValue() as JSONObject
        require(parser.nextClean() == '\u0000' && root.get("format") == FORMAT && root.get("version") in setOf(1, VERSION)) {
            "Unsupported Qubitica circuit file."
        }
        return CircuitJson.decode(root.getJSONObject("circuit"))
    }
}
