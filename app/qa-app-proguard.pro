# Instrumentation has a runtime reference to this AndroidX API across the APK boundary.
-keep class androidx.tracing.Trace { *; }
# The test APK shares the target Kotlin runtime across the APK boundary.
-keep class kotlin.** { *; }
-keep class kotlinx.coroutines.** { *; }
-keep class androidx.compose.** { *; }

# The separately optimized test APK calls these target APIs directly.
-keep class androidx.collection.** { *; }
-keep class com.kdei.qubitica.CircuitDocument { *; }
-keep class com.kdei.qubitica.CircuitDocument$* { *; }
-keep class com.kdei.qubitica.CircuitGate { *; }
-keep class com.kdei.qubitica.CircuitStep { *; }
-keep class com.kdei.qubitica.ClassicalCondition { *; }
-keep class com.kdei.qubitica.SimulationNoise { *; }
-keep class com.kdei.qubitica.LocalSimulator { *; }
-keep class javax.inject.** { *; }
-keep class com.kdei.qubitica.ExecutionTarget { *; }
-keep class com.kdei.qubitica.LocalCircuitRepository { *; }
-keep class com.kdei.qubitica.SimulationResult { *; }
-keep class com.kdei.qubitica.SimulationWorkload { *; }
-keep class com.kdei.qubitica.SimulationWorkload$* { *; }
-keep class com.kdei.qubitica.StateSelection { *; }
-keep class com.google.common.util.concurrent.ListenableFuture { *; }
-keep class androidx.concurrent.futures.** { *; }
-keep class com.kdei.qubitica.NoiseChannel { *; }
-keep class com.kdei.qubitica.SavedCircuit { *; }
-keep class com.kdei.qubitica.SimulationTiming { *; }
-keep class com.kdei.qubitica.LocalCrashReport { *; }
-keep class androidx.lifecycle.** { *; }
-keep class androidx.activity.** { *; }
-keep class androidx.savedstate.** { *; }
-keep class com.kdei.qubitica.ExecutionMeasurement { *; }
-keep class com.kdei.qubitica.PlannedExecution { *; }
-keep class com.kdei.qubitica.LocalSimulator$AutomaticResult { *; }

# Preserve application APIs called directly by the independently shrunk QA tests.
-keep class com.kdei.qubitica.AlgorithmExample { *; }
-keep class com.kdei.qubitica.OpenQasm { *; }
-keep class com.kdei.qubitica.OpenQasmFile { *; }
-keep class com.kdei.qubitica.PortableCircuitFile { *; }
-keep class com.kdei.qubitica.SpecialSetupStore { *; }
-keep class com.kdei.qubitica.Outcome { *; }
-keep class com.kdei.qubitica.QuantumStateData { *; }
-keep class com.kdei.qubitica.QuantumStateKind { *; }
-keep class com.kdei.qubitica.SimulatorBackend { *; }
-keep class com.kdei.qubitica.StabilizerDiagnostics { *; }
-keep class com.kdei.qubitica.ComplexStateValue { *; }
-keep class com.kdei.qubitica.QasmException { *; }
-keep class com.kdei.qubitica.SpecialSetup { *; }
-keep class com.kdei.qubitica.AlgorithmSummary { *; }
-keep class com.kdei.qubitica.SimulationRecovery { *; }
-keep class com.kdei.qubitica.SimulationRecovery$* { *; }
-keep class com.kdei.qubitica.SpecialGate { *; }
-keep class com.kdei.qubitica.SpecialSimulator { *; }
-keep class com.kdei.qubitica.SpecialResult { *; }
-keep class com.kdei.qubitica.SpecialState { *; }
-keep class com.kdei.qubitica.InterruptedSimulation { *; }
-keep class com.kdei.qubitica.AccelerationMode { *; }
-keep class com.kdei.qubitica.SimulationPreset { *; }
-keep class com.kdei.qubitica.SimulationCancellation { *; }

# Analysis catalog APIs called across the separately optimized test APK boundary.
-keep class com.kdei.qubitica.AlgorithmAnalysis { *; }
-keep class com.kdei.qubitica.AlgorithmParameter { *; }
