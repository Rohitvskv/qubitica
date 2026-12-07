package com.kdei.qubitica

import kotlin.math.PI
import kotlin.math.sqrt
import org.junit.Assert.assertEquals
import org.junit.Test

class StateGeometryTest {
    private val zero = ComplexStateValue(0.0, 0.0)
    private val inv = 1.0 / sqrt(2.0)

    @Test
    fun bellStateOccupiesOppositePolesAndEachQubitIsMixed() {
        val bell = QuantumStateData(QuantumStateKind.VECTOR, 2,
            listOf(ComplexStateValue(inv, 0.0), zero, zero, ComplexStateValue(0.0, inv)))
        val points = basisPoints(bell)
        assertEquals(listOf("00", "11"), points.map { it.label })
        assertEquals(1.0, points[0].point.z, 1e-12)
        assertEquals(-1.0, points[1].point.z, 1e-12)
        assertEquals(0.5, points[1].probability, 1e-12)
        assertEquals(PI / 2, points[1].phase, 1e-12)
        assertEquals(Point3(0.0, 0.0, 0.0), blochPoint(bell, 0))
        assertEquals(Point3(0.0, 0.0, 0.0), blochPoint(bell, 1))
    }

    @Test
    fun positiveYHasSameBlochVectorInBothRepresentations() {
        val pure = QuantumStateData(QuantumStateKind.VECTOR, 1,
            listOf(ComplexStateValue(inv, 0.0), ComplexStateValue(0.0, inv)))
        val density = QuantumStateData(QuantumStateKind.DENSITY, 1,
            listOf(ComplexStateValue(.5, 0.0), ComplexStateValue(0.0, -.5),
                ComplexStateValue(0.0, .5), ComplexStateValue(.5, 0.0)), retained = listOf(7))
        for (state in listOf(pure, density)) {
            val vector = blochPoint(state, 0)
            assertEquals(0.0, vector.x, 1e-12)
            assertEquals(1.0, vector.y, 1e-12)
            assertEquals(0.0, vector.z, 1e-12)
        }
        assertEquals(3 * PI / 2, coherences(density).single().phase, 1e-12)
    }

    @Test
    fun basisOrderingAndGlobalPhaseAreConsistent() {
        val vector = QuantumStateData(QuantumStateKind.VECTOR, 2,
            listOf(zero, ComplexStateValue(0.0, 1.0), zero, zero))
        assertEquals("01", basisPoints(vector).single().label)
        assertEquals(0.0, basisPoints(vector).single().phase, 1e-12)
        assertEquals(-1.0, blochPoint(vector, 0).z, 1e-12)
        assertEquals(1.0, blochPoint(vector, 1).z, 1e-12)
    }
}
