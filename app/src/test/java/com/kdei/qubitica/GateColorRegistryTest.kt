package com.kdei.qubitica

import androidx.compose.ui.graphics.luminance
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class GateColorRegistryTest {
    @Test
    fun everyGateHasReadableTextOnItsFamilyBackground() {
        val palettes = CircuitGate.entries.map { it.id to GateColorRegistry.colors(it) } +
            SpecialGate.entries.map { it.id to GateColorRegistry.colors(it) }
        for ((id, colors) in palettes) {
            val contrast = (colors.background.luminance() + 0.05) / (colors.foreground.luminance() + 0.05)
            assertTrue("$id contrast was $contrast", contrast >= 4.5)
        }
    }

    @Test
    fun squareRootXAliasesUseIdenticalColors() {
        assertEquals(GateColorRegistry.colors(CircuitGate.SX), GateColorRegistry.colors(CircuitGate.SQRT_X))
        assertEquals(GateColorRegistry.colors(CircuitGate.SXDG), GateColorRegistry.colors(CircuitGate.SQRT_X_DG))
    }
}
