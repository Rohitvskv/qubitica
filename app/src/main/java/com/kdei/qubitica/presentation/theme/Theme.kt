package com.kdei.qubitica

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.unit.dp

internal enum class WorkshopAppearance(val label: String) {
    SYSTEM("System"), LIGHT("Light"), DARK("Dark")
}

internal val LocalWorkshopDark = staticCompositionLocalOf { false }

@Composable
internal fun WorkshopTheme(
    dark: Boolean = isSystemInDarkTheme(),
    content: @Composable () -> Unit
) {
    CompositionLocalProvider(LocalWorkshopDark provides dark) {
        MaterialTheme(
            colorScheme = if (dark) WorkshopDarkColors else WorkshopColors,
            typography = WorkshopTypography,
            shapes = WorkshopShapes,
            content = content
        )
    }
}

internal object ComponentDimensions {
    val Panel = RoundedCornerShape(12.dp)
    val Control = RoundedCornerShape(8.dp)
    val Gate = RoundedCornerShape(6.dp)
    val GateSize = 38.dp
    val Border = 1.dp
    val ActiveBorder = 2.dp
    val ControlDot = 8.dp
}

internal val WorkshopShapes = Shapes(
    extraSmall = ComponentDimensions.Control,
    small = ComponentDimensions.Control,
    medium = ComponentDimensions.Panel,
    large = ComponentDimensions.Panel,
    extraLarge = ComponentDimensions.Panel
)
