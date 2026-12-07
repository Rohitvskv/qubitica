package com.kdei.qubitica

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun AlgorithmAnalysisControls(example: AlgorithmAnalysis, editable: Boolean, seed: ULong?, seedValid: Boolean) {
    var inputs by rememberSaveable {
        mutableStateOf(ArrayList(example.parameters.map { it.display(it.default) }))
    }
    var result by rememberSaveable { mutableStateOf<String?>(null) }
    var error by rememberSaveable { mutableStateOf<String?>(null) }
    var running by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    val values = inputs.map { it.trim().toDoubleOrNull() ?: Double.NaN }
    val valid = example.parameters.indices.all { example.parameters[it].valid(values[it]) }
    val runSeed = seed ?: 51uL
    Text(example.description, style = MaterialTheme.typography.bodySmall)
    example.parameters.forEachIndexed { index, parameter ->
        val invalid = !parameter.valid(values[index])
        OutlinedTextField(
            value = inputs[index],
            onValueChange = { input ->
                inputs = ArrayList(inputs).apply { set(index, input) }
                result = null
                error = null
            },
            label = { Text(parameter.label) }, singleLine = true,
            enabled = editable && !running, isError = invalid, modifier = Modifier.fillMaxWidth(),
            supportingText = if (invalid) {
                { Text("Enter ${parameter.display(parameter.min)} to ${parameter.display(parameter.max)}.") }
            } else null,
        )
    }
    Text("Native CPU analysis · seed $runSeed", style = MaterialTheme.typography.bodySmall)
    WorkshopButton(enabled = editable && seedValid && valid && !running, onClick = {
        running = true
        result = null
        error = null
        scope.launch {
            try {
                result = withContext(Dispatchers.Default) { LocalSimulator.runAnalysis(example, values, runSeed) }
            } catch (failure: IllegalArgumentException) {
                error = failure.message ?: "Analysis failed."
            } finally {
                running = false
            }
        }
    }) { Text(if (running) "Running…" else "Run analysis") }
    error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
    result?.let { Text(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite }) }
}

