package com.kdei.qubitica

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
import com.google.firebase.FirebaseApp
import com.google.firebase.auth.FirebaseAuth
import com.google.firebase.database.FirebaseDatabase
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.tasks.await
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.util.UUID

@RunWith(AndroidJUnit4::class)
class CloudIntegrationTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun guestAndFirebasePasswordWorkflows() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("firebaseIntegration") == "true")
        val auth = FirebaseAuth.getInstance()
        check(auth.currentUser == null) { "Use a signed-out Firebase test installation." }
        val suffix = UUID.randomUUID().toString()
        val title = "Firebase Bell ${suffix.take(8)}"
        val email = "qubitica-$suffix@example.com"
        val password = "Q!a9-$suffix"
        val database = FirebaseDatabase.getInstance()
        var created = false

        try {
            runCircuit()
            await("Measurement results")
            tap("File")
            compose.onNodeWithText("Save Circuit(Cloud)").assertDoesNotExist()
            compose.onNodeWithText("Load Circuit(Cloud)").assertDoesNotExist()
            tap("New Circuit")
            tap("Sign in / up")
            tap("Create an account")
            enter("Email address", email)
            enter("Password", password)
            tap("Sign up")
            compose.waitUntil(25_000) { auth.currentUser?.email == email }
            created = true
            tap("File")
            tap("Save Circuit(Cloud)")
            enter("Circuit name", title)
            tap("Save")
            await("Saved to the cloud.")

            val owner = checkNotNull(auth.currentUser)
            assertEquals(email, owner.email)
            val library = database.reference.child("users").child(owner.uid).child("circuits")
            val circuitId = runBlocking {
                withTimeout(15_000) {
                    val stored = library.get().await().children.single()
                    assertEquals(title, stored.child("title").value)
                    checkNotNull(stored.key)
                }
            }

            tap("Sign out")
            tap("Sign in / up")
            enter("Email address", email)
            enter("Password", "wrong-$password")
            tap("Sign in")
            await("Check your email address and password and try again.")
            assertEquals(null, auth.currentUser)
            tap("Close")

            tap("Sign in / up")
            enter("Email address", email)
            enter("Password", password)
            tap("Sign in")
            tap("File")
            tap("Load Circuit(Cloud)")
            tap(title)
            tap("Open circuit")
            await("Cloud circuit opened.")
            assertEquals(owner.uid, auth.currentUser?.uid)

            val updatedTitle = "$title updated"
            tap("File")
            tap("Save Circuit(Cloud)")
            enter("Circuit name", updatedTitle)
            tap("Save")
            await("Saved to the cloud.")
            runBlocking {
                withTimeout(15_000) {
                    val stored = library.get().await().children.single()
                    assertEquals(circuitId, stored.key)
                    assertEquals(updatedTitle, stored.child("title").value)
                    val payload = org.json.JSONObject(checkNotNull(stored.child("circuitJson").getValue(String::class.java)))
                    assertEquals(updatedTitle, CircuitJson.decode(payload).title)
                }
            }

            val secondApp = FirebaseApp.initializeApp(instrumentation.targetContext,
                FirebaseApp.getInstance().options, "cloud-acl-$suffix")
            try {
                runBlocking {
                    withTimeout(25_000) {
                        val otherAuth = FirebaseAuth.getInstance(secondApp)
                        val otherUser = checkNotNull(otherAuth.createUserWithEmailAndPassword(
                            "other-$suffix@example.com", password).await().user)
                        try {
                            val foreign = FirebaseDatabase.getInstance(secondApp).getReference("users")
                                .child(owner.uid).child("circuits")
                            val error = try {
                                foreign.get().await()
                                error("Another account could read the owner's circuits.")
                            } catch (failure: Exception) {
                                failure
                            }
                            assertTrue(error.message.orEmpty().contains("permission denied", ignoreCase = true))
                        } finally {
                            otherUser.delete().await()
                        }
                    }
                }
            } finally {
                secondApp.delete()
            }
        } finally {
            runBlocking {
                withTimeout(25_000) {
                    val user = auth.currentUser?.takeIf { it.email == email }
                        ?: if (created) auth.signInWithEmailAndPassword(email, password).await().user else null
                    if (user?.email == email) {
                        try {
                            database.getReference("users").child(user.uid).child("circuits").get().await()
                                .children.forEach { it.ref.removeValue().await() }
                        } finally {
                            user.delete().await()
                        }
                    }
                }
            }
        }
    }

    @Test
    fun localSimulationRemainsAvailableAfterOfflineSignIn() {
        val args = InstrumentationRegistry.getArguments()
        assumeTrue(args.getString("firebaseOffline") == "true")
        assertEquals(null, FirebaseAuth.getInstance().currentUser)
        tap("Sign in / up")
        enter("Email address", "offline-${UUID.randomUUID()}@example.com")
        enter("Password", "Offline-fixture-password8!")
        tap("Sign in")
        compose.waitUntil(30_000) {
            val networkError = hasText("Check your internet connection and try again.")
            val timeout = hasText("Firebase is taking too long to respond. Try again.")
            compose.onAllNodes(networkError or timeout).fetchSemanticsNodes().isNotEmpty()
        }
        assertEquals(null, FirebaseAuth.getInstance().currentUser)
        tap("Close")
        runCircuit()
        await("Measurement results")
    }


    private fun runCircuit() {
        val runnable = androidx.compose.ui.test.hasContentDescription("Run simulation") and isEnabled()
        compose.waitUntil(20_000) { compose.onAllNodes(runnable).fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(runnable).performScrollTo().performClick()
    }

    private fun tap(text: String) {
        val button = (hasText(text) or androidx.compose.ui.test.hasContentDescription(text)) and
            androidx.compose.ui.test.hasClickAction() and !androidx.compose.ui.test.hasSetTextAction()
        compose.waitUntil(30_000) { compose.onAllNodes(button and isEnabled()).fetchSemanticsNodes().isNotEmpty() }
        val node = compose.onNode(button)
        if (!node.isDisplayed()) node.performScrollTo()
        node.performClick()
    }

    private fun enter(label: String, value: String) {
        await(label)
        val node = compose.onNodeWithText(label)
        if (!node.isDisplayed()) node.performScrollTo()
        node.performTextReplacement(value)
    }

    private fun await(text: String) {
        compose.waitUntil(20_000) {
            compose.onAllNodes(hasText(text)).fetchSemanticsNodes().isNotEmpty()
        }
    }

}

@RunWith(AndroidJUnit4::class)
class FirebaseCloudFixtureTest {
    @Test
    fun removeTemporaryPocoCircuit() = runBlocking {
        val title = InstrumentationRegistry.getArguments().getString("temporaryCircuitTitle")
        assumeTrue(title != null && Regex("FirebaseQA[0-9a-f]{12}").matches(title))
        withTimeout(25_000) {
            val uid = checkNotNull(FirebaseAuth.getInstance().currentUser).uid
            val library = FirebaseDatabase.getInstance().getReference("users").child(uid).child("circuits")
            val record = library.orderByKey().limitToLast(50).get().await().children.single { it.child("title").value == title }
            record.ref.removeValue().await()
            assertTrue(!record.ref.get().await().exists())
        }
    }

    @Test
    fun emailPasswordSdkOnPoco() = runBlocking {
        assumeTrue(InstrumentationRegistry.getArguments().getString("firebaseSdkSmoke") == "true")
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val suffix = UUID.randomUUID().toString()
        val app = FirebaseApp.initializeApp(context, FirebaseApp.getInstance().options, "auth-qa-$suffix")
        val auth = FirebaseAuth.getInstance(app)
        val email = "qubitica-sdk-$suffix@example.com"
        val password = "Q!7-$suffix"
        try {
            withTimeout(30_000) {
                val owner = checkNotNull(auth.createUserWithEmailAndPassword(email, password).await().user)
                val uid = owner.uid
                auth.signOut()
                assertEquals(null, auth.currentUser)
                val rejected = try {
                    auth.signInWithEmailAndPassword(email, "wrong-$password").await()
                    false
                } catch (_: com.google.firebase.auth.FirebaseAuthInvalidCredentialsException) {
                    true
                }
                assertTrue(rejected)
                assertEquals(uid, auth.signInWithEmailAndPassword(email, password).await().user?.uid)
            }
        } finally {
            try {
                withTimeout(15_000) {
                    val user = auth.currentUser ?: auth.signInWithEmailAndPassword(email, password).await().user
                    user?.delete()?.await()
                }
            } finally {
                app.delete()
            }
        }
    }
}
