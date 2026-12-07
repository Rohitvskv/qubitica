package com.kdei.qubitica

import androidx.compose.foundation.background
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.dp
import java.text.NumberFormat

@Composable
internal fun QuantumStateView(state: QuantumStateData, view: ResultView) {
    val title = when {
        state.branch != null && state.retained.isNotEmpty() -> "Reduced state of selected branch"
        state.branch != null -> "Full state of selected branch"
        state.retained.isNotEmpty() -> "Reduced state before readout"
        else -> "Full state before readout"
    }
    Text(title, style = MaterialTheme.typography.titleSmall)
    if (state.retained.isNotEmpty()) {
        Text("Retained qubits (rightmost bit first): " + state.retained.joinToString { "q$it" },
            style = MaterialTheme.typography.bodySmall)
    }
    state.branch?.let { branch ->
        Text("Branch $branch · After all circuit steps", style = MaterialTheme.typography.bodySmall)
        state.branchProbability?.let { probability ->
            val format = NumberFormat.getPercentInstance().apply { maximumFractionDigits = 4 }
            Text("Branch probability: ${format.format(probability)}", style = MaterialTheme.typography.bodySmall)
        }
    }
    if (view == ResultView.VALUES) {
        when (state.kind) {
            QuantumStateKind.VECTOR -> AmplitudeView(state)
            QuantumStateKind.DENSITY -> DensityView(state)
        }
    } else {
        StatePlot(state, view)
    }
}

@Composable
private fun AmplitudeView(state: QuantumStateData) {
    var showZeros by remember(state) { mutableStateOf(false) }
    Text("Basis state · Amplitude · Probability", style = MaterialTheme.typography.titleSmall)
    Row(
        modifier = Modifier.heightIn(min = 48.dp).toggleable(
            value = showZeros, role = Role.Checkbox, onValueChange = { showZeros = it }
        ),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Checkbox(checked = showZeros, onCheckedChange = null)
        Text("Show zero amplitudes")
    }
    val percent = remember { NumberFormat.getPercentInstance().apply { maximumFractionDigits = 2 } }
    val positive = VisualizationColors.ZAxis
    val negative = VisualizationColors.XAxis
    val neutral = ApplicationColors.Text
    val imaginary = VisualizationColors.Vector
    state.values.forEachIndexed { index, value ->
        if (showZeros || value.magnitude > 1e-12) {
            val probability = value.magnitude * value.magnitude
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("|${basis(index, state.qubits)}⟩", style = ScientificTypography.Numeric)
                LinearProgressIndicator(
                    progress = { probability.toFloat().coerceIn(0f, 1f) },
                    color = VisualizationColors.Probability, trackColor = ApplicationColors.Divider,
                    modifier = Modifier.weight(1f)
                )
                Text(
                    buildAnnotatedString {
                        val display = complex(value)
                        val realColor = when {
                            value.real > 1e-12 -> positive
                            value.real < -1e-12 -> negative
                            else -> neutral
                        }
                        val imaginaryOffset = display.indexOf(' ')
                        if (imaginaryOffset >= 0) {
                            withStyle(SpanStyle(color = realColor)) { append(display.substring(0, imaginaryOffset)) }
                            withStyle(SpanStyle(color = imaginary)) { append(display.substring(imaginaryOffset)) }
                        } else {
                            withStyle(SpanStyle(color = realColor)) { append(display) }
                        }
                        append(" · ${percent.format(probability)}")
                    },
                    style = ScientificTypography.Numeric
                )
            }
        }
    }
}

@Composable
private fun DensityView(state: QuantumStateData) {
    val width = 1 shl state.qubits
    var selected by remember(state) { mutableIntStateOf(0) }
    val colors = MaterialTheme.colorScheme
    Text("Density matrix", style = MaterialTheme.typography.titleSmall)
    Text("Color shows magnitude. Select a cell for its complex value.", style = MaterialTheme.typography.bodySmall)
    Column(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())) {
        Row {
            Box(Modifier.size(38.dp))
            repeat(width) { column -> MatrixLabel(basis(column, state.qubits)) }
        }
        repeat(width) { row ->
            Row {
                MatrixLabel(basis(row, state.qubits))
                repeat(width) { column ->
                    val index = row * width + column
                    val value = state.values[index]
                    val description = "Row ${basis(row, state.qubits)}, column ${basis(column, state.qubits)}, ${complex(value)}"
                    Box(
                        Modifier.size(38.dp).padding(2.dp)
                            .background(if (index == selected) colors.secondary else
                                lerp(colors.surfaceContainer, colors.primary, value.magnitude.toFloat().coerceIn(0f, 1f)))
                            .semantics { contentDescription = description }
                            .selectable(selected = index == selected, onClick = { selected = index })
                    )
                }
            }
        }
    }
    val row = basis(selected / width, state.qubits)
    val column = basis(selected % width, state.qubits)
    Text("⟨$row|ρ|$column⟩ = ${complex(state.values[selected])}", style = ScientificTypography.Numeric)
}

@Composable
private fun MatrixLabel(text: String) {
    Box(Modifier.size(38.dp), contentAlignment = Alignment.Center) {
        Text(text, style = ScientificTypography.Numeric.copy(fontSize = MaterialTheme.typography.labelSmall.fontSize))
    }
}

private fun basis(index: Int, width: Int) = index.toString(2).padStart(width, '0')

private fun complex(value: ComplexStateValue): String {
    val format = NumberFormat.getNumberInstance().apply {
        maximumFractionDigits = 5
        isGroupingUsed = false
    }
    val real = if (kotlin.math.abs(value.real) < 1e-12) 0.0 else value.real
    val imaginary = if (kotlin.math.abs(value.imaginary) < 1e-12) 0.0 else value.imaginary
    return if (imaginary == 0.0) format.format(real) else
        "${format.format(real)} ${if (imaginary < 0) "−" else "+"} ${format.format(kotlin.math.abs(imaginary))}i"
}
