package com.kdei.qubitica

class SimulationCancellation : AutoCloseable {
    init { System.loadLibrary("qubitica") }

    private val lock = Any()
    private var handle = createNative().also { check(it != 0L) { "Could not allocate cancellation handle." } }
    private var users = 0
    private var closed = false
    private var cancelled = false

    fun cancel() = synchronized(lock) {
        cancelOnce()
    }

    internal fun setPaused(paused: Boolean) = synchronized(lock) {
        if (!closed && !cancelled && handle != 0L) pauseNative(handle, paused)
    }

    internal fun progress(): Int = synchronized(lock) {
        if (handle == 0L) -1 else progressNative(handle)
    }

    internal fun <T> useHandle(action: (Long) -> T): T {
        val current = synchronized(lock) {
            check(!closed)
            ++users
            handle
        }
        try {
            return action(current)
        } finally {
            synchronized(lock) {
                --users
                releaseIfUnused()
            }
        }
    }

    override fun close() = synchronized(lock) {
        closed = true
        cancelOnce()
        releaseIfUnused()
    }

    private fun cancelOnce() {
        if (!cancelled && handle != 0L) {
            cancelled = true
            cancelNative(handle)
        }
    }

    private fun releaseIfUnused() {
        if (closed && users == 0 && handle != 0L) {
            releaseNative(handle)
            handle = 0L
        }
    }

    private external fun createNative(): Long
    private external fun cancelNative(handle: Long)
    private external fun pauseNative(handle: Long, paused: Boolean)
    private external fun progressNative(handle: Long): Int
    private external fun releaseNative(handle: Long)
}

class SimulationCancelledException : RuntimeException("Simulation cancelled")
