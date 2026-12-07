package com.kdei.qubitica

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

internal val WorkshopColors = lightColorScheme(
    primary = Color(0xFF075A70), onPrimary = Color.White,
    primaryContainer = Color(0xFFD4EFF5), onPrimaryContainer = Color(0xFF124754),
    secondary = Color(0xFF435C74), onSecondary = Color.White,
    secondaryContainer = Color(0xFFDDEAF3), onSecondaryContainer = Color(0xFF243D53),
    tertiary = Color(0xFF166747), onTertiary = Color.White,
    background = Color(0xFFF4F7FA), onBackground = Color(0xFF172335),
    surface = Color.White, onSurface = Color(0xFF172335),
    surfaceVariant = Color(0xFFE7EEF5), onSurfaceVariant = Color(0xFF465970),
    surfaceContainerLowest = Color.White, surfaceContainerLow = Color(0xFFF7FAFC),
    surfaceContainer = Color(0xFFF0F5F9), surfaceContainerHigh = Color(0xFFE9F0F6),
    surfaceContainerHighest = Color(0xFFE1EBF2),
    outline = Color(0xFF63778B), outlineVariant = Color(0xFFCCD9E4),
    error = Color(0xFFB4232A), onError = Color.White,
    errorContainer = Color(0xFFFEE2E2), onErrorContainer = Color(0xFF881719)
)

internal val WorkshopDarkColors = darkColorScheme(
    primary = Color(0xFF79D8EB), onPrimary = Color(0xFF082934),
    primaryContainer = Color(0xFF164651), onPrimaryContainer = Color(0xFFC2F0F8),
    secondary = Color(0xFFAAC8E1), onSecondary = Color(0xFF183247),
    secondaryContainer = Color(0xFF263E56), onSecondaryContainer = Color(0xFFD8ECFF),
    tertiary = Color(0xFF7CD9AE), onTertiary = Color(0xFF103825),
    background = Color(0xFF0A1423), onBackground = Color(0xFFE5EDF6),
    surface = Color(0xFF111F31), onSurface = Color(0xFFE5EDF6),
    surfaceVariant = Color(0xFF24374B), onSurfaceVariant = Color(0xFFB3C5D6),
    surfaceContainerLowest = Color(0xFF0D1828), surfaceContainerLow = Color(0xFF142236),
    surfaceContainer = Color(0xFF17273B), surfaceContainerHigh = Color(0xFF203148),
    surfaceContainerHighest = Color(0xFF293B50),
    outline = Color(0xFF8398AE), outlineVariant = Color(0xFF394D62),
    error = Color(0xFFFFB0B3), onError = Color(0xFF610D16),
    errorContainer = Color(0xFF711D2A), onErrorContainer = Color(0xFFFFD9DC)
)

internal object ApplicationColors {
    val Primary @Composable get() = MaterialTheme.colorScheme.primary
    val Pressed @Composable get() = if (LocalWorkshopDark.current) Color(0xFFAAE9F5) else Color(0xFF08495A)
    val Text @Composable get() = MaterialTheme.colorScheme.onSurface
    val SecondaryText @Composable get() = MaterialTheme.colorScheme.onSurfaceVariant
    val Border @Composable get() = MaterialTheme.colorScheme.outlineVariant
    val Divider @Composable get() = MaterialTheme.colorScheme.outlineVariant
    val Disabled @Composable get() = MaterialTheme.colorScheme.surfaceContainerHighest
    val DisabledText @Composable get() = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.62f)
    val Warning @Composable get() = if (LocalWorkshopDark.current) Color(0xFFFFCE7A) else Color(0xFF835007)
    val Success @Composable get() = MaterialTheme.colorScheme.tertiary
}

internal object CircuitColors {
    val Canvas @Composable get() = MaterialTheme.colorScheme.surfaceContainerLowest
    val QuantumWire @Composable get() = MaterialTheme.colorScheme.outline
    val Grid @Composable get() = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)
}

internal object InteractionColors {
    val Focus @Composable get() = MaterialTheme.colorScheme.primary
}

internal object VisualizationColors {
    val Probability @Composable get() = MaterialTheme.colorScheme.primary
    val Labels @Composable get() = MaterialTheme.colorScheme.onSurfaceVariant
    val SphereSurface @Composable get() = MaterialTheme.colorScheme.primaryContainer
    val XAxis @Composable get() = MaterialTheme.colorScheme.error
    val YAxis @Composable get() = ApplicationColors.Success
    val ZAxis @Composable get() = if (LocalWorkshopDark.current) Color(0xFF8BC1FF) else Color(0xFF175EAE)
    val Vector @Composable get() = if (LocalWorkshopDark.current) Color(0xFFCEB8FD) else Color(0xFF633DB6)
    val SphereConnections @Composable get() = MaterialTheme.colorScheme.outline
}
