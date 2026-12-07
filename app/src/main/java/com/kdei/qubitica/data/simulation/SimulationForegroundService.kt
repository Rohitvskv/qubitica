package com.kdei.qubitica

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.os.IBinder
import android.os.PowerManager
import androidx.core.content.ContextCompat

/** Keeps an explicitly opted-in live simulation active while its activity is stopped. */
class SimulationForegroundService : Service() {
    private var wakeLock: PowerManager.WakeLock? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        instance = this
        val manager = getSystemService(NotificationManager::class.java)
        manager?.createNotificationChannel(
            NotificationChannel(CHANNEL, "Simulation", NotificationManager.IMPORTANCE_LOW)
        )
        startForeground(NOTIFICATION, notification())
        if (runId == null) stopSelf(startId) else updateWakeLock()
        return START_NOT_STICKY
    }

    private fun notification(): Notification {
        val open = Intent(this, MainActivity::class.java).addFlags(
            Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        )
        val content = PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this, CHANNEL)
            .setContentTitle("Qubitica simulation")
            .setContentText("Open Qubitica to view or manage the run.")
            .setSmallIcon(android.R.drawable.ic_media_play)
            .setContentIntent(content)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .build()
    }

    private fun updateWakeLock() {
        if (runId == null || paused) {
            releaseWakeLock()
            return
        }
        if (wakeLock?.isHeld != true) {
            wakeLock = getSystemService(PowerManager::class.java)
                ?.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Qubitica:Simulation")?.apply {
                    setReferenceCounted(false)
                    acquire(2L * 60 * 60 * 1000)
                }
        }
    }

    private fun releaseWakeLock() {
        wakeLock?.let { if (it.isHeld) it.release() }
        wakeLock = null
    }

    override fun onDestroy() {
        if (instance === this) instance = null
        releaseWakeLock()
        super.onDestroy()
    }

    companion object {
        private const val CHANNEL = "qubitica_simulation"
        private const val NOTIFICATION = 174
        private var instance: SimulationForegroundService? = null
        private var runId: Any? = null
        private var paused = false

        // Called from the activity/main thread, like the service callbacks.
        internal fun begin(context: Context, id: Any) {
            runId = id
            paused = false
            try {
                ContextCompat.startForegroundService(context, Intent(context, SimulationForegroundService::class.java))
            } catch (failure: RuntimeException) {
                runId = null
                throw failure
            }
        }

        internal fun setPaused(id: Any, value: Boolean) {
            if (runId !== id) return
            paused = value
            instance?.updateWakeLock()
        }

        internal fun end(context: Context, id: Any) {
            if (runId !== id) return
            runId = null
            instance?.releaseWakeLock()
            if (instance != null) context.stopService(Intent(context, SimulationForegroundService::class.java))
        }
    }
}
