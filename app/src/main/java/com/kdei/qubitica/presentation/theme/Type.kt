package com.kdei.qubitica

import androidx.compose.material3.Typography
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

private val defaults = Typography()

internal val WorkshopTypography = defaults.copy(
    displaySmall = defaults.displaySmall.copy(fontWeight = FontWeight.SemiBold),
    headlineSmall = defaults.headlineSmall.copy(fontWeight = FontWeight.SemiBold),
    titleLarge = defaults.titleLarge.copy(fontWeight = FontWeight.SemiBold, lineHeight = 27.sp),
    titleMedium = defaults.titleMedium.copy(fontWeight = FontWeight.SemiBold),
    bodyMedium = defaults.bodyMedium.copy(lineHeight = 21.sp),
    labelMedium = defaults.labelMedium.copy(fontWeight = FontWeight.SemiBold),
    labelSmall = defaults.labelSmall.copy(letterSpacing = 0.2.sp)
)

internal object ScientificTypography {
    val Code = WorkshopTypography.bodyMedium.copy(fontFamily = FontFamily.Monospace)
    val Numeric = Code.copy(fontFeatureSettings = "tnum")
    val Wire = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 13.sp, fontWeight = FontWeight.Medium)
    val Gate = WorkshopTypography.bodyMedium.merge(Wire).copy(fontWeight = FontWeight.SemiBold)
}
