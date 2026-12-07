package com.kdei.qubitica

import android.content.Context
import com.google.firebase.FirebaseApp
import com.google.firebase.auth.FirebaseAuth
import com.google.firebase.auth.FirebaseUser
import com.google.firebase.database.DatabaseReference
import com.google.firebase.database.FirebaseDatabase
import kotlinx.coroutines.tasks.await
import org.json.JSONObject

internal data class CloudAccount(val uid: String, val email: String)
internal data class CloudCircuitSummary(val id: String, val title: String)
internal data class CloudCircuitPage(val circuits: List<CloudCircuitSummary>, val nextCursor: String?)
internal class CloudCircuitTooLarge : IllegalArgumentException()

internal class CloudCircuits(context: Context) {
    private val app = FirebaseApp.getApps(context).firstOrNull {
        it.name == FirebaseApp.DEFAULT_APP_NAME && !it.options.databaseUrl.isNullOrBlank()
    }
    private val auth = app?.let(FirebaseAuth::getInstance)
    private val database = app?.let(FirebaseDatabase::getInstance)
    val configured get() = auth != null && database != null

    fun observeAccount(onChange: (CloudAccount?) -> Unit): () -> Unit {
        val firebaseAuth = auth ?: return {}
        val listener = FirebaseAuth.AuthStateListener { onChange(it.currentUser?.toAccount()) }
        firebaseAuth.addAuthStateListener(listener)
        return { firebaseAuth.removeAuthStateListener(listener) }
    }

    suspend fun authenticate(email: String, password: String, createAccount: Boolean): CloudAccount {
        val firebaseAuth = checkNotNull(auth)
        val result = if (createAccount) firebaseAuth.createUserWithEmailAndPassword(email, password).await()
        else firebaseAuth.signInWithEmailAndPassword(email, password).await()
        return checkNotNull(result.user?.toAccount())
    }

    fun signOut() = checkNotNull(auth).signOut()

    suspend fun list(account: CloudAccount, before: String?): CloudCircuitPage {
        val ordered = circuits(account).orderByKey()
        val query = if (before == null) ordered else ordered.endBefore(before)
        val children = query.limitToLast(PAGE_SIZE + 1).get().await().children.toList().asReversed()
        val page = children.take(PAGE_SIZE).map {
            CloudCircuitSummary(checkNotNull(it.key), checkNotNull(it.child("title").getValue(String::class.java)))
        }
        return CloudCircuitPage(page, page.lastOrNull()?.id?.takeIf { children.size > PAGE_SIZE })
    }

    suspend fun load(account: CloudAccount, id: String): CircuitDocument {
        val record = circuits(account).child(id).get().await()
        val json = checkNotNull(record.child("circuitJson").getValue(String::class.java))
        return CircuitJson.decode(JSONObject(json))
    }

    fun newCircuitId(account: CloudAccount): String = checkNotNull(circuits(account).push().key)

    suspend fun save(account: CloudAccount, id: String, document: CircuitDocument) {
        val json = CircuitJson.encode(document).toString()
        if (json.toByteArray(Charsets.UTF_8).size > 1_048_576) throw CloudCircuitTooLarge()
        circuits(account).child(id).setValue(mapOf("title" to document.title, "circuitJson" to json)).await()
    }

    private fun circuits(account: CloudAccount): DatabaseReference {
        check(auth?.currentUser?.uid == account.uid)
        return checkNotNull(database).reference.child("users").child(account.uid).child("circuits")
    }

    private fun FirebaseUser.toAccount(): CloudAccount? = email?.let { CloudAccount(uid, it) }

    private companion object {
        const val PAGE_SIZE = 50
    }
}
