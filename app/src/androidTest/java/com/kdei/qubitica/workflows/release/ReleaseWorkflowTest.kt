package com.kdei.qubitica

import android.view.accessibility.AccessibilityNodeInfo
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDisplayed
import androidx.compose.ui.test.isEnabled
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextReplacement
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class ReleaseWorkflowTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun editRunSaveReopenAndExchangeCircuitThroughFileActions() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val automation = instrumentation.uiAutomation
        val title = "Release workflow ${UUID.randomUUID().toString().take(6)}"
        fun tap(text: String) {
            val node = compose.onNode(hasText(text) or androidx.compose.ui.test.hasContentDescription(text))
            if (!node.isDisplayed()) node.performScrollTo()
            node.performClick()
        }
        fun waitFor(text: String) {
            compose.waitUntil(40_000) {
                compose.onAllNodes(hasText(text)).fetchSemanticsNodes(atLeastOneRootRequired = false).isNotEmpty()
            }
        }
        fun clickPickerItem(vararg labels: String, timeout: Long = 25_000): Boolean {
            val deadline = android.os.SystemClock.elapsedRealtime() + timeout
            while (android.os.SystemClock.elapsedRealtime() < deadline) {
                val root = automation.rootInActiveWindow
                if (root?.packageName?.toString()?.contains("documentsui") == true) {
                    for (label in labels) {
                        val items = root.findAccessibilityNodeInfosByText(label)
                        for (item in items) {
                            if (!label.equals(item.text?.toString(), ignoreCase = true) &&
                                !label.equals(item.contentDescription?.toString(), ignoreCase = true)) continue
                            var clickable: AccessibilityNodeInfo? = item
                            while (clickable != null) {
                                if (clickable.isClickable &&
                                    clickable.performAction(AccessibilityNodeInfo.ACTION_CLICK)) return true
                                clickable = clickable.parent
                            }
                        }
                    }
                }
                android.os.SystemClock.sleep(200)
            }
            return false
        }

        fun openExportedFile(filename: String) {
            if (!clickPickerItem(filename, timeout = 3_000)) {
                assertTrue("Android document picker Show roots button", clickPickerItem("Show roots"))
                assertTrue("Downloads in Android document picker", clickPickerItem("Downloads"))
                assertTrue("Exported file in Downloads", clickPickerItem(filename))
            }
        }

        tap("Add H to q0")
        val run = androidx.compose.ui.test.hasContentDescription("Run simulation") and isEnabled()
        compose.waitUntil(10_000) { compose.onAllNodes(run).fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(run).performScrollTo().performClick()
        waitFor("Measurement results")
        tap("File")
        tap("Save Circuit")
        compose.onNodeWithText("Circuit name").performTextReplacement("   ")
        compose.onNodeWithText("Save").assertIsNotEnabled()
        compose.onNodeWithText("Circuit name").performTextReplacement(title)
        tap("Save")
        waitFor("Saved on this device.")
        tap("File")
        tap("New Circuit")
        tap("File")
        tap("Load Circuit")
        waitFor(title)
        tap(title)
        tap("File")
        tap("Export Circuit")
        assertTrue("Android document picker Save button", clickPickerItem("Save"))
        waitFor("Circuit exported.")
        tap("File")
        tap("New Circuit")
        tap("File")
        tap("Import Circuit")
        openExportedFile("$title.qubitica.json")
        waitFor("Open circuit as a new draft?")
        tap("Open circuit")
        tap("File")
        tap("Save Circuit")
        compose.onNodeWithText(title).assertIsDisplayed()
        tap("Cancel")
        tap("Simulation options")
        compose.onNodeWithText("Retained qubits (optional)").performScrollTo().assertIsDisplayed()
        tap("Include state data")
        tap("Done")

        tap("File")
        tap("Export .qasm")
        assertTrue("Android document picker Save button for .qasm", clickPickerItem("Save"))
        waitFor("OpenQASM file exported.")
        tap("File")
        tap("New Circuit")
        tap("File")
        tap("Import .qasm")
        openExportedFile("$title.qasm")
        waitFor("Open circuit as a new draft?")
        tap("Cancel")
        compose.onNodeWithText(title).assertDoesNotExist()
        tap("File")
        tap("Import .qasm")
        openExportedFile("$title.qasm")
        waitFor("Open circuit as a new draft?")
        tap("Open circuit")
        tap("File")
        tap("Save Circuit")
        compose.onNodeWithText(title).assertIsDisplayed()
        tap("Cancel")
        compose.waitUntil(40_000) { compose.onAllNodes(run).fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(run).performScrollTo().performClick()
        waitFor("Measurement results")
    }
}

@RunWith(AndroidJUnit4::class)
class ReleaseUpgradeFlowTest {
    private val instrumentation get() = InstrumentationRegistry.getInstrumentation()

    private fun enter(stage: String, version: Long): File {
        assumeTrue(InstrumentationRegistry.getArguments().getString("upgradeStage") == stage)
        val app = instrumentation.targetContext
        assertTrue(app.packageName.endsWith(".candidate"))
        @Suppress("DEPRECATION")
        val info = app.packageManager.getPackageInfo(app.packageName, 0)
        val versionCode = if (android.os.Build.VERSION.SDK_INT >= 28) info.longVersionCode else info.versionCode.toLong()
        assertEquals(version, versionCode)
        return app.filesDir
    }

    @Test
    fun seedVersionOneLibrary() {
        val directory = enter("seed", 1)
        val file = File(directory, "circuits.json")
        check(!file.exists()) { "Use an isolated candidate installation with an empty circuit library." }
        file.writeText("""
        {"version":1,"circuits":[
          {"id":"upgrade-v1","title":"Legacy Bell","qubits":2,
           "steps":[{"gate":"H","target":0},{"gate":"CX","target":1,"control":0}]}
        ]}
        """.trimIndent())
    }

    @Test
    fun reopenAndMigrateAfterUpdate() = kotlinx.coroutines.runBlocking {
        val directory = enter("verify", 2)
        val repository = LocalCircuitRepository(directory)
        val loaded = repository.list().single { it.id == "upgrade-v1" }
        assertEquals("Legacy Bell", loaded.document.title)
        val result = LocalSimulator.run(loaded.document, SimulatorBackend.STATE_VECTOR, 64, seed = 27uL)
        assertEquals(setOf("00", "11"), result.outcomes.map(Outcome::bits).toSet())
        val updated = loaded.document.copy(title = "Migrated Bell")
        repository.save(loaded.id, updated)
        assertEquals(SavedCircuit(loaded.id, updated), LocalCircuitRepository(directory).list().single { it.id == loaded.id })
        assertEquals(2, org.json.JSONObject(File(directory, "circuits.json").readText()).getInt("version"))
    }
}
