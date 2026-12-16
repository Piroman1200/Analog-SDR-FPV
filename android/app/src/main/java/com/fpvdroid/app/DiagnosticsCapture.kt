package com.fpvdroid.app

import org.json.JSONException
import org.json.JSONObject
import java.util.ArrayDeque

/**
 * Explicitly triggered ten-second diagnostic session. There is deliberately no rolling history:
 * samples before begin() are never retained or exported.
 */
internal class DiagnosticsCapture(
    private val durationNanos: Long = DURATION_NANOS,
    private val maxSamples: Int = MAX_SAMPLES,
) {
    data class Snapshot(
        val startElapsedRealtimeNs: Long,
        val endElapsedRealtimeNs: Long,
        val startWallClockMs: Long,
        val endWallClockMs: Long,
        val telemetryJsonl: String,
        val sampleCount: Int,
        val droppedSamples: Long,
    )

    private data class Sample(val elapsedRealtimeNanos: Long, val status: String, val latency: String)
    private val samples = ArrayDeque<Sample>(maxSamples)
    private var startWallClockMillis: Long = 0L
    private var startNanos: Long? = null
    private var endNanos: Long? = null
    private var lastTimestampNanos = Long.MIN_VALUE
    private var droppedSamples = 0L

    init {
        require(durationNanos > 0)
        require(maxSamples >= 2)
    }

    @Synchronized
    fun begin(buttonPressedElapsedRealtimeNanos: Long, wallClockMillis: Long = System.currentTimeMillis()): Boolean {
        if (buttonPressedElapsedRealtimeNanos < 0 || startNanos != null) return false
        samples.clear()
        droppedSamples = 0
        lastTimestampNanos = buttonPressedElapsedRealtimeNanos
        startWallClockMillis = wallClockMillis
        startNanos = buttonPressedElapsedRealtimeNanos
        endNanos = buttonPressedElapsedRealtimeNanos + durationNanos
        return true
    }

    @Synchronized
    fun record(elapsedRealtimeNanos: Long, statusJson: String, latencyJson: String): Boolean {
        val start = startNanos ?: return false
        val end = endNanos ?: return false
        if (elapsedRealtimeNanos < start || elapsedRealtimeNanos > end ||
            elapsedRealtimeNanos < lastTimestampNanos) return false
        val status = try { JSONObject(statusJson) } catch (_: JSONException) { return false }
        val latency = try { JSONObject(latencyJson) } catch (_: JSONException) { return false }
        lastTimestampNanos = elapsedRealtimeNanos
        if (samples.size >= maxSamples) {
            droppedSamples++
            return false
        }
        samples.addLast(Sample(elapsedRealtimeNanos, status.toString(), latency.toString()))
        return true
    }

    @Synchronized
    fun isActive(nowElapsedRealtimeNanos: Long): Boolean {
        val end = endNanos ?: return false
        return nowElapsedRealtimeNanos < end
    }

    @Synchronized
    fun finish(actualEndElapsedRealtimeNanos: Long, wallClockMillis: Long = System.currentTimeMillis()): Snapshot? {
        val start = startNanos ?: return null
        val plannedEnd = endNanos ?: return null
        val end = actualEndElapsedRealtimeNanos.coerceIn(start, plannedEnd)
        val lines = samples.joinToString(separator = "\n", postfix = if (samples.isEmpty()) "" else "\n") { sample ->
            JSONObject()
                .put("elapsed_realtime_ns", sample.elapsedRealtimeNanos)
                .put("status", JSONObject(sample.status))
                .put("latency", JSONObject(sample.latency))
                .toString()
        }
        val snapshot = Snapshot(start, end, startWallClockMillis, wallClockMillis, lines, samples.size, droppedSamples)
        startNanos = null
        endNanos = null
        samples.clear()
        return snapshot
    }

    @Synchronized
    fun sampleCount(): Int = samples.size

    companion object {
        const val DURATION_NANOS = 10_000_000_000L
        const val MAX_SAMPLES = 64
    }
}


// Process-owned worker: Activity recreation only swaps a weak UI target; it never restarts native capture.
internal object DiagnosticsSession {
    private val lock = Any()
    @Volatile private var worker: android.os.HandlerThread? = null
    private var activity = java.lang.ref.WeakReference<android.app.Activity>(null)

    fun attach(owner: android.app.Activity) {
        synchronized(lock) { activity = java.lang.ref.WeakReference(owner) }
    }

    fun detach(owner: android.app.Activity) {
        synchronized(lock) { if (activity.get() === owner) activity.clear() }
    }

    fun start(
        context: android.content.Context,
        diagnosticStart: () -> Boolean,
        status: () -> String,
        latency: () -> String,
        diagnosticFinish: () -> ByteArray,
        droppedBanks: () -> Long,
        droppedBytes: () -> Long,
        sequenceGaps: () -> Long,
        log: (String) -> Unit,
        durationNanos: Long = DiagnosticsCapture.DURATION_NANOS,
        pollIntervalMillis: Long = 250L,
        publishArchive: ((DiagnosticsCapture.Snapshot, ByteArray, Long, Long, Long) -> String)? = null,
        elapsedRealtimeNanos: () -> Long = { android.os.SystemClock.elapsedRealtimeNanos() },
    ): Boolean {
        val appContext = context.applicationContext
        val thread: android.os.HandlerThread
        val workHandler: android.os.Handler
        synchronized(lock) {
            if (worker != null) return false
            thread = android.os.HandlerThread("diagnostic-capture").also { it.start() }
            workHandler = android.os.Handler(thread.looper)
            worker = thread
        }
        val capture = DiagnosticsCapture(durationNanos = durationNanos)
        workHandler.post {
            try {
                if (!diagnosticStart()) {
                    notifyUser("Connect the receiver before capturing diagnostics")
                    finishWorker(thread)
                    return@post
                }
                val startNs = elapsedRealtimeNanos()
                if (!capture.begin(startNs)) {
                    diagnosticFinish()
                    notifyUser("Could not start diagnostic capture")
                    finishWorker(thread)
                    return@post
                }
                notifyUser("Capturing diagnostics for 10 seconds…")
                lateinit var poll: Runnable
                poll = Runnable {
                    val now = elapsedRealtimeNanos()
                    try {
                        capture.record(now, status(), latency())
                    } catch (e: Exception) {
                        log("diagnostics: telemetry sample failed ($e)")
                    }
                    if (capture.isActive(now)) {
                        workHandler.postDelayed(poll, pollIntervalMillis)
                        return@Runnable
                    }
                    try {
                        val snapshot = capture.finish(now)
                            ?: throw java.io.IOException("Diagnostic capture state expired")
                        val rawBanks = diagnosticFinish()
                        val bankDrops = runCatching(droppedBanks).getOrDefault(0L)
                        val byteDrops = runCatching(droppedBytes).getOrDefault(0L)
                        val gaps = runCatching(sequenceGaps).getOrDefault(0L)
                        val result = publishArchive?.invoke(snapshot, rawBanks, bankDrops, byteDrops, gaps)
                            ?: DiagnosticZipExporter.export(
                                appContext, snapshot, rawBanks, bankDrops, byteDrops, gaps,
                            )
                        log("diagnostics: verified $result (${rawBanks.size} raw bytes, $bankDrops dropped banks / $byteDrops omitted bytes, $gaps sequence gaps)")
                        notifyUser("Saved $result")
                    } catch (e: Exception) {
                        log("diagnostics: ZIP export failed ($e)")
                        notifyUser("Diagnostic export failed: ${e.message}")
                    } finally {
                        finishWorker(thread)
                    }
                }
                workHandler.post(poll)
            } catch (e: Exception) {
                log("diagnostics: capture start failed ($e)")
                runCatching(diagnosticFinish)
                notifyUser("Diagnostic capture failed: ${e.message}")
                finishWorker(thread)
            }
        }
        return true
    }

    private fun notifyUser(message: String) {
        val owner = synchronized(lock) { activity.get() } ?: return
        owner.runOnUiThread {
            android.widget.Toast.makeText(owner, message, android.widget.Toast.LENGTH_LONG).show()
        }
    }

    private fun finishWorker(finished: android.os.HandlerThread) {
        synchronized(lock) {
            if (worker === finished) worker = null
        }
        finished.quitSafely()
    }
}
