# Error Prone annotation metadata references this Java compiler enum.
-dontwarn javax.lang.model.element.Modifier
# The Compose test harness locates Espresso and its injection types at runtime.
-keep class androidx.test.espresso.** { *; }
-keep class javax.inject.** { *; }
-keep class com.google.common.util.concurrent.ListenableFuture { *; }

# Instrumentation loads this optional listener by its class name.
-keep class com.kdei.qubitica.PhysicalUiForegroundListener { *; }
