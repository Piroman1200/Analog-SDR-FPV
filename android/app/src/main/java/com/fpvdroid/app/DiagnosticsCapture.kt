package com.fpvdroid.app

import org.json.JSONException
import org.json.JSONObject

/**
 * Explicitly triggered ten-second diagnostic session. There is deliberately no rolling history:
 * samples before begin() are never retained or exported.
 */
internal class DiagnosticsCapture(
    private val durationNanos: Long = DURATION_NANOS,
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

    private val telemetry = StringBuilder()
    private var sampleCount = 0
    private var startWallClockMillis: Long = 0L
    private var startNanos: Long? = null
    private var endNanos: Long? = null
    private var lastTimestampNanos = Long.MIN_VALUE
    private var droppedSamples = 0L

    init {
        require(durationNanos > 0)
    }

    @Synchronized
    fun begin(buttonPressedElapsedRealtimeNanos: Long, wallClockMillis: Long = System.currentTimeMillis()): Boolean {
        if (buttonPressedElapsedRealtimeNanos < 0 || startNanos != null) return false
        telemetry.setLength(0)
        sampleCount = 0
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
        val status = parseTelemetryObject(statusJson)
        val latency = parseTelemetryObject(latencyJson)
        lastTimestampNanos = elapsedRealtimeNanos
        telemetry.append(
            JSONObject()
                .put("elapsed_realtime_ns", elapsedRealtimeNanos)
                .put("status", status)
                .put("latency", latency)
                .toString()
        ).append('\n')
        sampleCount++
        return true
    }

    @Synchronized
    fun recordFailure(elapsedRealtimeNanos: Long, failure: Throwable): Boolean {
        val start = startNanos ?: return false
        val end = endNanos ?: return false
        if (elapsedRealtimeNanos < start || elapsedRealtimeNanos > end ||
            elapsedRealtimeNanos < lastTimestampNanos) return false
        lastTimestampNanos = elapsedRealtimeNanos
        telemetry.append(
            JSONObject()
                .put("elapsed_realtime_ns", elapsedRealtimeNanos)
                .put("event", "telemetry_sample_error")
                .put("error", failure.toString())
                .toString()
        ).append('\n')
        sampleCount++
        return true
    }

    private fun parseTelemetryObject(value: String): JSONObject = try {
        JSONObject(value)
    } catch (failure: JSONException) {
        JSONObject().put("_raw_unparsed_json", value).put("_parse_error", failure.toString())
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
        val snapshot = Snapshot(
            start, end, startWallClockMillis, wallClockMillis,
            telemetry.toString(), sampleCount, droppedSamples,
        )
        startNanos = null
        endNanos = null
        telemetry.setLength(0)
        sampleCount = 0
        return snapshot
    }

    @Synchronized
    fun sampleCount(): Int = sampleCount

    @Synchronized
    fun remainingNanos(nowElapsedRealtimeNanos: Long): Long {
        val end = endNanos ?: return 0L
        return (end - nowElapsedRealtimeNanos).coerceAtLeast(0L)
    }

    companion object {
        const val DURATION_NANOS = 10_000_000_000L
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
        pollIntervalMillis: Long = 100L,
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
                    val sampleTimestamp = elapsedRealtimeNanos()
                    if (capture.isActive(sampleTimestamp)) {
                        try {
                            val statusJson = status()
                            val latencyJson = latency()
                            capture.record(sampleTimestamp, statusJson, latencyJson)
                        } catch (e: Exception) {
                            capture.recordFailure(sampleTimestamp, e)
                            log("diagnostics: telemetry sample failed ($e)")
                        }
                    }
                    val now = elapsedRealtimeNanos()
                    if (capture.isActive(now)) {
                        val remainingNanos = capture.remainingNanos(now)
                        val remainingMillis = ((remainingNanos + 999_999L) / 1_000_000L).coerceAtLeast(1L)
                        workHandler.postDelayed(poll, minOf(pollIntervalMillis, remainingMillis))
                        return@Runnable
                    }
                    try {
                        val snapshot = capture.finish(now)
                            ?: throw java.io.IOException("Diagnostic capture state expired")
                        val rawBanks = diagnosticFinish()
                        val bankDrops = runCatching(droppedBanks).getOrDefault(0L)
                        val byteDrops = runCatching(droppedBytes).getOrDefault(0L)
                        val gaps = runCatching(sequenceGaps).getOrDefault(0L)
                        val internalTelemetryPath = try {
                            DiagnosticTelemetryStore.save(appContext, snapshot).also {
                                log("diagnostics: verified complete telemetry in internal storage at $it (${snapshot.sampleCount} samples)")
                            }
                        } catch (e: Exception) {
                            log("diagnostics: internal telemetry save failed ($e)")
                            null
                        }
                        val result = publishArchive?.invoke(snapshot, rawBanks, bankDrops, byteDrops, gaps)
                            ?: DiagnosticZipExporter.export(
                                appContext, snapshot, rawBanks, bankDrops, byteDrops, gaps,
                                internalTelemetryPath = internalTelemetryPath,
                            )
                        log("diagnostics: verified $result (${rawBanks.size} raw bytes, $bankDrops dropped banks / $byteDrops omitted bytes, $gaps sequence gaps)")
                        if (internalTelemetryPath == null) {
                            notifyUser("Saved $result; internal telemetry copy failed")
                        } else {
                            notifyUser("Saved $result and internal telemetry copy")
                        }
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
