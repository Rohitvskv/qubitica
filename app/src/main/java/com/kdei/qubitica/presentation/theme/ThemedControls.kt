package com.kdei.qubitica

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.hoverable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.interaction.collectIsHoveredAsState
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.selection.selectable
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

@Composable
internal fun WorkshopButton(onClick: () -> Unit, enabled: Boolean = true, modifier: Modifier = Modifier, content: @Composable RowScope.() -> Unit) {
    val interactions = remember { MutableInteractionSource() }
    val pressed by interactions.collectIsPressedAsState()
    Button(onClick = onClick, modifier = modifier, enabled = enabled, interactionSource = interactions,
        shape = ComponentDimensions.Control, elevation = null,
        colors = ButtonDefaults.buttonColors(
            containerColor = if (pressed) ApplicationColors.Pressed else ApplicationColors.Primary,
            disabledContainerColor = ApplicationColors.Disabled,
            disabledContentColor = ApplicationColors.DisabledText
        ), content = content)
}

@Composable
internal fun WorkshopOutlinedButton(onClick: () -> Unit, enabled: Boolean = true, content: @Composable RowScope.() -> Unit) {
    OutlinedButton(onClick = onClick, enabled = enabled, shape = ComponentDimensions.Control,
        border = BorderStroke(ComponentDimensions.Border, ApplicationColors.Border),
        colors = ButtonDefaults.outlinedButtonColors(
            disabledContainerColor = ApplicationColors.Disabled,
            disabledContentColor = ApplicationColors.DisabledText
        ), content = content)
}

@Composable
internal fun GateLabel(label: String, colors: GateColors) {
    Surface(shape = ComponentDimensions.Gate, color = colors.background, contentColor = colors.foreground,
        border = BorderStroke(ComponentDimensions.Border, colors.border)) {
        Text(label, Modifier.padding(horizontal = 8.dp, vertical = 4.dp), style = ScientificTypography.Gate)
    }
}

@Composable
internal fun GateTile(label: String, colors: GateColors, selected: Boolean, description: String, modifier: Modifier = Modifier, onSelect: () -> Unit) {
    val interactions = remember { MutableInteractionSource() }
    val hovered by interactions.collectIsHoveredAsState()
    val focused by interactions.collectIsFocusedAsState()
    val outlined = selected || focused
    val outlineColor by animateColorAsState(
        if (outlined) InteractionColors.Focus else colors.border, label = "Gate selection"
    )
    Box(modifier.height(48.dp).widthIn(min = 48.dp)
        .semantics { contentDescription = description }
        .hoverable(interactions)
        .selectable(selected = selected, role = Role.Button, interactionSource = interactions,
            indication = null, onClick = onSelect), contentAlignment = Alignment.Center) {
        val hoverFill = lerp(colors.background, colors.foreground, 0.08f)
        val hoverContrast = (hoverFill.luminance() + 0.05) / (colors.foreground.luminance() + 0.05)
        val fill = if (hovered && hoverContrast >= 4.5) hoverFill else colors.background
        Surface(shape = ComponentDimensions.Gate, color = fill, contentColor = colors.foreground,
            border = BorderStroke(
                if (outlined) ComponentDimensions.ActiveBorder else ComponentDimensions.Border,
                outlineColor
            )) {
            Box(Modifier.sizeIn(minWidth = ComponentDimensions.GateSize, minHeight = ComponentDimensions.GateSize)
                .padding(horizontal = 6.dp), contentAlignment = Alignment.Center) {
                Text(label, style = ScientificTypography.Gate, maxLines = 1, softWrap = false)
            }
        }
    }
}
