package com.kdei.qubitica

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

private val commonGates = listOf(CircuitGate.H, CircuitGate.X, CircuitGate.CX, CircuitGate.RZ, CircuitGate.S, CircuitGate.MEASURE)

private enum class GateCategory(val label: String) {
    COMMON("Common"), SINGLE("Single"), ENTANGLE("Entangle"), MEASURE("Measure");

    fun includes(gate: CircuitGate): Boolean {
        val readout = gate == CircuitGate.MEASURE || gate == CircuitGate.RESET
        val multiWire = gate.usesControl || gate.usesSecondTarget || gate.extraTargetsAllowed
        return when (this) {
            COMMON -> gate in commonGates
            SINGLE -> !readout && !multiWire
            ENTANGLE -> multiWire
            MEASURE -> readout
        }
    }
}

private fun CircuitGate.pickerName(): String = when (this) {
    CircuitGate.H -> "Hadamard"
    CircuitGate.X -> "Pauli-X"
    CircuitGate.Y -> "Pauli-Y"
    CircuitGate.Z -> "Pauli-Z"
    CircuitGate.CX -> "CNOT"
    CircuitGate.RX -> "X rotation"
    CircuitGate.RY -> "Y rotation"
    CircuitGate.RZ -> "Z rotation"
    CircuitGate.S -> "Phase S"
    CircuitGate.MEASURE -> "Measure"
    else -> id
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun WorkshopGatePicker(selected: CircuitGate, enabled: Boolean, onSelect: (CircuitGate) -> Unit) {
    var category by rememberSaveable { mutableStateOf(GateCategory.COMMON) }
    var query by rememberSaveable { mutableStateOf("") }
    var limit by rememberSaveable { mutableIntStateOf(12) }
    val focusManager = LocalFocusManager.current
    val term = query.trim()
    val gates = remember(category, term) {
        when {
            term.isNotEmpty() -> CircuitGate.entries.filter {
                it.id.contains(term, ignoreCase = true) || it.pickerName().contains(term, ignoreCase = true)
            }
            category == GateCategory.COMMON -> commonGates
            else -> CircuitGate.entries.filter(category::includes)
        }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        GateCategory.entries.forEach { item ->
            FilterChip(
                selected = item == category && term.isEmpty(),
                onClick = {
                    category = item
                    query = ""
                    limit = 12
                },
                label = { Text(item.label) },
                enabled = enabled
            )
        }
    }
    OutlinedTextField(
        value = query, onValueChange = { query = it; limit = 12 },
        label = { Text("Search gates") }, singleLine = true, enabled = enabled,
        modifier = Modifier.fillMaxWidth()
    )
    if (gates.isEmpty()) Text("No matching gates.", style = MaterialTheme.typography.bodySmall)
    gates.take(limit).chunked(3).forEach { row ->
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for (gate in row) {
                Surface(
                    selected = gate == selected,
                    onClick = {
                        focusManager.clearFocus()
                        onSelect(gate)
                    },
                    enabled = enabled,
                    modifier = Modifier.weight(1f).heightIn(min = 64.dp)
                        .semantics { contentDescription = "Select gate ${gate.id}" },
                    shape = ComponentDimensions.Control,
                    border = BorderStroke(
                        if (gate == selected) ComponentDimensions.ActiveBorder else ComponentDimensions.Border,
                        if (gate == selected) InteractionColors.Focus else ApplicationColors.Border
                    )
                ) {
                    Column(
                        Modifier.padding(4.dp),
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.Center
                    ) {
                        GateLabel(if (gate == CircuitGate.MEASURE) "M" else gate.id, GateColorRegistry.colors(gate))
                        if (gate.pickerName() != gate.id) {
                            Text(gate.pickerName(), style = MaterialTheme.typography.labelSmall,
                                maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            }
            repeat(3 - row.size) { Spacer(Modifier.weight(1f)) }
        }
    }
    if (limit < gates.size) {
        TextButton(onClick = { limit += 12 }, enabled = enabled) { Text("Show more gates") }
    }
}

@Composable
internal fun GateSequenceRow(
    index: Int,
    step: CircuitStep,
    editable: Boolean,
    lastIndex: Int,
    onMove: (Int, Int) -> Unit,
    onRemove: (Int) -> Unit
) {
    val number = index + 1
    val moveColors = IconButtonDefaults.iconButtonColors(
        contentColor = if (LocalWorkshopDark.current) Color(0xFFA9A0FF) else Color(0xFF4734E8)
    )
    val deleteColors = IconButtonDefaults.iconButtonColors(contentColor = MaterialTheme.colorScheme.error)
    val control = step.controls.takeIf { it.isNotEmpty() }
        ?.joinToString(", ", prefix = " · Controls ") { "q$it" }.orEmpty()
    val targets = step.targets.joinToString(", ") { "q$it" }
    val measurement = if (step.gate == CircuitGate.MEASURE) " → c${step.recordedBit}" else ""
    val angle = if (step.angles.isEmpty()) "" else step.angles.joinToString(", ", " (", " rad)")
    val condition = step.condition?.let {
        " if c${it.bit} = ${if (it.expected) 1 else 0}"
    }.orEmpty()
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = ComponentDimensions.Control,
        border = BorderStroke(ComponentDimensions.Border, ApplicationColors.Border)
    ) {
        Row(
            Modifier.fillMaxWidth().padding(start = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(number.toString(), style = ScientificTypography.Gate)
            val symbol = if (step.gate == CircuitGate.MEASURE) "M" else step.gate.id
            Box(Modifier.widthIn(max = 54.dp), contentAlignment = Alignment.Center) {
                GateLabel(symbol, GateColorRegistry.colors(step.gate))
            }
            Text("${step.gate.id}$angle on $targets$measurement$control$condition",
                Modifier.weight(1f).padding(vertical = 6.dp), style = MaterialTheme.typography.bodySmall)
            Row {
                IconButton(onClick = { onMove(index, index + 1) }, enabled = editable && index < lastIndex, colors = moveColors) {
                    Icon(painterResource(android.R.drawable.arrow_down_float), "Move gate $number down", Modifier.size(20.dp))
                }
                IconButton(onClick = { onMove(index, index - 1) }, enabled = editable && index > 0, colors = moveColors) {
                    Icon(painterResource(android.R.drawable.arrow_up_float), "Move gate $number up", Modifier.size(20.dp))
                }
                IconButton(onClick = { onRemove(index) }, enabled = editable, colors = deleteColors) {
                    Icon(painterResource(android.R.drawable.ic_menu_delete), "Delete gate $number", Modifier.size(20.dp))
                }
            }
        }
    }
}

