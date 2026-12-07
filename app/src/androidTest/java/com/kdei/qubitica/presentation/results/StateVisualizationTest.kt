package com.kdei.qubitica

import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDisplayed
import androidx.compose.ui.test.isEnabled
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class StateVisualizationTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun bellResultsShowSpherePhaseAndBlochCoordinates() {
        click("Run simulation")
        awaitText("Measurement results")
        click("Q-sphere")
        compose.onNode(hasContentDescription("Q-sphere showing 2 occupied basis states")).assertExists()
        click("Basis |00⟩")
        click("|11⟩")
        awaitText("|11⟩ · 50.000% · 0.000°")
        click("Phases")
        awaitText("Relative phase. The largest amplitude sets 0°. Bar length shows probability.")
        click("Bloch sphere")
        awaitText("X 0.000 · Y 0.000 · Z 0.000")
        click("q1")
        awaitText("X 0.000 · Y 0.000 · Z 0.000")
        click("Values")
        awaitText("Basis state · Amplitude · Probability")
    }

    @Test
    fun densityMatrixShowsCoherencePhaseAndReducedBlochVector() {
        click("Simulation options")
        click("State vector")
        click("Density matrix")
        click("Done")
        click("Run simulation")
        click("Phases")
        awaitText("⟨00|ρ|11⟩")
        awaitText("Measurement results")
        click("Q-sphere")
        awaitText("Q-sphere requires a state vector.", substring = true)
        click("Bloch sphere")
        awaitText("X 0.000 · Y 0.000 · Z 0.000")
    }

    private fun awaitText(label: String, substring: Boolean = false) {
        compose.waitUntil(20_000) { compose.onAllNodes(hasText(label, substring = substring)).fetchSemanticsNodes().isNotEmpty() }
    }

    private fun click(label: String) {
        val selector = (hasText(label) or hasContentDescription(label)) and hasClickAction() and isEnabled()
        compose.waitUntil(20_000) { compose.onAllNodes(selector).fetchSemanticsNodes().isNotEmpty() }
        val node = compose.onNode(selector)
        if (!node.isDisplayed()) node.performScrollTo()
        node.performClick()
    }
}

