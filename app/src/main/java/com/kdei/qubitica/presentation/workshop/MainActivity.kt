package com.kdei.qubitica

import android.app.Application
import android.content.res.Configuration
import android.os.Bundle
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.border
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.selection.toggleable
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.tooling.preview.Preview
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        updateStatusBarVisibility()
        val preferences = getSharedPreferences("workshop_appearance", MODE_PRIVATE)
        setContent {
            var appearance by remember {
                mutableStateOf(WorkshopAppearance.entries.firstOrNull {
                    it.name == preferences.getString("appearance", null)
                } ?: WorkshopAppearance.SYSTEM)
            }
            val dark = when (appearance) {
                WorkshopAppearance.SYSTEM -> isSystemInDarkTheme()
                WorkshopAppearance.LIGHT -> false
                WorkshopAppearance.DARK -> true
            }
            SideEffect {
                WindowCompat.getInsetsController(window, window.decorView).apply {
                    isAppearanceLightStatusBars = !dark
                    isAppearanceLightNavigationBars = !dark
                }
            }
            WorkshopTheme(dark) {
                CircuitWorkshop(viewModel(), appearance) { selected ->
                    appearance = selected
                    preferences.edit().putString("appearance", selected.name).apply()
                }
            }
        }
    }
    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) updateStatusBarVisibility()
    }

    private fun updateStatusBarVisibility() {
        val statusBars = WindowInsetsCompat.Type.statusBars()
        WindowCompat.getInsetsController(window, window.decorView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            if (resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE) {
                hide(statusBars)
            } else {
                show(statusBars)
            }
        }
    }
}

internal enum class AccelerationMode(val label: String, val target: ExecutionTarget) {
    OFF("Off", ExecutionTarget.CPU_STATE_VECTOR),
    GLES("OpenGL ES", ExecutionTarget.GPU_STATE_VECTOR),
    VULKAN("Vulkan", ExecutionTarget.VULKAN_STATE_VECTOR),
    AUTO("Auto", ExecutionTarget.CPU_STATE_VECTOR)
}

internal enum class SimulationPreset(val label: String, val cpuWorkers: Int) {
    PERFORMANCE("Performance", 4),
    BALANCED("Balanced", 4),
    BATTERY_SAVING("Battery saving", 1)
}

class WorkshopModel(application: Application) : AndroidViewModel(application) {
    private val accelerationProfiles = AccelerationProfiles(application)
    private val simulationRecovery = SimulationRecovery(application)
    private val repository: CircuitRepository = LocalCircuitRepository(application.filesDir)
    private var savedId: String? = null
    private val cloud = CloudCircuits(application)
    private var cloudCircuitId: String? = null
    val cloudConfigured = cloud.configured
    internal var cloudAccount by mutableStateOf<CloudAccount?>(null)
        private set
    var cloudOpen by mutableStateOf(false)
        private set
    internal var cloudLibrary by mutableStateOf<CloudCircuitPage?>(null)
        private set
    private val cloudCursors = mutableListOf<String?>(null)
    var cloudPageIndex by mutableIntStateOf(0)
        private set
    private val stopObservingCloud = cloud.observeAccount(::onCloudAccountChanged)

    private fun onCloudAccountChanged(account: CloudAccount?) {
        if (cloudAccount?.uid != account?.uid) {
            cloudCircuitId = null
            resetCloudLibrary()
            cloudOpen = false
        }
        cloudAccount = account
    }

    private fun resetCloudLibrary() {
        cloudLibrary = null
        cloudCursors.clear()
        cloudCursors.add(null)
        cloudPageIndex = 0
    }

    fun openCloud() {
        if (cloudAccount == null) return
        cloudOpen = true
        browseCloud(0)
    }

    fun closeCloud() {
        cloudOpen = false
        resetCloudLibrary()
        storageMessage = null
    }

    fun authenticateCloud(email: String, password: String, signup: Boolean) {
        if (!cloudConfigured) return
        cloudAction(if (signup) "Could not create the account." else "Could not sign in.") {
            onCloudAccountChanged(cloud.authenticate(email.trim(), password, signup))
            storageMessage = "Signed in."
        }
    }

    fun signOutCloud() = cloudAction("Could not sign out.") {
        cloud.signOut()
        onCloudAccountChanged(null)
        storageMessage = "Signed out."
    }

    fun saveToCloud(name: String) {
        val snapshot = document.copy(title = name)
        withCloudAccount("Could not save this circuit to the cloud.") { account ->
            val id = cloudCircuitId ?: cloud.newCircuitId(account).also { cloudCircuitId = it }
            cloud.save(account, id, snapshot)
            document = snapshot
            resetCloudLibrary()
            storageMessage = "Saved to the cloud."
        }
    }

    fun browseCloud(index: Int) = withCloudAccount("Could not open the cloud library.") { account ->
        val cursor = if (index == cloudCursors.size) {
            cloudLibrary?.nextCursor ?: return@withCloudAccount
        } else cloudCursors[index]
        val page = cloud.list(account, cursor)
        if (index == cloudCursors.size) cloudCursors.add(cursor)
        cloudLibrary = page
        cloudPageIndex = index
    }

    fun openCloudCircuit(id: String) = withCloudAccount("Could not open this cloud circuit.") { account ->
        val loaded = cloud.load(account, id)
        savedId = null
        cloudCircuitId = id
        updateDocument(loaded)
        closeCloud()
        storageMessage = "Cloud circuit opened."
    }

    private fun withCloudAccount(message: String, action: suspend (CloudAccount) -> Unit) {
        val account = cloudAccount ?: return
        cloudAction(message) { action(account) }
    }

    private fun cloudAction(message: String, action: suspend () -> Unit) {
        storageAction(message) {
            try {
                kotlinx.coroutines.withTimeout(20_000) { action() }
            } catch (_: kotlinx.coroutines.TimeoutCancellationException) {
                storageMessage = "Firebase is taking too long to respond. Try again."
            } catch (_: CloudCircuitTooLarge) {
                storageMessage = "This circuit is too large to save in the cloud."
            } catch (_: com.google.firebase.auth.FirebaseAuthWeakPasswordException) {
                storageMessage = "Choose a password that meets the account password requirements."
            } catch (_: com.google.firebase.auth.FirebaseAuthUserCollisionException) {
                storageMessage = "An account already uses this email. Sign in instead."
            } catch (_: com.google.firebase.auth.FirebaseAuthInvalidCredentialsException) {
                storageMessage = "Check your email address and password and try again."
            } catch (_: com.google.firebase.auth.FirebaseAuthInvalidUserException) {
                storageMessage = "Check your email address and password and try again."
            } catch (_: com.google.firebase.FirebaseNetworkException) {
                storageMessage = "Check your internet connection and try again."
            }
        }
    }

    private var exportSnapshot: CircuitDocument? = null
    private var qasmExportSource: String? = null
    private var resultsExportSource: String? = null

    fun finishCrashReportExport(uri: Uri?) {
        if (uri == null || android.os.Build.VERSION.SDK_INT < 30) return
        storageAction("Could not export the local crash report.") {
            withContext(Dispatchers.IO) {
                val context = getApplication<Application>()
                checkNotNull(context.contentResolver.openOutputStream(uri, "wt"))
                    .use { LocalCrashReport.write(context, it) }
            }
            storageMessage = "Local crash report exported."
        }
    }

    fun prepareResultsExport(): String? {
        val snapshot = result ?: return null
        val actual = when {
            snapshot.usedVulkan -> "Vulkan"
            snapshot.usedGpu -> "OpenGL ES"
            else -> "CPU"
        }
        val reason = snapshot.gpuFallbackReason.orEmpty().replace("\"", "\"\"")
        resultsExportSource = buildString {
            appendLine("seed,engine,requested_acceleration,actual_acceleration,shots,elapsed_ms,average_shots_per_s,estimated_bytes,process_peak_kib,omitted_shots,outcome,count,exact_probability,fallback_reason")
            snapshot.outcomes.forEach { outcome ->
                appendLine(listOf(snapshot.seed, backend.id, acceleration.label, actual, snapshot.shots,
                    snapshot.elapsedMillis,
                    if (snapshot.elapsedMillis > 0) snapshot.shots * 1000L / snapshot.elapsedMillis else "",
                    snapshot.estimatedBytes ?: "", snapshot.peakProcessKiB ?: "", snapshot.omittedShots,
                    outcome.bits, outcome.count, snapshot.exactProbabilities?.get(outcome.bits) ?: "",
                    "\"$reason\"").joinToString(","))
            }
        }
        return "simulation-${snapshot.seed}.csv"
    }

    fun finishResultsExport(uri: Uri?) {
        val source = resultsExportSource
        resultsExportSource = null
        if (uri == null) return
        if (source == null) {
            storageMessage = "The export was interrupted. Try exporting again."
            return
        }
        storageAction("Could not export the simulation results.") {
            withContext(Dispatchers.IO) {
                val resolver = getApplication<Application>().contentResolver
                checkNotNull(resolver.openOutputStream(uri, "wt")).bufferedWriter().use { it.write(source) }
            }
            storageMessage = "Simulation results exported."
        }
    }

    fun prepareQasmExport(): String? {
        return try {
            qasmExportSource = OpenQasm.generate(document)
            val name = document.title.trim().replace(Regex("[^\\p{L}\\p{N} _-]"), "_")
                .take(80).ifBlank { "circuit" }
            "$name.qasm"
        } catch (failure: IllegalArgumentException) {
            storageMessage = failure.message
            null
        }
    }

    fun finishQasmExport(uri: Uri?) {
        val source = qasmExportSource
        qasmExportSource = null
        if (uri == null) return
        if (source == null) {
            storageMessage = "The export was interrupted. Try exporting again."
            return
        }
        storageAction("Could not export the OpenQASM file.") {
            withContext(Dispatchers.IO) {
                val resolver = getApplication<Application>().contentResolver
                checkNotNull(resolver.openOutputStream(uri, "wt")).use { OpenQasmFile.write(it, source) }
            }
            storageMessage = "OpenQASM file exported."
        }
    }

    fun readQasmImport(uri: Uri?) {
        if (uri == null) return
        storageAction("Could not read the OpenQASM file.") {
            pendingImport = withContext(Dispatchers.IO) {
                val resolver = getApplication<Application>().contentResolver
                val filename = resolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME),
                    null, null, null)?.use { cursor -> if (cursor.moveToFirst()) cursor.getString(0) else null }
                val title = filename?.substringBeforeLast('.')?.ifBlank { null } ?: "OpenQASM circuit"
                checkNotNull(resolver.openInputStream(uri)).use { OpenQasmFile.read(it, title) }
            }
        }
    }

    var pendingImport by mutableStateOf<CircuitDocument?>(null)
        private set

    fun prepareExport(): String {
        exportSnapshot = document
        val name = document.title.trim().replace(Regex("[^\\p{L}\\p{N} _-]"), "_")
            .take(80).ifBlank { "circuit" }
        return "$name.qubitica.json"
    }

    fun finishExport(uri: Uri?) {
        val snapshot = exportSnapshot
        exportSnapshot = null
        if (uri == null) return
        if (snapshot == null) {
            storageMessage = "The export was interrupted. Try exporting again."
            return
        }
        storageAction("Could not export the circuit.") {
            withContext(Dispatchers.IO) {
                val bytes = PortableCircuitFile.encode(snapshot)
                val resolver = getApplication<Application>().contentResolver
                checkNotNull(resolver.openOutputStream(uri, "wt")).use { it.write(bytes) }
            }
            storageMessage = "Circuit exported."
        }
    }

    fun readImport(uri: Uri?) {
        if (uri == null) return
        storageAction("Could not import this Qubitica circuit file.") {
            pendingImport = withContext(Dispatchers.IO) {
                val resolver = getApplication<Application>().contentResolver
                checkNotNull(resolver.openInputStream(uri)).use(PortableCircuitFile::read)
            }
        }
    }

    fun closeImport(open: Boolean) {
        val imported = pendingImport
        pendingImport = null
        if (open && imported != null) {
            startDocument(imported)
            storageMessage = "Circuit opened. Save it to add it to your library."
        }
    }
    var library by mutableStateOf<List<SavedCircuit>?>(null)
        private set
    var storageMessage by mutableStateOf<String?>(null)
        private set
    var storing by mutableStateOf(false)
        private set

    fun startDocument(updated: CircuitDocument, id: String? = null) {
        if (running || storing) return
        savedId = id
        cloudCircuitId = null
        library = null
        updateDocument(updated)
    }

    fun saveCircuit(name: String) {
        val snapshot = document.copy(title = name)
        val id = savedId
        storageAction {
            val saved = withContext(Dispatchers.IO) { repository.save(id, snapshot) }
            savedId = saved.id
            document = snapshot
            storageMessage = "Saved on this device."
        }
    }

    fun browseCircuits() = storageAction {
        library = withContext(Dispatchers.IO) { repository.list() }
    }

    fun closeLibrary() {
        library = null
    }

    private fun storageAction(
        failureMessage: String = "Could not access saved circuits.",
        action: suspend () -> Unit
    ) {
        if (running || storing) return
        storing = true
        storageMessage = null
        viewModelScope.launch {
            try {
                action()
            } catch (cancelled: kotlinx.coroutines.CancellationException) {
                throw cancelled
            } catch (failure: QasmException) {
                storageMessage = failure.message
            } catch (_: Exception) {
                storageMessage = failureMessage
            } finally {
                storing = false
            }
        }
    }

    var document by mutableStateOf(CircuitDocument.bellPair())
        private set
    var backend by mutableStateOf(SimulatorBackend.STATE_VECTOR)
        private set
    internal var acceleration by mutableStateOf(AccelerationMode.OFF)
        private set
    internal var simulationPreset by mutableStateOf(SimulationPreset.BALANCED)
        private set

    internal fun setSimulationPreset(value: SimulationPreset) {
        simulationPreset = value
        clearResult()
    }

    internal var mpsTruncation by mutableStateOf(0.0)
        private set

    internal fun updateMpsTruncation(value: Double) {
        mpsTruncation = value
        clearResult()
    }
    val editorQubitLimit get() = backend.maxQubits

    internal fun readRuntimeQubitLimit(engine: SimulatorBackend, shots: Int, mode: AccelerationMode): Int =
        LocalSimulator.workshopQubitLimit(getApplication<Application>(), engine, shots, mode.target)

    internal fun recommendEngine(circuit: CircuitDocument, shots: Int, noise: SimulationNoise, state: Boolean): SimulatorBackend? =
        LocalSimulator.recommendBackend(getApplication<Application>(), circuit, shots, noise, state)
    var retainedQubits by mutableStateOf("")
        private set
    var measurementBranch by mutableStateOf("")
        private set

    fun setRetainedInput(value: String) {
        if (!running) {
            retainedQubits = value
            clearResult()
        }
    }

    fun setBranchInput(value: String) {
        if (!running) {
            measurementBranch = value
            clearResult()
        }
    }

    var includeState by mutableStateOf(true)
        private set

    fun updateStateCapture(enabled: Boolean) {
        if (!running) {
            includeState = enabled
            clearResult()
        }
    }

    var seedInput by mutableStateOf("")
        private set

    fun updateSeed(input: String) {
        if (!running) seedInput = input
    }

    var noise by mutableStateOf(SimulationNoise())
        private set
    fun updateNoise(value: SimulationNoise) {
        if (!running && !storing) {
            noise = value
            clearResult()
        }
    }

    var shots by mutableIntStateOf(1)
        private set
    var result by mutableStateOf<SimulationResult?>(null)
        private set
    var error by mutableStateOf<String?>(null)
        private set
    var running by mutableStateOf(false)
        private set

    fun updateDocument(updated: CircuitDocument) {
        if (!running) {
            storageMessage = null
            document = updated
            clearResult()
        }
    }

    fun setSimulator(value: SimulatorBackend) {
        if (!running) {
            backend = value
            noise = noise.withoutUnsupported(value)
            clearResult()
        }
    }

    internal fun setAcceleration(value: AccelerationMode) {
        if (!running) {
            acceleration = value
            clearResult()
        }
    }

    fun setShotCount(value: Int) {
        if (!running) {
            shots = value
            clearResult()
        }
    }

    fun add(step: CircuitStep) {
        if (document.steps.size < CircuitDocument.MAX_STEPS) {
            updateDocument(document.copy(steps = document.steps + step))
        }
    }

    fun move(index: Int, destination: Int) {
        if (index !in document.steps.indices || destination !in document.steps.indices) return
        val reordered = document.steps.toMutableList()
        reordered.add(destination, reordered.removeAt(index))
        updateDocument(document.copy(steps = reordered))
    }

    fun remove(index: Int) {
        updateDocument(document.copy(steps = document.steps.filterIndexed { position, _ -> position != index }))
    }

    private fun clearResult() {
        result = null
        error = null
    }

    fun loadExample(example: AlgorithmExample, parameters: List<Double>) {
        storageAction("Could not load this algorithm into the editor.") {
            try {
                pendingImport = withContext(Dispatchers.Default) {
                    LocalSimulator.buildExample(example, parameters)
                }
            } catch (failure: IllegalArgumentException) {
                storageMessage = failure.message ?: "Could not load the circuit."
            }
        }
    }

    private var activeCancellation: SimulationCancellation? = null
    internal var runInBackground by mutableStateOf(false)
    var cancelling by mutableStateOf(false)
        private set

    internal var paused by mutableStateOf(false)
        private set
    internal var etaSeconds by mutableStateOf<Long?>(null)
        private set
    private var pausedDuringRun = java.util.concurrent.atomic.AtomicBoolean(false)

    internal fun togglePause() {
        if (cancelling) return
        val cancellation = activeCancellation ?: return
        paused = !paused
        if (paused) pausedDuringRun.set(true)
        cancellation.setPaused(paused)
        SimulationForegroundService.setPaused(cancellation, paused)
    }

    internal fun restoreInterruptedSimulation() {
        if (running || storing) return
        storageAction("Could not restore the interrupted simulation.") {
            val snapshot = withContext(Dispatchers.IO) { simulationRecovery.read() }
            if (snapshot == null) {
                storageMessage = "No interrupted simulation is saved."
            } else {
                savedId = null
                cloudCircuitId = null
                library = null
                updateDocument(snapshot.circuit)
                setSimulator(snapshot.backend)
                setAcceleration(snapshot.acceleration)
                setSimulationPreset(snapshot.preset)
                setShotCount(snapshot.shots)
                updateSeed(snapshot.seed.toString())
                noise = snapshot.noise
                includeState = snapshot.includeState
                retainedQubits = snapshot.selection.retained.joinToString(", ")
                measurementBranch = snapshot.selection.branch
                updateMpsTruncation(snapshot.truncation)
                storageMessage = "Run settings restored. Run simulation to restart from the beginning."
            }
        }
    }

    fun cancelRun() {
        activeCancellation?.let {
            cancelling = true
            it.cancel()
        }
    }

    override fun onCleared() {
        stopObservingCloud()
        activeCancellation?.let {
            SimulationForegroundService.end(getApplication<Application>(), it)
            it.close()
        }
        super.onCleared()
    }

    internal var runProgress by mutableIntStateOf(-1)
        private set

    private suspend fun clearSimulationRecovery(): Boolean = withContext(Dispatchers.IO) {
        try {
            simulationRecovery.clear()
            true
        } catch (_: java.io.IOException) {
            false
        } catch (_: SecurityException) {
            false
        }
    }

    fun run(example: AlgorithmExample? = null, parameters: List<Double> = emptyList()) {
        if (running) return
        val circuit = document
        val selectedBackend = backend
        val selectedAcceleration = acceleration
        val selectedTarget = selectedAcceleration.target
        val preset = simulationPreset
        val truncation = mpsTruncation
        val shotCount = shots
        val selectedNoise = noise
        val captureState = includeState
        val retained = if (captureState) retainedQubits.parseList(String::toIntOrNull) else emptyList()
        if (retained == null || retained.size > 4 || retained.any { it < 0 } ||
            retained.distinct().size != retained.size) {
            error = "Enter up to four distinct qubit numbers separated by commas."
            return
        }
        val branch = if (captureState) measurementBranch.trim() else ""
        if (branch.length > CircuitDocument.MAX_STEPS || branch.any { it != '0' && it != '1' }) {
            error = "Enter the measurement branch as a sequence of 0 and 1."
            return
        }
        val selection = StateSelection(retained, branch)
        val enteredSeed = seedInput.trim()
        val parsedSeed = enteredSeed.toULongOrNull()
        if (enteredSeed.isNotEmpty() && parsedSeed == null) return
        val seed = parsedSeed ?: kotlin.random.Random.Default.nextLong().toULong()
        val recovery = if (example == null) InterruptedSimulation(circuit, selectedBackend,
            selectedAcceleration, preset, shotCount, seed, selectedNoise, captureState, selection, truncation)
        else null
        val cancellation = SimulationCancellation()
        if (runInBackground) {
            try {
                SimulationForegroundService.begin(getApplication<Application>(), cancellation)
            } catch (_: IllegalStateException) {
                cancellation.close()
                error = "Android could not start this background simulation."
                return
            } catch (_: SecurityException) {
                cancellation.close()
                error = "Android blocked background simulation."
                return
            }
        }
        activeCancellation = cancellation
        cancelling = false
        running = true
        runProgress = -1
        paused = false
        etaSeconds = null
        pausedDuringRun = java.util.concurrent.atomic.AtomicBoolean(false)
        val hadPause = pausedDuringRun
        clearResult()
        viewModelScope.launch {
            val monitor = launch {
                var previous = android.os.SystemClock.elapsedRealtime()
                var samplingMillis = 0L
                var wasSampling = false
                while (true) {
                    val now = android.os.SystemClock.elapsedRealtime()
                    runProgress = cancellation.progress()
                    if (!paused && wasSampling) samplingMillis += now - previous
                    wasSampling = !paused && runProgress >= 0
                    previous = now
                    etaSeconds = if (wasSampling && runProgress in 1 until shotCount && samplingMillis >= 750)
                        ((samplingMillis * (shotCount - runProgress) / runProgress + 999) / 1000)
                    else null
                    kotlinx.coroutines.delay(150)
                }
            }
            var recoverySaved = false
            try {
                if (recovery != null) {
                    try {
                        withContext(Dispatchers.IO) { simulationRecovery.save(recovery) }
                        recoverySaved = true
                    } catch (_: java.io.IOException) {
                        storageMessage = "This run could not be saved for recovery."
                    }
                }
                result = withContext(Dispatchers.Default) {
                    val memoryBudget = LocalSimulator.workshopMemoryBudget(getApplication<Application>())
                    val systemSaver = getApplication<Application>()
                        .getSystemService(android.os.PowerManager::class.java)?.isPowerSaveMode == true
                    val saveBattery = preset == SimulationPreset.BATTERY_SAVING ||
                        (preset == SimulationPreset.BALANCED && systemSaver)
                    val cpuWorkers = if (saveBattery) 1 else preset.cpuWorkers
                    if (example == null) {
                        val workload = SimulationWorkload.describe(circuit, shotCount, selectedNoise, captureState)
                        val key = accelerationProfiles.key(selectedBackend, workload, truncation, cpuWorkers)
                        val target = if (selectedAcceleration == AccelerationMode.AUTO && !saveBattery) {
                            accelerationProfiles.choose(key, selectedBackend, workload,
                                minGpuSpeedup = if (preset == SimulationPreset.BALANCED) 1.2 else 1.0)
                        } else selectedTarget
                        LocalCrashReport.setSimulationContext(getApplication<Application>(), selectedBackend, target)
                        val started = System.nanoTime()
                        LocalSimulator.run(circuit, selectedBackend, shotCount, selectedNoise,
                            seed, captureState, selection, cancellation, target, memoryBudget, truncation, cpuWorkers).also {
                            if (!hadPause.get()) accelerationProfiles.record(key, target, it, System.nanoTime() - started)
                        }
                    } else {
                        LocalCrashReport.setSimulationContext(getApplication<Application>(), selectedBackend, selectedTarget)
                        LocalSimulator.runExample(example, selectedBackend, shotCount, selectedNoise,
                            seed, captureState, parameters, selection, cancellation, selectedTarget, memoryBudget, truncation, cpuWorkers)
                    }
                }
                if (recoverySaved && !clearSimulationRecovery()) {
                    error = "Simulation finished, but its recovery record could not be cleared."
                }
            } catch (cancelled: kotlinx.coroutines.CancellationException) {
                throw cancelled
            } catch (_: LocalSimulator.SimulationMemoryException) {
                if (recoverySaved) clearSimulationRecovery()
                error = "Simulation memory allocation failed."
            } catch (_: SimulationCancelledException) {
                if (recoverySaved && cancelling) clearSimulationRecovery()
                error = "Simulation cancelled."
            } catch (failure: IllegalArgumentException) {
                if (recoverySaved) clearSimulationRecovery()
                error = failure.message ?: "This circuit could not be simulated."
            } catch (_: Exception) {
                error = "This circuit could not be simulated."
            } finally {
                monitor.cancel()
                LocalCrashReport.setSimulationContext(getApplication<Application>(), null, null)
                SimulationForegroundService.end(getApplication<Application>(), cancellation)
                cancellation.close()
                activeCancellation = null
                paused = false
                etaSeconds = null
                cancelling = false
                running = false
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun CircuitWorkshop(
    model: WorkshopModel,
    appearance: WorkshopAppearance,
    onAppearanceChanged: (WorkshopAppearance) -> Unit
) {
    val workspaceState = rememberSaveableStateHolder()
    var workspaceTab by rememberSaveable { mutableIntStateOf(0) }
    val defaultScroll = rememberScrollState()
    val circuitScroll = rememberScrollState()
    val gatesScroll = rememberScrollState()
    val resultsScroll = rememberScrollState()
    var gatesExpanded by rememberSaveable { mutableStateOf(true) }
    var tabletResultsExpanded by rememberSaveable { mutableStateOf(true) }
    var qasmOpen by rememberSaveable { mutableStateOf(false) }
    var qasmSource by rememberSaveable { mutableStateOf("") }
    var qasmError by rememberSaveable { mutableStateOf<String?>(null) }
    if (qasmOpen) {
        OpenQasmDialog(
            source = qasmSource,
            error = qasmError,
            onSourceChange = { qasmSource = it; qasmError = null },
            onCancel = { qasmOpen = false },
            onApply = {
                try {
                    model.updateDocument(OpenQasm.parse(qasmSource, model.document.title))
                    qasmOpen = false
                } catch (failure: QasmException) {
                    qasmError = failure.message
                }
            }
        )
    }
    val export = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json"),
        model::finishExport)
    val crashReportExport = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/zip"),
        model::finishCrashReportExport)
    val resultsExport = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/csv"),
        model::finishResultsExport)
    val importPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument(), model::readImport)
    val qasmImportPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument(), model::readQasmImport)
    val qasmExportPicker = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/x-qasm"),
        model::finishQasmExport)
    model.pendingImport?.let { imported ->
        AlertDialog(
            onDismissRequest = { model.closeImport(false) },
            title = { Text("Open circuit as a new draft?") },
            text = { Text("“${imported.title}” will open as a new draft. Save any current edits before opening.") },
            confirmButton = { TextButton(onClick = { model.closeImport(true) }) { Text("Open circuit") } },
            dismissButton = { TextButton(onClick = { model.closeImport(false) }) { Text("Cancel") } }
        )
    }
    model.library?.let { library ->
        AlertDialog(
            onDismissRequest = model::closeLibrary,
            title = { Text("Saved circuits") },
            text = {
                Column(Modifier.heightIn(max = 300.dp).verticalScroll(rememberScrollState())) {
                    if (library.isEmpty()) Text("No circuits saved on this device.")
                    library.forEach { saved ->
                        TextButton(onClick = { model.startDocument(saved.document, saved.id) }) {
                            Text(saved.document.title.ifBlank { "Untitled circuit" })
                        }
                    }
                }
            },
            confirmButton = { TextButton(onClick = model::closeLibrary) { Text("Close") } }
        )
    }
    var accountDialogOpen by rememberSaveable { mutableStateOf(false) }
    val signedIn = model.cloudAccount != null
    if (accountDialogOpen) CloudAccountDialog(model) { accountDialogOpen = false }
    if (model.cloudOpen && signedIn) CloudDialog(model)
    var selectedExample by rememberSaveable { mutableStateOf<AlgorithmExample?>(null) }
    val document = model.document
    val editable = !model.running && !model.storing
    val checkedBackend = model.backend
    val checkedShots = model.shots
    val checkedNoise = model.noise
    val seedValid = model.seedInput.isBlank() || model.seedInput.trim().toULongOrNull() != null
    var compatibility by remember(document, checkedBackend, checkedShots, checkedNoise) {
        mutableStateOf<String?>(null)
    }
    LaunchedEffect(document, checkedBackend, checkedShots, checkedNoise) {
        kotlinx.coroutines.delay(180)
        compatibility = withContext(Dispatchers.Default) {
            try {
                LocalSimulator.check(document, checkedBackend, checkedShots, checkedNoise)
                ""
            } catch (failure: IllegalArgumentException) {
                failure.message ?: "Unsupported circuit configuration."
            }
        }
    }
    var simulationOptionsOpen by rememberSaveable { mutableStateOf(false) }
    var noiseOptionsOpen by rememberSaveable { mutableStateOf(false) }
    var algorithmsOpen by rememberSaveable { mutableStateOf(false) }
    if (simulationOptionsOpen) {
        var vulkanStatus by remember { mutableStateOf<String?>(null) }
        LaunchedEffect(Unit) {
            if (BuildConfig.NATIVE_VULKAN_ENABLED)
                vulkanStatus = withContext(Dispatchers.Default) { LocalSimulator.vulkanStatus() }
        }
        val requiredBits = document.steps.maxOfOrNull {
            maxOf(it.condition?.bit ?: -1, if (it.gate == CircuitGate.MEASURE) it.recordedBit else -1) + 1
        } ?: 0
        val requiredQubits = document.steps.maxOfOrNull { (it.targets + it.controls).max() + 1 } ?: 1
        var qubitInput by rememberSaveable { mutableStateOf(document.qubits.toString()) }
        var bitInput by rememberSaveable { mutableStateOf(document.classicalBits?.toString()) }
        var shotInput by rememberSaveable { mutableStateOf(model.shots.toString()) }
        val displayedBits = bitInput ?: qubitInput
        val qubits = qubitInput.toIntOrNull()
        val bits = displayedBits.toIntOrNull()
        val shots = shotInput.toIntOrNull()?.takeIf { it in 1..100_000 }
        val mode = model.acceleration
        val stateRequested = model.includeState
        val previewShots = shots ?: checkedShots
        var runtimeLimit by remember(checkedBackend, previewShots, mode) { mutableIntStateOf(model.editorQubitLimit) }
        val minimumWidth = maxOf(requiredQubits, if (bitInput == null) requiredBits else 0)
        val validQubits = qubits != null && (qubits == document.qubits || qubits in minimumWidth..runtimeLimit)
        val validBits = bits != null && bits in requiredBits..CircuitDocument.MAX_CLASSICAL_BITS
        val candidate = if (validQubits && validBits) {
            document.copy(qubits = qubits, classicalBits = bits.takeIf { bitInput != null })
        } else null
        val workload = remember(candidate, shots, checkedNoise, stateRequested) {
            if (candidate != null && shots != null) {
                try {
                    SimulationWorkload.describe(candidate, shots, checkedNoise, stateRequested)
                } catch (_: IllegalArgumentException) {
                    null
                }
            } else null
        }
        val estimatedMemory = workload?.takeIf { it.width <= checkedBackend.maxQubits }?.let {
            val target = if (checkedBackend == SimulatorBackend.STATE_VECTOR) mode.target
                else ExecutionTarget.entries.first { candidate -> candidate.backend == checkedBackend }
            SimulationPlanner.estimateBytes(target, it)
        }
        var recommended by remember(candidate, shots, checkedNoise, stateRequested) {
            mutableStateOf<SimulatorBackend?>(null)
        }
        LaunchedEffect(checkedBackend, previewShots, mode) {
            runtimeLimit = withContext(Dispatchers.Default) {
                model.readRuntimeQubitLimit(checkedBackend, previewShots, mode)
            }
        }
        LaunchedEffect(candidate, shots, checkedNoise, stateRequested) {
            if (candidate != null && shots != null) {
                recommended = withContext(Dispatchers.Default) {
                    model.recommendEngine(candidate, shots, checkedNoise, stateRequested)
                }
            }
        }
        WorkshopOptionsDialog(
            "Simulation options",
            onClose = { simulationOptionsOpen = false },
            confirmEnabled = candidate != null && shots != null,
            onConfirm = {
                if (candidate != null && shots != null) {
                    if (editable && candidate != document) model.updateDocument(candidate)
                    if (editable && shots != checkedShots) model.setShotCount(shots)
                    simulationOptionsOpen = false
                }
            }
        ) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                SimulationNumberField("Qubits", qubitInput, editable, !validQubits, Modifier.weight(1f)) { qubitInput = it }
                SimulationNumberField("Bits", displayedBits, editable, !validBits, Modifier.weight(1f)) { bitInput = it }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Column(Modifier.weight(1f)) {
                    Text("Engine")
                    RadioChoice(model.backend, SimulatorBackend.entries, editable, { it.title }, model::setSimulator)
                }
                Column(Modifier.weight(1f)) {
                    Text("Acceleration")
                    RadioChoice(model.acceleration, AccelerationMode.entries, editable, { it.label }, model::setAcceleration)
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Simulation preset")
                    RadioChoice(model.simulationPreset, SimulationPreset.entries, editable, { it.label }, model::setSimulationPreset)
                }
                SimulationNumberField("Shots", shotInput, editable, shots == null, Modifier.weight(1f)) { shotInput = it }
            }
            if (!validQubits && minimumWidth <= runtimeLimit) Text("Enter $minimumWidth to $runtimeLimit qubits.")
            if (!validBits) Text("Enter $requiredBits to ${CircuitDocument.MAX_CLASSICAL_BITS} bits.")
            if (shots == null) Text("Enter 1 to 100,000 shots.")
            if (runtimeLimit < model.editorQubitLimit) {
                Text(if (runtimeLimit > 0) "Available memory fits up to $runtimeLimit qubits for these settings."
                    else "Available memory is too low for these settings.")
            }
            workload?.let { Text("${it.gates} steps · ${it.multiWireGates} multi-wire operations") }
            estimatedMemory?.let { Text("Estimated memory · ${(it + 1_048_575) / 1_048_576} MiB") }
            recommended?.takeIf { it != checkedBackend }?.let { Text("Recommended engine · ${it.title}") }
            if (model.backend == SimulatorBackend.MPS) {
                Text("MPS truncation tolerance")
                RadioChoice(model.mpsTruncation, listOf(0.0, 1e-12, 1e-9, 1e-6), editable,
                    { if (it == 0.0) "Zero tolerance (bond cap still applies)" else it.toString() }, model::updateMpsTruncation)
            }
            when (model.acceleration) {
                AccelerationMode.GLES -> if (!BuildConfig.NATIVE_GPU_ENABLED) Text("OpenGL ES is unavailable in this build.") else Unit
                AccelerationMode.VULKAN -> if (!BuildConfig.NATIVE_VULKAN_ENABLED) {
                    Text("Vulkan is unavailable in this build.")
                } else {
                    vulkanStatus?.takeUnless { it.startsWith("Vulkan compute available") }?.let { Text(it) }
                }
                AccelerationMode.AUTO -> Text("Auto compares previous runs for similar circuits on this device.")
                AccelerationMode.OFF -> Unit
            }
            LabeledSwitch("Run in background", model.runInBackground, editable) { model.runInBackground = it }
            if (model.simulationPreset == SimulationPreset.BATTERY_SAVING)
                Text("Uses one CPU worker and keeps Auto on CPU.")
            OutlinedTextField(
                value = model.seedInput, onValueChange = model::updateSeed, enabled = editable,
                label = { Text("Random seed (optional)") }, singleLine = true,
                isError = model.seedInput.isNotBlank() && model.seedInput.trim().toULongOrNull() == null,
                modifier = Modifier.fillMaxWidth(),
                keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(
                    keyboardType = androidx.compose.ui.text.input.KeyboardType.Number
                ),
                supportingText = {
                    if (model.seedInput.isNotBlank() && model.seedInput.trim().toULongOrNull() == null)
                        Text("Enter a whole number from 0 to 18446744073709551615.")
                }
            )
            LabeledSwitch("Include state data", model.includeState, editable, model::updateStateCapture)
            if (model.includeState) {
                OutlinedTextField(model.retainedQubits, model::setRetainedInput,
                    enabled = editable, singleLine = true, modifier = Modifier.fillMaxWidth(),
                    label = { Text("Retained qubits (optional)") },
                    supportingText = { Text("Up to four indices in basis order. Leave blank for the full state.") })
                OutlinedTextField(model.measurementBranch, model::setBranchInput,
                    enabled = editable, singleLine = true, modifier = Modifier.fillMaxWidth(),
                    label = { Text("Measurement branch (optional)") },
                    supportingText = { Text("Enter one bit per measurement in execution order, such as 010.") })
            }
        }
    }
    if (noiseOptionsOpen) {
        WorkshopOptionsDialog("Noise options", onClose = { noiseOptionsOpen = false }) {
            NoiseControls(model.noise, model.backend,
                editable, model::updateNoise)
        }
    }
    val algorithmInputs = rememberSaveableStateHolder()
    if (algorithmsOpen) {
        WorkshopOptionsDialog("Algorithms", onClose = { algorithmsOpen = false }) {
            var analysis by rememberSaveable { mutableStateOf<AlgorithmAnalysis?>(null) }
            RadioChoice(selectedExample, AlgorithmExample.entries, editable,
                { it?.title ?: "Choose an algorithm example" }, { selectedExample = it; analysis = null })
            Choice(analysis?.title ?: "Analysis algorithms", AlgorithmAnalysis.entries, editable,
                { it.title }, { analysis = it; selectedExample = null })
            analysis?.let { example ->
                algorithmInputs.SaveableStateProvider("analysis-" + example.id) {
                    AlgorithmAnalysisControls(example, editable, model.seedInput.trim().toULongOrNull(), seedValid)
                }
            }
            selectedExample?.let { example ->
                algorithmInputs.SaveableStateProvider(example.name) {
                    AlgorithmControls(example, editable, editable && seedValid,
                        { values ->
                            model.run(example, values)
                            if (model.running) algorithmsOpen = false
                        },
                        { values ->
                            model.loadExample(example, values)
                            if (model.error == null) algorithmsOpen = false
                        })
                }
            }
            model.error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
        }
    }
    var saveTarget by rememberSaveable { mutableStateOf<Boolean?>(null) }
    var saveName by rememberSaveable { mutableStateOf("") }
    saveTarget?.let { cloud ->
        AlertDialog(
            onDismissRequest = { saveTarget = null },
            title = { Text(if (cloud) "Save circuit on cloud" else "Save circuit") },
            text = {
                OutlinedTextField(
                    value = saveName,
                    onValueChange = { saveName = it },
                    label = { Text("Circuit name") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
            },
            confirmButton = {
                TextButton(
                    enabled = saveName.isNotBlank(),
                    onClick = {
                        saveTarget = null
                        if (cloud) {
                            model.saveToCloud(saveName.trim())
                        } else {
                            model.saveCircuit(saveName.trim())
                        }
                    }
                ) { Text("Save") }
            },
            dismissButton = { TextButton(onClick = { saveTarget = null }) { Text("Cancel") } }
        )
    }
    val circuitPanel: @Composable () -> Unit = {
        WorkshopPanel("Circuit editor", actions = {
            Row(horizontalArrangement = Arrangement.spacedBy(4.dp), verticalAlignment = Alignment.CenterVertically) {
                WorkshopGraphicButton(R.drawable.workshop_noise, R.drawable.workshop_noise_dark, "Noise options", editable) { noiseOptionsOpen = true }
                WorkshopGraphicButton(R.drawable.workshop_simulation, R.drawable.workshop_simulation_dark, "Simulation options", editable) { simulationOptionsOpen = true }
                if (model.running) {
                    WorkshopGraphicButton(
                        icon = if (model.paused) R.drawable.workshop_run else R.drawable.workshop_pause,
                        darkIcon = if (model.paused) R.drawable.workshop_run_dark else R.drawable.workshop_pause_dark,
                        label = if (model.paused) "Resume" else "Pause",
                        enabled = !model.cancelling,
                        onClick = model::togglePause
                    )
                    WorkshopGraphicButton(
                        icon = R.drawable.workshop_cancel,
                        darkIcon = R.drawable.workshop_cancel_dark,
                        label = if (model.cancelling) "Cancelling…" else "Cancel run",
                        enabled = !model.cancelling,
                        onClick = model::cancelRun
                    )
                } else {
                    WorkshopGraphicButton(R.drawable.workshop_run, R.drawable.workshop_run_dark, "Run simulation",
                        editable && seedValid && compatibility == "") { model.run() }
                }
            }
        }) {
            if (model.running) {
                val progress = model.runProgress
                val label = when (progress) {
                    -1 -> "Preparing circuit…"
                    -2 -> "Evolving quantum state…"
                    -3 -> "Preparing results…"
                    else -> "Sampling shots · ${progress.coerceAtMost(model.shots)} of ${model.shots}"
                }
                Text(if (model.paused) "Pause requested · $label" else label,
                    Modifier.semantics { liveRegion = LiveRegionMode.Polite })
                model.etaSeconds?.let { Text("Estimated sampling time left · $it s") }
                if (progress < 0) LinearProgressIndicator(Modifier.fillMaxWidth())
                else LinearProgressIndicator(
                    progress = { (progress.toFloat() / model.shots).coerceIn(0f, 1f) },
                    modifier = Modifier.fillMaxWidth()
                )
            }
            compatibility?.takeIf { it.isNotEmpty() }?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            model.error?.let {
                Text(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite }, color = MaterialTheme.colorScheme.error)
            }
            CircuitDiagram(document, editable, model::move)
        }
    }
    val sequencePanel: @Composable () -> Unit = {
        WorkshopPanel("Gate sequence") {
            if (document.steps.isEmpty()) Text("No operations yet.")
            if (document.steps.isNotEmpty()) {
                val pageSize = 32
                var stepListPage by rememberSaveable { mutableIntStateOf(0) }
                val lastPage = document.steps.lastIndex / pageSize
                val page = stepListPage.coerceAtMost(lastPage)
                val start = page * pageSize
                val end = minOf(start + pageSize, document.steps.size)
                if (lastPage > 0) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text("Operations ${start + 1}–$end of ${document.steps.size}", Modifier.weight(1f))
                        TextButton(onClick = { stepListPage = page - 1 }, enabled = page > 0) { Text("Previous") }
                        TextButton(onClick = { stepListPage = page + 1 }, enabled = page < lastPage) { Text("Next") }
                    }
                }
                for (index in start until end) {
                    val step = document.steps[index]
                    GateSequenceRow(
                        index, step, editable, document.steps.lastIndex, model::move, model::remove
                    )
                }
            }
        }
    }
    val resultsPanel: @Composable () -> Unit = {
        if (model.result == null) {
            WorkshopPanel("Results") {
                Text(if (model.running) "Running simulation…" else "Run the circuit to see measurement probabilities.")
            }
        }
        model.result?.let { result ->
            WorkshopPanel("Results") {
                val accelerationUsed = when {
                    result.usedVulkan -> "Vulkan"
                    result.usedGpu -> "OpenGL ES"
                    else -> "CPU"
                }
                Text("Engine used · ${model.backend.title}")
                Text("Acceleration used · $accelerationUsed")
                result.gpuFallbackReason?.let { Text("GPU fallback · $it") }
                Text("Simulation time · ${result.elapsedMillis} ms")
                if (result.elapsedMillis > 0)
                    Text("Average throughput · ${result.shots * 1000L / result.elapsedMillis} shots/s")
                result.peakProcessKiB?.let { Text("App peak RAM · ${(it + 1023) / 1024} MiB") }
                result.estimatedBytes?.let { Text("Estimated memory · ${(it + 1_048_575) / 1_048_576} MiB") }
                var view by remember(result) { mutableStateOf(ResultView.MEASUREMENTS) }
                ResultViewSelector(view) { view = it }
                if (view != ResultView.MEASUREMENTS) {
                    val state = result.state
                    if (state != null) {
                        QuantumStateView(state, view)
                    } else {
                        Text(result.stateUnavailable ?: "Enable Include state data and run the circuit to open this view.")
                    }
                } else {
                    result.example?.let { Text(it.title, style = MaterialTheme.typography.titleMedium) }
                    result.algorithmSummary?.let { summary ->
                        Text(summary.label, style = MaterialTheme.typography.titleSmall)
                        Text(summary.value, style = MaterialTheme.typography.titleLarge)
                        Text(summary.detail, style = MaterialTheme.typography.bodySmall)
                    }
                    val counts = result.outcomes.associate { it.bits to it.count }
                    val exact = result.exactProbabilities.orEmpty()
                    ProbabilityOverview(counts, exact, result.shots)
                    Text("${result.shots} shots · ${result.elapsedMillis} ms · Seed ${result.seed}", style = MaterialTheme.typography.bodySmall)
                    TextButton(onClick = { model.updateSeed(result.seed) }, enabled = editable) {
                        Text("Reuse seed")
                    }
                    result.peakBondDimension?.let { peak ->
                        Text("Peak MPS bond: $peak · Mean discarded weight: ${result.discardedWeight}",
                            style = MaterialTheme.typography.bodySmall)
                    }
                    result.peakMpsBytes?.let { bytes ->
                        Text("Largest sampled MPS storage: $bytes bytes", style = MaterialTheme.typography.bodySmall)
                    }
                    result.stabilizerDiagnostics?.let { diagnostic ->
                        Text("Stabilizer tableau: ${diagnostic.tableauBytes} bytes",
                            style = MaterialTheme.typography.bodySmall)
                        Text("Quantum measurements: ${diagnostic.randomMeasurements} random, " +
                            "${diagnostic.deterministicMeasurements} deterministic",
                            style = MaterialTheme.typography.bodySmall)
                    }
                    if (result.omittedOutcomes > 0) {
                        Text("${result.omittedOutcomes} other outcomes · ${result.omittedShots} shots",
                            style = MaterialTheme.typography.bodySmall)
                    }
                    val labels = (counts.keys + exact.keys).sorted()
                    var expanded by remember(result) { mutableStateOf(false) }
                    for (bits in labels.take(if (expanded) labels.size else 24)) {
                        val outcome = Outcome(bits, counts[bits] ?: 0)
                        val proportion = outcome.count.toFloat() / result.shots
                        Row(verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                            Text(outcome.bits, style = ScientificTypography.Numeric, modifier = if (bits.length > 12) Modifier.weight(2f) else Modifier)
                            LinearProgressIndicator(progress = { proportion }, modifier = Modifier.weight(1f),
                                color = VisualizationColors.Probability, trackColor = ApplicationColors.Divider)
                            Column(horizontalAlignment = Alignment.End) {
                                Text("${outcome.count} shots")
                                exact[bits]?.let { probability ->
                                    val percent = java.text.NumberFormat.getPercentInstance().apply {
                                        maximumFractionDigits = 2
                                    }.format(probability)
                                    Text("$percent exact", style = MaterialTheme.typography.bodySmall)
                                }
                            }
                        }
                    }
                    if (labels.size > 24) {
                        TextButton(onClick = { expanded = !expanded }) {
                            Text(if (expanded) "Show fewer outcomes" else "Show all ${labels.size} listed outcomes")
                        }
                    }
                    val explicit = result.classicalReadout
                    Text(
                        if (explicit) "The rightmost bit is c0. Unmeasured bits stay at 0."
                        else "The rightmost bit is q0.",
                        style = MaterialTheme.typography.bodySmall
                    )
                }
            }
        }
    }
    Surface(color = MaterialTheme.colorScheme.background) {
        BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
            val configuration = LocalConfiguration.current
            val portrait = configuration.orientation != Configuration.ORIENTATION_LANDSCAPE
            val compactLandscape = !portrait && configuration.screenHeightDp < 500
            val sideBySide = maxWidth >= 840.dp && !compactLandscape && !portrait
            val padding = if (sideBySide) 24.dp else 14.dp
            val compactBar = maxWidth < 480.dp
            val barPadding = if (compactBar) 6.dp else padding
            val actionPadding = PaddingValues(horizontal = if (compactBar) 2.dp else 6.dp)
            val titleTextSize = if (maxWidth < 360.dp) 19.sp else if (compactBar) 20.sp else 24.sp
            val actionTextSize = if (maxWidth < 360.dp) 11.sp else if (compactBar) 12.sp else 14.sp
            Column(Modifier.fillMaxSize()) {
                Row(
                    Modifier.fillMaxWidth().background(MaterialTheme.colorScheme.surface)
                        .padding(horizontal = barPadding, vertical = 2.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text("Qubitica", Modifier.padding(end = if (compactBar) 4.dp else 8.dp).semantics { heading() },
                        style = MaterialTheme.typography.titleLarge, fontSize = titleTextSize,
                        fontWeight = FontWeight.Bold, maxLines = 1, softWrap = false)
                    val topBarColors = ButtonDefaults.textButtonColors(contentColor = ApplicationColors.SecondaryText)
                    Row(
                        Modifier.weight(1f),
                        horizontalArrangement = Arrangement.End,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        TextButton(onClick = {
                            qasmError = null
                            qasmSource = try {
                                OpenQasm.generate(document)
                            } catch (failure: IllegalArgumentException) {
                                qasmError = failure.message
                                ""
                            }
                            qasmOpen = true
                        }, modifier = Modifier.weight(1f, fill = false), enabled = editable, colors = topBarColors,
                            contentPadding = actionPadding) {
                            Text("QASM 3 Editor", fontSize = actionTextSize, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        WorkshopGraphicButton(R.drawable.workshop_algorithm, R.drawable.workshop_algorithm_dark,
                            "Algorithm", editable) { algorithmsOpen = true }
                        var fileMenuOpen by remember { mutableStateOf(false) }
                        Box {
                            WorkshopGraphicButton(R.drawable.workshop_file, R.drawable.workshop_file_dark,
                                "File", editable) { fileMenuOpen = true }
                            DropdownMenu(expanded = fileMenuOpen, onDismissRequest = { fileMenuOpen = false }) {
                                val actions = buildList<Pair<String, () -> Unit>> {
                                    add("New Circuit" to { model.startDocument(CircuitDocument()) })
                                    add("Save Circuit" to { saveName = document.title; saveTarget = false })
                                    add("Load Circuit" to model::browseCircuits)
                                    if (signedIn) {
                                        add("Save Circuit(Cloud)" to { saveName = document.title; saveTarget = true })
                                        add("Load Circuit(Cloud)" to model::openCloud)
                                    }
                                    add("Import Circuit" to { importPicker.launch(arrayOf("application/json", "application/octet-stream")) })
                                    add("Export Circuit" to { export.launch(model.prepareExport()) })
                                    add("Import .qasm" to { qasmImportPicker.launch(arrayOf("*/*")) })
                                    add("Export .qasm" to { model.prepareQasmExport()?.let(qasmExportPicker::launch) })
                                    add("Export Simulation Results" to { model.prepareResultsExport()?.let(resultsExport::launch) })
                                    if (android.os.Build.VERSION.SDK_INT >= 30) {
                                        add("Export Local Crash Report" to { crashReportExport.launch("qubitica-crash-report.zip") })
                                    }
                                    add("Restore Interrupted Run" to model::restoreInterruptedSimulation)
                                }
                                actions.forEach { (label, action) ->
                                    DropdownMenuItem(text = { Text(label) },
                                        enabled = label != "Export Simulation Results" || model.result != null, onClick = {
                                        fileMenuOpen = false
                                        action()
                                    })
                                }
                            }
                        }
                        WorkshopAppearanceButton(appearance, onAppearanceChanged)
                        WorkshopGraphicButton(
                            icon = if (signedIn) R.drawable.workshop_signout else R.drawable.workshop_signin,
                            darkIcon = if (signedIn) R.drawable.workshop_signout_dark else R.drawable.workshop_signin_dark,
                            label = if (signedIn) "Sign out" else "Sign in / up",
                            enabled = editable
                        ) {
                            if (signedIn) model.signOutCloud() else accountDialogOpen = true
                        }
                    }
                }
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                Column(
                    Modifier.weight(1f).fillMaxWidth().verticalScroll(
                        if (!compactLandscape) defaultScroll else when (workspaceTab) {
                            0 -> circuitScroll
                            1 -> gatesScroll
                            else -> resultsScroll
                        }
                    )
                        .padding(horizontal = padding, vertical = 10.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp)
                ) {
                    model.storageMessage?.let {
                        Text(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite })
                    }
                    val gates: @Composable () -> Unit = {
                        WorkshopPanel("Add an operation", actions = {
                            if (!compactLandscape) TextButton(onClick = { gatesExpanded = !gatesExpanded }) {
                                Text(if (gatesExpanded) "Hide gates" else "Show gates")
                            }
                        }) {
                            AnimatedVisibility(visible = compactLandscape || gatesExpanded) {
                                workspaceState.SaveableStateProvider("gates") {
                                    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                                        GateEditor(document, editable, model.editorQubitLimit,
                                            onResize = { model.updateDocument(document.copy(qubits = it)) },
                                            onAdd = model::add)
                                    }
                                }
                            }
                        }
                    }
                    val circuit: @Composable () -> Unit = {
                        workspaceState.SaveableStateProvider("circuit") {
                            Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
                                circuitPanel()
                                sequencePanel()
                            }
                        }
                    }
                    val results: @Composable () -> Unit = {
                        workspaceState.SaveableStateProvider("results") { resultsPanel() }
                    }
                    if (compactLandscape) {
                        when (workspaceTab) {
                            0 -> circuit()
                            1 -> gates()
                            else -> results()
                        }
                    } else if (sideBySide) {
                        Row(horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                            Column(Modifier.weight(1.55f), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                                circuit()
                                gates()
                            }
                            Column(Modifier.weight(1f)) {
                                TextButton(onClick = { tabletResultsExpanded = !tabletResultsExpanded }) {
                                    Text(if (tabletResultsExpanded) "Hide results" else "Show results")
                                }
                                AnimatedVisibility(tabletResultsExpanded) { results() }
                            }
                        }
                    } else if (portrait) {
                        circuit()
                        gates()
                        results()
                    } else {
                        circuit()
                        results()
                        gates()
                    }
                }
                if (compactLandscape) {
                    PrimaryTabRow(selectedTabIndex = workspaceTab) {
                        listOf("Circuit", "Gates", "Results").forEachIndexed { index, label ->
                            Tab(selected = index == workspaceTab, onClick = { workspaceTab = index },
                                text = { Text(label) })
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun AlgorithmControls(
    example: AlgorithmExample, editable: Boolean, canRun: Boolean,
    run: (List<Double>) -> Unit, load: (List<Double>) -> Unit
) {
    var inputs by rememberSaveable {
        mutableStateOf(ArrayList(example.parameters.map { it.display(it.default) }))
    }
    val values = inputs.map { it.trim().toDoubleOrNull() ?: Double.NaN }
    val problem = example.problem(values)
    Text(example.description, style = MaterialTheme.typography.bodySmall)
    example.parameters.forEachIndexed { index, parameter ->
        val choices = parameter.choices
        val update: (String) -> Unit = { value ->
            inputs = ArrayList(inputs).apply { set(index, value) }
        }
        if (choices.isNotEmpty()) {
            val selected = choices[values[index].toInt()].orEmpty()
            Choice("${parameter.label}: $selected", choices.keys.toList(), editable,
                { choices.getValue(it) }, { update(it.toString()) })
        } else {
            OutlinedTextField(inputs[index], update, enabled = editable, singleLine = true,
                label = { Text(parameter.label) }, isError = !parameter.valid(values[index]),
                modifier = Modifier.fillMaxWidth())
        }
    }
    problem?.let { Text(it, color = MaterialTheme.colorScheme.error) }
    WorkshopButton(onClick = { run(values) }, enabled = canRun && problem == null) { Text("Run example") }
    WorkshopOutlinedButton(onClick = { load(values) }, enabled = editable && problem == null) { Text("Load editable circuit") }
}

@Composable
private fun OpenQasmDialog(
    source: String, error: String?, onSourceChange: (String) -> Unit,
    onCancel: () -> Unit, onApply: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text("OpenQASM 3") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = source,
                    onValueChange = { if (it.length <= OpenQasm.MAX_SOURCE_LENGTH) onSourceChange(it) },
                    label = { Text("Circuit source") },
                    minLines = 5, maxLines = 12,
                    textStyle = ScientificTypography.Code,
                    isError = error != null,
                    modifier = Modifier.fillMaxWidth()
                )
                error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            }
        },
        confirmButton = { TextButton(onClick = onApply) { Text("Apply circuit") } },
        dismissButton = { TextButton(onClick = onCancel) { Text("Cancel") } }
    )
}

@Composable
internal fun LabeledSwitch(label: String, checked: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(
            value = checked, enabled = enabled, role = Role.Switch, onValueChange = onChange),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(label, Modifier.weight(1f))
        Switch(checked = checked, onCheckedChange = null, enabled = enabled)
    }
}

@Composable
private fun WorkshopPanel(
    title: String,
    actions: (@Composable () -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit
) {
    OutlinedCard(
        modifier = Modifier.fillMaxWidth(),
        shape = ComponentDimensions.Panel,
        border = BorderStroke(ComponentDimensions.Border, ApplicationColors.Border),
        colors = CardDefaults.outlinedCardColors(containerColor = MaterialTheme.colorScheme.surface)
    ) {
        Column(Modifier.fillMaxWidth().padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(title, modifier = Modifier.weight(1f).semantics { heading() }, style = MaterialTheme.typography.titleLarge)
                actions?.invoke()
            }
            content()
        }
    }
}

@Composable
private fun CircuitDiagram(document: CircuitDocument, editable: Boolean, onMove: (Int, Int) -> Unit) {
    val cellHeight = 48.dp
    val spacing = 56.dp
    var dragging by remember(document.steps) { mutableIntStateOf(-1) }
    var selectedStep by remember(document.steps) { mutableIntStateOf(-1) }
    val wirePageSize = 10
    val stepPageSize = 16
    val wirePages = (document.qubits + wirePageSize - 1) / wirePageSize
    val stepPages = maxOf(1, (document.steps.size + stepPageSize - 1) / stepPageSize)
    var wirePage by rememberSaveable { mutableIntStateOf(0) }
    var stepPage by rememberSaveable { mutableIntStateOf(0) }
    val currentWirePage = wirePage.coerceIn(0, wirePages - 1)
    val currentStepPage = stepPage.coerceIn(0, stepPages - 1)
    val firstStep = currentStepPage * stepPageSize
    val visibleSteps = document.steps.drop(firstStep).take(stepPageSize)
    val columnWidths = visibleSteps.map { maxOf(spacing, (it.gate.diagramLabel().length * 9 + 20).dp) }
    val density = LocalDensity.current
    val columnCenters = remember(columnWidths, density) {
        var start = 0f
        columnWidths.map { width ->
            val pixels = with(density) { width.toPx() }
            (start + pixels / 2).also { start += pixels }
        }
    }
    val wires = currentWirePage * wirePageSize until minOf(document.qubits, (currentWirePage + 1) * wirePageSize)
    if (wirePages > 1) {
        Choice("Qubits ${wires.first}–${wires.last}", (0 until wirePages).toList(), true,
            { page -> "${page * wirePageSize}–${minOf(document.qubits, (page + 1) * wirePageSize) - 1}" },
            { wirePage = it })
    }
    if (stepPages > 1) {
        Choice("Step page ${currentStepPage + 1} of $stepPages", (0 until stepPages).toList(), true,
            { page -> "Steps ${page * stepPageSize + 1}–${minOf(document.steps.size, (page + 1) * stepPageSize)}" },
            { stepPage = it })
    }
    Row(Modifier.fillMaxWidth()
        .border(ComponentDimensions.Border, ApplicationColors.Border, ComponentDimensions.Control)
        .background(CircuitColors.Canvas, ComponentDimensions.Control)
        .padding(6.dp).horizontalScroll(rememberScrollState())) {
        Column {
            wires.forEach { qubit ->
                Box(Modifier.size(64.dp, cellHeight), contentAlignment = Alignment.CenterStart) {
                    Text("q$qubit |0⟩", style = ScientificTypography.Wire, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
        if (document.steps.isEmpty()) {
            Text("Add a gate to start building.", Modifier.align(Alignment.CenterVertically))
        }
        visibleSteps.forEachIndexed { index, step ->
            val stepIndex = firstStep + index
            val colors = GateColorRegistry.colors(step.gate)
            val label = step.gate.diagramLabel()
            val columnWidth = columnWidths[index]
            val columnHighlight by animateColorAsState(
                if (dragging == stepIndex || selectedStep == stepIndex) MaterialTheme.colorScheme.primaryContainer
                else androidx.compose.ui.graphics.Color.Transparent,
                label = "Circuit step highlight"
            )
            Column {
                wires.forEach { qubit ->
                    Box(Modifier.size(columnWidth, cellHeight).background(columnHighlight), contentAlignment = Alignment.Center) {
                        Box(Modifier.align(Alignment.CenterEnd).width(1.dp).fillMaxHeight().background(CircuitColors.Grid))
                        Box(Modifier.fillMaxWidth().height(1.dp).background(CircuitColors.QuantumWire))
                        val linked = (step.targets + step.controls)
                        val control = qubit in step.controls
                        if (linked.size > 1) {
                            val near = linked.min()
                            val far = linked.max()
                            if (qubit in near until far) {
                                Box(Modifier.align(Alignment.BottomCenter).width(2.dp).height(cellHeight / 2)
                                    .background(CircuitColors.QuantumWire))
                            }
                            if (qubit in (near + 1)..far) {
                                Box(Modifier.align(Alignment.TopCenter).width(2.dp).height(cellHeight / 2)
                                    .background(CircuitColors.QuantumWire))
                            }
                        }
                        when {
                            control -> Box(Modifier.size(ComponentDimensions.ControlDot)
                                .background(colors.foreground, androidx.compose.foundation.shape.CircleShape)
                                .semantics { contentDescription = "${step.gate.id}, control q$qubit" })
                            qubit in step.targets -> {
                                val symbol = when (step.gate) {
                                    CircuitGate.CX, CircuitGate.CCX, CircuitGate.MCX -> "⊕"
                                    CircuitGate.SWAP, CircuitGate.CSWAP -> "×"
                                    else -> label
                                }
                                GateTile(symbol, colors, selectedStep == stepIndex,
                                    "${step.gate.id}, target q$qubit", modifier = if (editable) Modifier.pointerInput(
                                        document.steps, stepIndex, columnCenters
                                    ) {
                                        var distance = 0f
                                        detectDragGesturesAfterLongPress(
                                            onDragStart = { distance = 0f; dragging = stepIndex },
                                            onDragCancel = { dragging = -1 },
                                            onDragEnd = {
                                                dragging = -1
                                                val drop = columnCenters[index] + distance
                                                val nearest = columnCenters.indices.minBy { kotlin.math.abs(columnCenters[it] - drop) }
                                                val destination = firstStep + nearest
                                                if (destination != stepIndex) onMove(stepIndex, destination)
                                            }
                                        ) { change, amount ->
                                            change.consume()
                                            distance += amount.x
                                        }
                                    } else Modifier) {
                                    selectedStep = if (selectedStep == stepIndex) -1 else stepIndex
                                }
                                if (step.condition != null) {
                                    Box(Modifier.align(Alignment.BottomEnd).size(6.dp)
                                        .background(GateColorRegistry.Condition.foreground,
                                            androidx.compose.foundation.shape.CircleShape)
                                        .semantics { contentDescription = "Classically conditioned" })
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

private fun CircuitGate.diagramLabel() = when (this) {
    CircuitGate.MEASURE -> "M"
    CircuitGate.RESET -> "|0⟩"
    CircuitGate.SDG -> "S†"
    CircuitGate.TDG -> "T†"
    CircuitGate.SXDG -> "SX†"
    CircuitGate.SQRT_X -> "√X"
    CircuitGate.SQRT_X_DG -> "√X†"
    CircuitGate.SQRT_Y -> "√Y"
    CircuitGate.SQRT_Y_DG -> "√Y†"
    CircuitGate.SQRT_Z -> "√Z"
    CircuitGate.SQRT_SWAP -> "√SWAP"
    CircuitGate.SQRT_SWAP_DG -> "√SWAP†"
    CircuitGate.ISWAP_DG -> "iSWAP†"
    CircuitGate.SQRT_ISWAP -> "√iSWAP"
    CircuitGate.SQRT_ISWAP_DG -> "√iSWAP†"
    CircuitGate.INVERSE_QFT -> "QFT†"
    else -> id
}

@Composable
internal fun GateEditor(
    document: CircuitDocument,
    editable: Boolean,
    maxQubits: Int,
    onResize: (Int) -> Unit,
    onAdd: (CircuitStep) -> Unit
) {
    var gate by rememberSaveable { mutableStateOf(CircuitGate.H) }
    var targetChoice by rememberSaveable { mutableIntStateOf(0) }
    var controlChoice by rememberSaveable { mutableIntStateOf(1) }
    var conditional by rememberSaveable { mutableStateOf(false) }
    var conditionBit by rememberSaveable { mutableIntStateOf(0) }
    var conditionValue by rememberSaveable { mutableStateOf(true) }
    var secondControlChoice by rememberSaveable { mutableIntStateOf(2) }
    var secondChoice by rememberSaveable { mutableIntStateOf(1) }
    var measurementChoice by rememberSaveable { mutableIntStateOf(-1) }
    var targetRegisterInput by rememberSaveable { mutableStateOf("") }
    var extraControlInput by rememberSaveable { mutableStateOf("") }
    var markedInput by rememberSaveable { mutableStateOf("") }
    var axisInput by rememberSaveable { mutableStateOf("1:0,0:0") }
    var extraAngleInput by rememberSaveable { mutableStateOf("") }
    var angleInput by rememberSaveable { mutableStateOf("1.5707963267948966") }
    val allowedWires = (0 until document.qubits).toList()
    val register = if (gate.extraTargetsAllowed) targetRegisterInput.parseTargetRegister() else emptyList()
    val registerWidth = gate.editorTargetCount
    val wireLimit = maxOf(document.qubits, maxQubits)
    val neededQubits = register?.maxOrNull()?.let { if (it in 0 until maxQubits) it + 1 else null }
    val registerProblem = if (gate.extraTargetsAllowed) when {
        register.isNullOrEmpty() -> "Enter qubits in order, for example q0, q1, q2."
        register.any { it !in 0 until wireLimit } -> "Qubit indices must be between 0 and ${wireLimit - 1}."
        register.distinct().size != register.size -> "Each target qubit must be different."
        gate.minExtraTargets > 0 && register.size != registerWidth ->
            "${gate.id} requires exactly $registerWidth target qubits."
        gate == CircuitGate.COMPARATOR && (register.size < 3 || register.size % 2 == 0) ->
            "Comparator requires two equal-width registers and one output qubit, for example q0, q1, q2."
        (gate == CircuitGate.ADDER || gate == CircuitGate.SUBTRACTOR) && register.size % 2 != 0 ->
            "${gate.id} requires two equal-width registers, for example q0, q1."
        gate == CircuitGate.BOOLEAN_ORACLE && register.size < 2 -> "BooleanOracle requires an input qubit and an output qubit."
        else -> null
    } else null
    val canResize = registerProblem == null && neededQubits != null && neededQubits > document.qubits
    val registerError = registerProblem ?: if (canResize) "This target register needs $neededQubits circuit qubits." else null
    val target = register?.firstOrNull() ?: targetChoice.coerceIn(0, document.qubits - 1)
    val controls = allowedWires.filter { it != target }
    val second = when {
        !gate.usesSecondTarget -> null
        gate.extraTargetsAllowed -> register?.getOrNull(1)
        else -> secondChoice.takeIf { it in controls } ?: controls.firstOrNull()
    }
    val validControls = controls.filter { it != second }
    val control = if (gate.usesControl) controlChoice.takeIf { it in validControls } ?: validControls.firstOrNull() else null
    val validSecondControls = validControls.filter { it != control }
    val secondControl = if (gate.usesSecondControl)
        secondControlChoice.takeIf { it in validSecondControls } ?: validSecondControls.firstOrNull() else null
    val angle = angleInput.toDoubleOrNull()?.takeIf { it.isFinite() }
    val classicalWires = (0 until document.classicalWidth).toList()
    val measurementBit = measurementChoice.takeIf { it in classicalWires }
        ?: target.takeIf { it in classicalWires } ?: classicalWires.firstOrNull()
    val currentBit = conditionBit.takeIf { it in classicalWires }
    val canApplyCondition = gate != CircuitGate.MEASURE && classicalWires.isNotEmpty()
    val extraTargets = register.orEmpty().drop(if (gate.usesSecondTarget) 2 else 1)
    val extraControls = if (gate.extraControlsAllowed) extraControlInput.parseTargetRegister() else emptyList()
    val extraAngles = if (gate.extraAngleCount > 0) extraAngleInput.parseList(String::toDoubleOrNull) else emptyList()
    val marked = if (gate.usesMarkedInputs) markedInput.parseList(String::toIntOrNull) else emptyList()
    val axis = if (gate.usesReflectionAxis) axisInput.parseList { entry ->
        val pair = entry.split(':')
        val real = pair.getOrNull(0)?.trim()?.toDoubleOrNull()
        val imaginary = pair.getOrNull(1)?.trim()?.toDoubleOrNull()
        if (pair.size == 2 && real != null && imaginary != null) ComplexStateValue(real, imaginary) else null
    } else emptyList()
    val minimumWires = registerWidth + (if (gate.usesControl) 1 else 0) +
        (if (gate.usesSecondControl) 1 else 0)
    val inputProblem = when {
        registerError != null -> registerError
        document.qubits < minimumWires -> "${gate.id} requires at least $minimumWires qubits."
        gate.usesAngle && angle == null -> "Enter a finite gate parameter."
        extraAngles == null || extraAngles.size != gate.extraAngleCount || extraAngles.any { !it.isFinite() } ->
            "Enter exactly ${gate.extraAngleCount} additional finite parameters."
        (gate == CircuitGate.BRAID || gate == CircuitGate.ANYON_BRAID) && angle != 1.0 && angle != 2.0 ->
            "The braid generator must be 1 or 2."
        gate == CircuitGate.MAJORANA_BRAID && angle != null &&
            (angle < 0 || angle >= 2 * register.orEmpty().size - 1 || angle != kotlin.math.floor(angle)) ->
            "Enter a valid adjacent Majorana pair index for this register."
        gate in setOf(CircuitGate.BRAID, CircuitGate.ANYON_BRAID, CircuitGate.MAJORANA_BRAID) &&
            extraAngles.single() !in listOf(-1.0, 1.0) -> "The braid direction must be 1 or -1."
        extraControls == null || (listOfNotNull(target, second, control, secondControl) + extraControls).let { wires ->
            wires.any { it !in 0 until document.qubits } || wires.distinct().size != wires.size
        } -> "Use distinct in-range qubits for the targets and controls."
        gate.usesMarkedInputs && (marked == null || marked.size != marked.distinct().size ||
            marked.any { it < 0 || it.toLong() >= (1L shl
                (register.orEmpty().size - if (gate == CircuitGate.BOOLEAN_ORACLE) 1 else 0).coerceAtMost(31)) }) ->
            "Marked basis indices must be unique and within the input register."
        gate.usesReflectionAxis && (register.orEmpty().size !in 1..8 || axis == null ||
            axis.size != (1 shl register.orEmpty().size) ||
            axis.any { !it.real.isFinite() || !it.imaginary.isFinite() } ||
            kotlin.math.abs(axis.sumOf { it.real * it.real + it.imaginary * it.imaginary } - 1.0) >= 1e-12) ->
            "Enter a normalized axis with 2ⁿ real:imaginary pairs for n target qubits."
        gate == CircuitGate.MEASURE && measurementBit == null -> "Add a classical bit in Simulation options to record the measurement."
        else -> null
    }
    val draft = if (inputProblem == null && extraControls != null && extraAngles != null && marked != null && axis != null) {
        CircuitStep(
            gate, target, control, angle.takeIf { gate.usesAngle }, second,
            if (conditional && canApplyCondition) ClassicalCondition(currentBit ?: 0, conditionValue) else null,
            secondControl, extraTargets, extraControls, extraAngles,
            measurementBit.takeIf { gate == CircuitGate.MEASURE && it != target }, marked, axis
        ).takeIf { runCatching { it.validate(document.qubits, document.classicalWidth) }.isSuccess }
    } else null
    val ready = editable && document.steps.size < CircuitDocument.MAX_STEPS && draft != null
    WorkshopGatePicker(gate, editable) { selected ->
        if (selected != gate && selected.extraTargetsAllowed) {
            val count = when (selected) {
                CircuitGate.QFT, CircuitGate.INVERSE_QFT -> minOf(2, document.qubits)
                else -> selected.editorTargetCount
            }
            targetRegisterInput = (0 until count).joinToString(", ") { "q$it" }
        }
        if (selected != gate) {
            extraControlInput = ""
            extraAngleInput = ""
            angleInput = when (selected) {
                CircuitGate.BRAID, CircuitGate.ANYON_BRAID -> "1"
                CircuitGate.MAJORANA_BRAID -> "0"
                else -> "1.5707963267948966"
            }
        }
        gate = selected
    }
    if (!gate.extraTargetsAllowed) {
        Text("Target qubit", style = MaterialTheme.typography.bodySmall)
        Choice("Target: q$target", allowedWires, editable, { "q$it" }, { targetChoice = it })
    }
    if (gate.usesControl) {
        Choice(control?.let { "Control: q$it" } ?: "Add a control qubit", validControls,
            editable, { "q$it" }, { controlChoice = it })
    }
    if (gate.usesSecondControl) {
        Choice(secondControl?.let { "Second control: q$it" } ?: "Add another control qubit", validSecondControls,
            editable, { "q$it" }, { secondControlChoice = it })
    }
    if (gate.usesSecondTarget && !gate.extraTargetsAllowed) {
        Choice(second?.let { "Second target: q$it" } ?: "Add a second qubit", controls,
            editable, { "q$it" }, { secondChoice = it })
    }
    if (gate.usesAngle) {
        OutlinedTextField(angleInput, { angleInput = it }, enabled = editable, singleLine = true,
            label = { Text("Angle in radians") }, isError = angle == null)
    }
    when (gate) {
        CircuitGate.MEASURE -> Choice(measurementBit?.let { "Record in c$it" } ?: "Add a classical bit",
            classicalWires, editable, { "c$it" }, { measurementChoice = it })
        CircuitGate.RESET -> Text("Set q$target to |0⟩.", style = MaterialTheme.typography.bodySmall)
        else -> Unit
    }
    if (gate.extraTargetsAllowed) {
        OutlinedTextField(targetRegisterInput, { targetRegisterInput = it }, enabled = editable,
            label = { Text("Target qubits in order") }, modifier = Modifier.fillMaxWidth(),
            isError = registerError != null,
            supportingText = {
                Text(registerError ?: "Separate qubits with commas or spaces. Order is least-significant first.")
            })
        if (canResize && neededQubits != null) {
            WorkshopOutlinedButton(onClick = { onResize(neededQubits) }, enabled = editable) {
                Text("Set circuit to $neededQubits qubits")
            }
        }
    }
    if (gate.extraControlsAllowed) {
        OutlinedTextField(extraControlInput, { extraControlInput = it }, enabled = editable,
            label = { Text("Additional controls, comma separated") }, singleLine = true)
    }
    if (gate.extraAngleCount > 0) {
        OutlinedTextField(extraAngleInput, { extraAngleInput = it }, enabled = editable,
            label = { Text("${gate.extraAngleCount} more angles, comma separated") }, singleLine = true)
    }
    if (gate.usesMarkedInputs) {
        OutlinedTextField(markedInput, { markedInput = it }, enabled = editable,
            label = { Text("Marked basis indices, comma separated") }, singleLine = true)
        if (gate == CircuitGate.BOOLEAN_ORACLE) Text("The last target is the XOR output qubit.")
    }
    if (gate.usesReflectionAxis) {
        OutlinedTextField(axisInput, { axisInput = it }, enabled = editable,
            label = { Text("Normalized axis, real:imaginary pairs") })
    }
    if (canApplyCondition) {
        LabeledSwitch("Only run if a classical bit matches", conditional, editable) { conditional = it }
        if (conditional) {
            Choice("Classical bit: c${currentBit ?: 0}", classicalWires, editable, { "c$it" }, { conditionBit = it })
            Choice("Expected value: ${if (conditionValue) 1 else 0}", listOf(false, true), editable,
                { if (it) "1" else "0" }, { conditionValue = it })
            Text("Classical bits start at 0. Measurements update them.", style = MaterialTheme.typography.bodySmall)
        }
    }
    if (inputProblem != null && inputProblem != registerError) {
        Text(inputProblem, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
        if (!gate.extraTargetsAllowed && minimumWires > document.qubits && minimumWires <= maxQubits) {
            WorkshopOutlinedButton(onClick = { onResize(minimumWires) }, enabled = editable) {
                Text("Set circuit to $minimumWires qubits")
            }
        }
    }
    val addLabel = if (gate.extraTargetsAllowed) "Add ${gate.id}" else
        if (control != null) "Add ${gate.id} (q$control → q$target)" else "Add ${gate.id} to q$target"
    WorkshopButton(
        enabled = ready, onClick = { draft?.let(onAdd) },
        modifier = Modifier.fillMaxWidth()
    ) { Text(addLabel) }
    if (document.steps.size == CircuitDocument.MAX_STEPS) Text("This circuit has reached the ${CircuitDocument.MAX_STEPS}-step limit.")
}

private val CircuitGate.editorTargetCount: Int
    get() = when (this) {
        CircuitGate.COMPARATOR -> 3
        CircuitGate.ADDER, CircuitGate.SUBTRACTOR, CircuitGate.BOOLEAN_ORACLE -> 2
        else -> 1 + (if (usesSecondTarget) 1 else 0) + minExtraTargets
    }

private fun String.parseTargetRegister(): List<Int>? {
    if (isBlank()) return emptyList()
    return trim().split(Regex("[,\\s]+")).map { token ->
        token.removePrefix("q").removePrefix("Q").toIntOrNull() ?: return null
    }
}

private fun <T : Any> String.parseList(parse: (String) -> T?): List<T>? {
    if (isBlank()) return emptyList()
    return split(',').map { parse(it.trim()) ?: return null }
}

@Composable
private fun NoiseControls(
    noise: SimulationNoise, backend: SimulatorBackend, editable: Boolean, onChange: (SimulationNoise) -> Unit
) {
    val count = NoiseChannel.entries.count { noise[it] > 0 }
    if (backend == SimulatorBackend.STABILIZER) {
        Text("The stabilizer simulator clears amplitude and phase damping.", style = MaterialTheme.typography.bodySmall)
    }
    NoiseChannel.entries.filter { it.supports(backend) }.forEach { channel ->
        val percentage = kotlin.math.round(noise[channel] * 100).toInt()
        GateLabel("${channel.title} · $percentage%", GateColorRegistry.Noise)
        Slider(
            value = percentage.toFloat(), enabled = editable,
            modifier = Modifier.semantics { contentDescription = channel.title },
            onValueChange = { onChange(noise.with(channel, kotlin.math.round(it) / 100.0)) },
            colors = SliderDefaults.colors(thumbColor = GateColorRegistry.Noise.foreground,
                activeTrackColor = GateColorRegistry.Noise.border, inactiveTrackColor = GateColorRegistry.Noise.background),
            valueRange = 0f..100f
        )
    }
    TextButton(onClick = { onChange(SimulationNoise()) }, enabled = editable && count > 0) {
        Text("Reset noise")
    }
}

@Composable
internal fun <T> Choice(title: String, values: List<T>, enabled: Boolean, label: (T) -> String, onChoose: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        WorkshopOutlinedButton(onClick = { open = true }, enabled = enabled && values.isNotEmpty()) { Text(title) }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            values.forEach { entry ->
                DropdownMenuItem(text = {
                    val colors = when (entry) {
                        is CircuitGate -> GateColorRegistry.colors(entry)
                        is SpecialGate -> GateColorRegistry.colors(entry)
                        else -> null
                    }
                    if (colors == null) Text(label(entry)) else GateLabel(label(entry), colors)
                }, onClick = { open = false; onChoose(entry) })
            }
        }
    }
}


@OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
@Composable
private fun WorkshopAppearanceButton(
    appearance: WorkshopAppearance,
    onAppearanceChanged: (WorkshopAppearance) -> Unit
) {
    val dark = LocalWorkshopDark.current
    Box(
        modifier = Modifier.size(48.dp)
            .combinedClickable(
                role = Role.Button,
                onClickLabel = if (dark) "Switch to light theme" else "Switch to dark theme",
                onLongClickLabel = "Follow system theme",
                onLongClick = { onAppearanceChanged(WorkshopAppearance.SYSTEM) },
                onClick = { onAppearanceChanged(if (dark) WorkshopAppearance.LIGHT else WorkshopAppearance.DARK) }
            )
            .semantics {
                contentDescription = "Appearance"
                stateDescription = appearance.label
            },
        contentAlignment = Alignment.Center
    ) {
        val icon = if (dark) R.drawable.workshop_appearance_dark else R.drawable.workshop_appearance
        Image(painterResource(icon), contentDescription = null, modifier = Modifier.size(26.dp))
    }
}

@Composable
private fun WorkshopGraphicButton(icon: Int, darkIcon: Int, label: String, enabled: Boolean, onClick: () -> Unit) {
    val artwork = if (LocalWorkshopDark.current) darkIcon else icon
    IconButton(onClick = onClick, enabled = enabled, modifier = Modifier.semantics { contentDescription = label }) {
        Image(painterResource(artwork), contentDescription = null, modifier = Modifier.size(26.dp),
            alpha = if (enabled) 1f else 0.38f)
    }
}

@Composable
private fun SimulationNumberField(
    label: String,
    value: String,
    enabled: Boolean,
    invalid: Boolean,
    modifier: Modifier,
    onChange: (String) -> Unit
) {
    OutlinedTextField(
        value = value, onValueChange = onChange, modifier = modifier, enabled = enabled,
        label = { Text(label) }, singleLine = true, isError = invalid,
        keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(
            keyboardType = androidx.compose.ui.text.input.KeyboardType.Number
        )
    )
}

@Composable
private fun WorkshopOptionsDialog(
    title: String,
    onClose: () -> Unit,
    confirmEnabled: Boolean = true,
    onConfirm: () -> Unit = onClose,
    content: @Composable ColumnScope.() -> Unit
) {
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(title) },
        text = {
            Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp), content = content)
        },
        confirmButton = { TextButton(onClick = onConfirm, enabled = confirmEnabled) { Text("Done") } }
    )
}

@Composable
private fun <T> RadioChoice(current: T, values: List<T>, enabled: Boolean, label: (T) -> String, onChoose: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        WorkshopOutlinedButton(onClick = { open = true }, enabled = enabled && values.isNotEmpty()) {
            Text(label(current))
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            values.forEach { value ->
                DropdownMenuItem(text = { Text(label(value)) }, leadingIcon = {
                    RadioButton(selected = current == value, onClick = null)
                }, onClick = { open = false; onChoose(value) })
            }
        }
    }
}
@Preview(name = "Circuit · Light", widthDp = 360, showBackground = true)
@Composable
private fun LightCircuitPreview() {
    WorkshopTheme(dark = false) {
        WorkshopPanel("Circuit editor") {
            CircuitDiagram(CircuitDocument.bellPair(), editable = false, onMove = { _, _ -> })
        }
    }
}

@Preview(name = "Circuit · Dark", widthDp = 360, showBackground = true)
@Composable
private fun DarkCircuitPreview() {
    WorkshopTheme(dark = true) {
        WorkshopPanel("Circuit editor") {
            CircuitDiagram(CircuitDocument.bellPair(), editable = false, onMove = { _, _ -> })
        }
    }
}