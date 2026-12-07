package com.kdei.qubitica

import kotlin.math.atan2
import kotlin.math.PI
import kotlin.math.sqrt

internal data class Point3(val x: Double, val y: Double, val z: Double)
internal data class BasisPoint(val label: String, val probability: Double, val phase: Double, val point: Point3)
internal data class Coherence(val row: Int, val column: Int, val magnitude: Double, val phase: Double)

internal fun basisPoints(state: QuantumStateData): List<BasisPoint> {
    val width = state.qubits
    val counts = IntArray(width + 1)
    val ranks = IntArray(width + 1)
    state.values.indices.forEach { counts[Integer.bitCount(it)]++ }
    val reference = state.values.indices.maxByOrNull { state.values[it].magnitude } ?: return emptyList()
    val origin = state.values[reference].let { atan2(it.imaginary, it.real) }
    return state.values.mapIndexedNotNull { index, amplitude ->
        val weight = Integer.bitCount(index)
        val angle = 2 * PI * ranks[weight]++ / counts[weight]
        val z = 1.0 - 2.0 * weight / width
        val radius = sqrt((1 - z * z).coerceAtLeast(0.0))
        if (amplitude.magnitude <= 1e-12) null else BasisPoint(
            index.toString(2).padStart(width, '0'), amplitude.magnitude * amplitude.magnitude,
            wrapPhase(atan2(amplitude.imaginary, amplitude.real) - origin),
            Point3(radius * kotlin.math.cos(angle), radius * kotlin.math.sin(angle), z)
        )
    }
}

internal fun coherences(state: QuantumStateData): List<Coherence> {
    val width = 1 shl state.qubits
    return buildList {
        for (row in 0 until width) for (column in row + 1 until width) {
            val value = state.values[row * width + column]
            if (value.magnitude > 1e-12) {
                add(Coherence(row, column, value.magnitude, wrapPhase(atan2(value.imaginary, value.real))))
            }
        }
    }
}

internal fun blochPoint(state: QuantumStateData, wire: Int): Point3 {
    val size = 1 shl state.qubits
    val mask = 1 shl wire
    var x = 0.0
    var y = 0.0
    var z = 0.0
    for (zero in 0 until size) {
        if ((zero and mask) != 0) continue
        val one = zero or mask
        if (state.kind == QuantumStateKind.VECTOR) {
            val a = state.values[zero]
            val b = state.values[one]
            x += a.real * b.real + a.imaginary * b.imaginary
            y += a.real * b.imaginary - a.imaginary * b.real
            z += a.magnitude * a.magnitude - b.magnitude * b.magnitude
        } else {
            val entry = state.values[zero * size + one]
            x += entry.real
            y -= entry.imaginary
            z += state.values[zero * size + zero].real - state.values[one * size + one].real
        }
    }
    return Point3(2 * x, 2 * y, z)
}

private fun wrapPhase(angle: Double): Double = ((angle % (2 * PI)) + 2 * PI) % (2 * PI)

