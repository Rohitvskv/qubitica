package com.kdei.qubitica

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import org.junit.Assert.assertTrue
import org.junit.Test

class WorkshopThemeContrastTest {
    @Test
    fun normalTextAndPrimaryActionsMeetContrastInBothThemes() {
        for (scheme in listOf(WorkshopColors, WorkshopDarkColors)) {
            for ((foreground, background) in listOf(
                scheme.onSurface to scheme.surface,
                scheme.onSurfaceVariant to scheme.surface,
                scheme.onBackground to scheme.background,
                scheme.onPrimary to scheme.primary,
                scheme.onPrimaryContainer to scheme.primaryContainer,
                scheme.error to scheme.surface
            )) {
                assertTrue("Text contrast below 4.5:1", contrast(foreground, background) >= 4.5f)
            }
        }
    }

    private fun contrast(first: Color, second: Color): Float {
        val a = first.luminance()
        val b = second.luminance()
        return (maxOf(a, b) + 0.05f) / (minOf(a, b) + 0.05f)
    }
}
