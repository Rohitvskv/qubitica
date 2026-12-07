package com.kdei.qubitica

import android.os.ParcelFileDescriptor
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.runner.Description
import org.junit.runner.notification.RunListener

/**
 * Keeps the isolated QA activity in the foreground when Android assigns its test
 * runner a separate UID. Enable only for physical-device instrumentation.
 */
class PhysicalUiForegroundListener : RunListener() {
    override fun testStarted(description: Description) {
        val name = description.className.substringAfterLast('.')
        if (name !in uiClasses) return
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val target = instrumentation.targetContext.packageName
        check(target.endsWith(".candidate"))
        val component = "$target/com.kdei.qubitica.MainActivity"
        val output = ParcelFileDescriptor.AutoCloseInputStream(
            instrumentation.uiAutomation.executeShellCommand("am start -W -n $component")
        ).bufferedReader().use { it.readText() }
        check(output.lineSequence().any { it.trim() == "Status: ok" }) {
            "Could not bring the isolated QA activity to the foreground for ${description.methodName}"
        }
    }

    private companion object {
        val uiClasses = setOf(
            "CircuitWorkshopTest", "CloudIntegrationTest", "ReleaseWorkflowTest", "StateVisualizationTest",
            "WorkshopAppearanceTest", "WorkshopControlsTest"
        )
    }
}
