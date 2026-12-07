package com.kdei.qubitica

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp

@Composable
internal fun CloudAccountDialog(model: WorkshopModel, onClose: () -> Unit) {
    val busy = model.storing
    val signedIn = model.cloudAccount != null
    var signup by rememberSaveable { mutableStateOf(false) }
    var email by rememberSaveable { mutableStateOf("") }
    var password by remember { mutableStateOf("") }
    LaunchedEffect(signedIn, busy) {
        if (signedIn && !busy) onClose()
    }

    AlertDialog(
        onDismissRequest = { if (!busy) onClose() },
        title = { Text(if (signup) "Create an account" else "Sign in") },
        text = {
            Column(
                Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
                if (model.cloudConfigured) {
                    OutlinedTextField(
                        value = email, onValueChange = { email = it.take(254) }, label = { Text("Email address") },
                        singleLine = true, enabled = !busy,
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Email),
                        modifier = Modifier.fillMaxWidth()
                    )
                    OutlinedTextField(
                        value = password, onValueChange = { password = it }, label = { Text("Password") },
                        singleLine = true, enabled = !busy,
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                        visualTransformation = PasswordVisualTransformation(),
                        modifier = Modifier.fillMaxWidth()
                    )
                    WorkshopButton(
                        onClick = { model.authenticateCloud(email, password, signup) },
                        enabled = !busy && email.isNotBlank() && password.isNotEmpty()
                    ) { Text(if (signup) "Sign up" else "Sign in") }
                    TextButton(onClick = { signup = !signup; password = "" }, enabled = !busy) {
                        Text(if (signup) "Use an existing account" else "Create an account")
                    }
                } else {
                    Text("Cloud accounts are unavailable in this build.")
                }
                model.storageMessage?.let { Text(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite }) }
            }
        },
        confirmButton = { TextButton(onClick = onClose, enabled = !busy) { Text("Close") } }
    )
}

@Composable
internal fun CloudDialog(model: WorkshopModel) {
    val busy = model.storing
    val library = model.cloudLibrary
    var selection by remember { mutableStateOf<CloudCircuitSummary?>(null) }
    AlertDialog(
        onDismissRequest = { if (!busy) model.closeCloud() },
        title = { Text("Cloud circuits") },
        text = {
            Column(
                Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
                if (library != null) {
                    if (library.circuits.isEmpty()) Text(
                        if (model.cloudPageIndex == 0) "No circuits saved in the cloud." else "No more circuits."
                    )
                    library.circuits.forEach { item ->
                        TextButton(onClick = { selection = item }, enabled = !busy) { Text(item.title) }
                    }
                    FlowRow {
                        if (model.cloudPageIndex > 0) {
                            TextButton(
                                onClick = { model.browseCloud(model.cloudPageIndex - 1) },
                                enabled = !busy
                            ) { Text("Previous page") }
                        }
                        if (library.nextCursor != null) {
                            TextButton(
                                onClick = { model.browseCloud(model.cloudPageIndex + 1) },
                                enabled = !busy
                            ) { Text("Next page") }
                        }
                    }
                }
                model.storageMessage?.let { Text(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite }) }
            }
        },
        confirmButton = { TextButton(onClick = model::closeCloud, enabled = !busy) { Text("Close") } }
    )
    selection?.let { item ->
        AlertDialog(
            onDismissRequest = { selection = null },
            title = { Text("Open cloud circuit?") },
            text = { Text("“${item.title}” will replace the current draft. Save any edits you want to keep.") },
            confirmButton = {
                TextButton(onClick = { selection = null; model.openCloudCircuit(item.id) }) { Text("Open circuit") }
            },
            dismissButton = { TextButton(onClick = { selection = null }) { Text("Cancel") } }
        )
    }
}
