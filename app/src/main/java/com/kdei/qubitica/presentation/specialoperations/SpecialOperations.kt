package com.kdei.qubitica

import android.content.Context
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.text.NumberFormat

internal enum class SpecialGate(
    val id: String, val title: String, val photonic: Boolean = true,
    val twoModes: Boolean = false, val parameters: Int = 0, val weighted: Boolean = false
) {
    BEAM("beam-splitter", "Beam splitter", twoModes = true, parameters = 2),
    DISPLACEMENT("displacement", "Displacement", parameters = 2),
    ROTATION("rotation", "Phase-space rotation", parameters = 1),
    SQUEEZING("squeezing", "Squeezing", parameters = 2),
    TWO_MODE("two-mode-squeezing", "Two-mode squeezing", twoModes = true, parameters = 2),
    CZ("cv-cz", "Continuous-variable CZ", twoModes = true, parameters = 1),
    SUM("sum", "SUM", twoModes = true, parameters = 1),
    CUBIC("cubic-phase", "Cubic phase", parameters = 1),
    KERR("kerr", "Kerr", parameters = 1),
    PARITY("parity", "Parity"),
    ADD("photon-addition", "Photon addition", weighted = true),
    SUBTRACT("photon-subtraction", "Photon subtraction", weighted = true),
    FUSION("fusion", "Type-II fusion", photonic = false, twoModes = true, weighted = true),
    MAGIC("magic", "Magic-state injection", photonic = false, weighted = true),
    STABILIZER("stabilizer", "Pauli stabilizer", photonic = false, twoModes = true),
    SYNDROME("syndrome", "Syndrome extraction", photonic = false, twoModes = true)
}

internal data class SpecialSetup(
    val cutoff: Int = 4, val first: Int = 0, val second: Int = 0,
    val strength: Double = 0.25, val phase: Double = 0.0,
    val paulis: String = "ZZ", val branchA: Boolean = false, val branchB: Boolean = false
)

internal data class SpecialState(val basis: String, val value: ComplexStateValue)
internal data class SpecialResult(val weight: Double, val states: List<SpecialState>)

internal object SpecialSimulator {
    init { System.loadLibrary("qubitica") }

    fun run(gate: SpecialGate, setup: SpecialSetup): SpecialResult {
        val data = JSONObject(runNative(gate.id, setup.cutoff, setup.first, setup.second,
            setup.strength, setup.phase, setup.paulis, setup.branchA, setup.branchB))
        if (data.has("error")) throw IllegalArgumentException(data.getString("error"))
        val states = data.getJSONArray("states")
        return SpecialResult(data.getDouble("weight"), List(states.length()) { index ->
            val entry = states.getJSONArray(index)
            SpecialState(entry.getString(0), ComplexStateValue(entry.getDouble(1), entry.getDouble(2)))
        })
    }

    private external fun runNative(
        id: String, cutoff: Int, first: Int, second: Int, strength: Double, phase: Double,
        paulis: String, branchA: Boolean, branchB: Boolean
    ): String
}

internal class SpecialSetupStore(context: Context, name: String = "operation-setups") {
    private val storage = context.getSharedPreferences(name, Context.MODE_PRIVATE)

    fun save(gate: SpecialGate, setup: SpecialSetup) {
        val json = JSONObject().put("cutoff", setup.cutoff).put("first", setup.first).put("second", setup.second)
            .put("strength", setup.strength).put("phase", setup.phase).put("paulis", setup.paulis)
            .put("branchA", setup.branchA).put("branchB", setup.branchB)
        check(storage.edit().putString(gate.id, json.toString()).commit()) { "Could not save setup." }
    }

    fun load(gate: SpecialGate): SpecialSetup? {
        val text = storage.getString(gate.id, null) ?: return null
        val data = JSONObject(text)
        return SpecialSetup(data.getInt("cutoff"), data.getInt("first"), data.getInt("second"),
            data.getDouble("strength"), data.getDouble("phase"), data.getString("paulis"),
            data.getBoolean("branchA"), data.getBoolean("branchB"))
    }
}

@Composable
internal fun SpecialOperationsDialog(photonic: Boolean, onClose: () -> Unit) {
    val context = LocalContext.current
    val storage = remember(context) { SpecialSetupStore(context) }
    val scope = rememberCoroutineScope()
    val choices = SpecialGate.entries.filter { it.photonic == photonic }
    var selected by rememberSaveable(photonic) { mutableStateOf(choices.first()) }
    var busy by remember { mutableStateOf(false) }
    AlertDialog(onDismissRequest = { if (!busy) onClose() },
        title = { Text(if (photonic) "Photonic operations" else "Encoded operations") },
        text = {
            Column(Modifier.heightIn(max = 480.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Choice(selected.title, choices, !busy, { it.title }, { selected = it })
                key(selected) { SpecialOperationFields(selected, storage, busy, { busy = it }, scope) }
            }
        },
        confirmButton = { TextButton(onClick = onClose, enabled = !busy) { Text("Close") } }
    )
}

@Composable
private fun SpecialOperationFields(
    gate: SpecialGate, storage: SpecialSetupStore, busy: Boolean, setBusy: (Boolean) -> Unit,
    scope: kotlinx.coroutines.CoroutineScope
) {
    var cutoff by rememberSaveable { mutableIntStateOf(4) }
    var first by rememberSaveable { mutableIntStateOf(0) }
    var second by rememberSaveable { mutableIntStateOf(0) }
    var strength by rememberSaveable { mutableStateOf("0.25") }
    var phase by rememberSaveable { mutableStateOf("0") }
    var pauliA by rememberSaveable { mutableStateOf("Z") }
    var pauliB by rememberSaveable { mutableStateOf("Z") }
    var branchA by rememberSaveable { mutableStateOf(false) }
    var branchB by rememberSaveable { mutableStateOf(false) }
    var result by remember { mutableStateOf<SpecialResult?>(null) }
    var message by remember { mutableStateOf<String?>(null) }
    val maxOccupation = if (gate.photonic) cutoff - 1 else 1
    val occupations = (0..maxOccupation).toList()
    val occupationA = first.coerceIn(0, maxOccupation)
    val occupationB = second.coerceIn(0, maxOccupation)
    val amount = if (gate.parameters > 0) strength.toDoubleOrNull()?.takeIf { it.isFinite() } else 0.0
    val angle = if (gate.parameters > 1) phase.toDoubleOrNull()?.takeIf { it.isFinite() } else 0.0
    val setup = if (amount == null || angle == null) null else
        SpecialSetup(cutoff, occupationA, occupationB, amount, angle, pauliA + pauliB, branchA, branchB)

    fun change() { result = null; message = null }
    fun perform(action: suspend () -> Unit) {
        if (busy) return
        setBusy(true)
        message = null
        scope.launch {
            try { action() }
            catch (cancelled: kotlinx.coroutines.CancellationException) { throw cancelled }
            catch (failure: Exception) { message = failure.message ?: "Operation failed." }
            finally { setBusy(false) }
        }
    }

    if (gate.photonic) {
        Choice("Fock cutoff: $cutoff", (2..8).toList(), !busy, Int::toString, { cutoff = it; change() })
        Text("Finite photon-number basis. Mode 0 is the rightmost digit.", style = MaterialTheme.typography.bodySmall)
    } else {
        Text("This runs an ideal encoded operation on its own input state.", style = MaterialTheme.typography.bodySmall)
    }
    Choice(if (gate.photonic) "Mode 0 photons: $occupationA" else "q0 input: $occupationA",
        occupations, !busy, Int::toString, { first = it; change() })
    if (gate.twoModes) {
        Choice(if (gate.photonic) "Mode 1 photons: $occupationB" else "q1 input: $occupationB",
            occupations, !busy, Int::toString, { second = it; change() })
    }
    if (gate.parameters > 0) OutlinedTextField(strength, { strength = it; change() },
        label = { Text("Strength or angle") }, enabled = !busy, singleLine = true, isError = amount == null)
    if (gate.parameters > 1) OutlinedTextField(phase, { phase = it; change() },
        label = { Text("Phase in radians") }, enabled = !busy, singleLine = true, isError = angle == null)
    if (gate == SpecialGate.FUSION || gate == SpecialGate.MAGIC) {
        val label = if (gate == SpecialGate.FUSION) "XX eigenvalue" else "Resource measurement"
        val values = if (gate == SpecialGate.FUSION) listOf("+1", "−1") else listOf("0", "1")
        Choice("$label: ${values[if (branchA) 1 else 0]}", listOf(false, true), !busy,
            { values[if (it) 1 else 0] }, { branchA = it; change() })
    }
    if (gate == SpecialGate.FUSION) {
        Choice("ZZ eigenvalue: ${if (branchB) "−1" else "+1"}", listOf(false, true), !busy,
            { if (it) "−1" else "+1" }, { branchB = it; change() })
    }
    if (gate == SpecialGate.STABILIZER || gate == SpecialGate.SYNDROME) {
        val operators = listOf("I", "X", "Y", "Z")
        Choice("Pauli on q0: $pauliA", operators, !busy, { it }, { pauliA = it; change() })
        Choice("Pauli on q1: $pauliB", operators, !busy, { it }, { pauliB = it; change() })
        if (gate == SpecialGate.SYNDROME) Text("The leftmost output bit is the syndrome ancilla.")
    }
    WorkshopButton(enabled = !busy && setup != null, onClick = {
        setup?.let { captured -> perform {
            result = withContext(Dispatchers.Default) { SpecialSimulator.run(gate, captured) }
        } }
    }) { Text("Run operation") }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        TextButton(enabled = !busy && setup != null, onClick = {
            setup?.let { captured -> perform {
                withContext(Dispatchers.IO) { storage.save(gate, captured) }
                message = "Setup saved on this device."
            } }
        }) { Text("Save setup") }
        TextButton(enabled = !busy, onClick = { perform {
            val saved = withContext(Dispatchers.IO) { storage.load(gate) }
            if (saved == null) {
                message = "No saved setup for this operation."
            } else {
                cutoff = saved.cutoff; first = saved.first; second = saved.second
                strength = saved.strength.toString(); phase = saved.phase.toString()
                pauliA = saved.paulis.take(1); pauliB = saved.paulis.takeLast(1)
                branchA = saved.branchA; branchB = saved.branchB
                result = null
                message = "Saved setup loaded."
            }
        } }) { Text("Load saved setup") }
    }
    if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
    message?.let { Text(it) }
    result?.let { computed ->
        val percent = remember { NumberFormat.getPercentInstance().apply { maximumFractionDigits = 3 } }
        if (gate.weighted) Text(if (gate.photonic) "Conditional weight: ${computed.weight}"
            else "Branch probability: ${percent.format(computed.weight)}")
        if (computed.weight == 0.0) Text("This conditional outcome has zero weight.")
        else computed.states.filter { it.value.magnitude > 1e-12 }.forEach { state ->
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text("|${state.basis}⟩", Modifier.weight(1f))
                Text(percent.format(state.value.magnitude * state.value.magnitude))
            }
        }
    }
}
