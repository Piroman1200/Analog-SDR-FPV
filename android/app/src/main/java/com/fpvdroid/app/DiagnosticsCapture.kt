package com.fpvdroid.app

import org.json.JSONException
import org.json.JSONObject
import org.json.JSONArray
import android.os.Build
import android.os.PowerManager
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import android.os.Environment
import android.os.StatFs

/**
 * Explicitly triggered diagnostic session. Time mode lasts five seconds; byte mode lasts until the
 * native raw-payload budget is reached or input stops. There is deliberately no rolling history:
 * samples before begin() are never retained or exported.
 */
enum class DiagnosticCaptureMode(val nativeId: Int, val label: String, val durationNanos: Long?) {
    FIVE_SECONDS(0, "5 seconds", DiagnosticsCapture.DURATION_NANOS),
    TWENTY_FOUR_MIB(1, "24 MiB", null),
}

internal class DiagnosticsCapture(
    private val durationNanos: Long? = DURATION_NANOS,
    private val maxTelemetryBytes: Int = MAX_SAMPLE_TELEMETRY_BYTES,
) {
    data class Snapshot(
        val startElapsedRealtimeNs: Long,
        val endElapsedRealtimeNs: Long,
        val startWallClockMs: Long,
        val endWallClockMs: Long,
        val telemetryJsonl: String,
        val sampleCount: Int,
        val droppedSamples: Long,
        val mode: DiagnosticCaptureMode = DiagnosticCaptureMode.FIVE_SECONDS,
        val stopReason: String = "time_limit",
    )

    private val telemetry = StringBuilder()
    private var sampleCount = 0
    private var startWallClockMillis: Long = 0L
    private var startNanos: Long? = null
    private var endNanos: Long? = null
    private var lastTimestampNanos = Long.MIN_VALUE
    private var droppedSamples = 0L
    private var telemetryBytes = 0
    private var telemetryLimitReached = false

    init {
        require(durationNanos == null || durationNanos > 0)
        require(maxTelemetryBytes > 0)
    }

    @Synchronized
    fun begin(
        buttonPressedElapsedRealtimeNanos: Long,
        wallClockMillis: Long = System.currentTimeMillis(),
    ): Boolean {
        if (buttonPressedElapsedRealtimeNanos < 0 || startNanos != null) return false
        telemetry.setLength(0)
        sampleCount = 0
        droppedSamples = 0
        telemetryBytes = 0
        telemetryLimitReached = false
        lastTimestampNanos = buttonPressedElapsedRealtimeNanos
        startWallClockMillis = wallClockMillis
        startNanos = buttonPressedElapsedRealtimeNanos
        endNanos = durationNanos?.let { buttonPressedElapsedRealtimeNanos + it }
        return true
    }

    @Synchronized
    fun record(elapsedRealtimeNanos: Long, statusJson: String, latencyJson: String, environmentJson: String = "{}"): Boolean {
        val start = startNanos ?: return false
        val end = endNanos
        if (elapsedRealtimeNanos < start || (end != null && elapsedRealtimeNanos > end) ||
            elapsedRealtimeNanos < lastTimestampNanos) return false
        if (telemetryLimitReached) {
            droppedSamples++
            return false
        }
        // Reject pathological inputs before JSONObject parsing/serialization can amplify
        // their memory footprint. The fixed per-sample ceiling also bounds parser overhead
        // independently of the remaining capture budget.
        val inputChars = statusJson.length.toLong() + latencyJson.length.toLong() +
            environmentJson.length.toLong()
        if (rejectOversizedInput(inputChars)) return false
        val line = JSONObject()
            .put("elapsed_realtime_ns", elapsedRealtimeNanos)
            .put("status", parseTelemetryObject(statusJson))
            .put("latency", parseTelemetryObject(latencyJson))
            .put("environment", parseTelemetryObject(environmentJson))
            .toString() + "\n"
        val lineBytes = line.toByteArray(Charsets.UTF_8).size
        if (lineBytes > maxTelemetryBytes - telemetryBytes) {
            telemetryLimitReached = true
            droppedSamples++
            return false
        }
        lastTimestampNanos = elapsedRealtimeNanos
        telemetry.append(line)
        telemetryBytes += lineBytes
        sampleCount++
        return true
    }

    @Synchronized
    fun recordFailure(elapsedRealtimeNanos: Long, failure: Throwable): Boolean {
        val start = startNanos ?: return false
        val end = endNanos
        if (elapsedRealtimeNanos < start || (end != null && elapsedRealtimeNanos > end) ||
            elapsedRealtimeNanos < lastTimestampNanos) return false
        if (telemetryLimitReached) {
            droppedSamples++
            return false
        }
        val failureChars = failure.javaClass.name.length.toLong() +
            (failure.message?.length?.toLong() ?: 0L)
        if (rejectOversizedInput(failureChars)) return false
        val line = JSONObject()
            .put("elapsed_realtime_ns", elapsedRealtimeNanos)
            .put("event", "telemetry_sample_error")
            .put("error", failure.toString())
            .toString() + "\n"
        val lineBytes = line.toByteArray(Charsets.UTF_8).size
        if (lineBytes > maxTelemetryBytes - telemetryBytes) {
            telemetryLimitReached = true
            droppedSamples++
            return false
        }
        lastTimestampNanos = elapsedRealtimeNanos
        telemetry.append(line)
        telemetryBytes += lineBytes
        sampleCount++
        return true
    }

    /**
     * Bound raw input before parsing: JSONObject can expand strings and build an object tree
     * substantially larger than the source JSON. Keep each sample's source below both a
     * fixed ceiling and a conservative fraction of the remaining serialized-byte budget.
     */
    private fun rejectOversizedInput(inputChars: Long): Boolean {
        val remainingBytes = (maxTelemetryBytes - telemetryBytes).coerceAtLeast(0)
        val maxInputChars = minOf(
            MAX_SAMPLE_INPUT_CHARS.toLong(),
            remainingBytes.toLong() / INPUT_TO_OUTPUT_HEADROOM,
        )
        if (inputChars <= maxInputChars) return false
        telemetryLimitReached = true
        droppedSamples++
        return true
    }

    private fun parseTelemetryObject(value: String): JSONObject = try {
        JSONObject(value)
    } catch (failure: JSONException) {
        JSONObject().put("_raw_unparsed_json", value).put("_parse_error", failure.toString())
    }

    @Synchronized
    fun isActive(nowElapsedRealtimeNanos: Long): Boolean {
        val start = startNanos ?: return false
        val end = endNanos
        return nowElapsedRealtimeNanos >= start && (end == null || nowElapsedRealtimeNanos < end)
    }

    @Synchronized
    fun finish(
        actualEndElapsedRealtimeNanos: Long,
        wallClockMillis: Long = System.currentTimeMillis(),
        mode: DiagnosticCaptureMode = DiagnosticCaptureMode.FIVE_SECONDS,
        stopReason: String = if (mode == DiagnosticCaptureMode.FIVE_SECONDS) "time_limit" else "unknown",
    ): Snapshot? {
        val start = startNanos ?: return null
        val plannedEnd = endNanos
        val end = if (plannedEnd != null) actualEndElapsedRealtimeNanos.coerceIn(start, plannedEnd)
                 else actualEndElapsedRealtimeNanos.coerceAtLeast(start)
        val snapshot = Snapshot(
            start, end, startWallClockMillis, wallClockMillis,
            telemetry.toString(), sampleCount, droppedSamples, mode, stopReason,
        )
        startNanos = null
        endNanos = null
        telemetry.setLength(0)
        sampleCount = 0
        telemetryBytes = 0
        telemetryLimitReached = false
        return snapshot
    }

    @Synchronized
    fun sampleCount(): Int = sampleCount

    @Synchronized
    fun remainingNanos(nowElapsedRealtimeNanos: Long): Long {
        val end = endNanos ?: return Long.MAX_VALUE
        return (end - nowElapsedRealtimeNanos).coerceAtLeast(0L)
    }

    companion object {
        const val DURATION_NANOS = 5_000_000_000L
        const val MAX_TELEMETRY_BYTES = 40 * 1024 * 1024
        // Reserve bounded headroom for the mandatory final summary JSONL event.
        const val TELEMETRY_SUMMARY_RESERVE_BYTES = 64 * 1024
        const val MAX_SAMPLE_TELEMETRY_BYTES =
            MAX_TELEMETRY_BYTES - TELEMETRY_SUMMARY_RESERVE_BYTES
        // Raw JSON can expand during parsing/escaping; cap one sample at 256 KiB of input.
        const val MAX_SAMPLE_INPUT_CHARS = 256 * 1024
        private const val INPUT_TO_OUTPUT_HEADROOM = 16L
    }
}


// Process-owned worker: Activity recreation only swaps a weak UI target; it never restarts native capture.
internal object DiagnosticsSession {
    private val lock = Any()
    @Volatile private var worker: ScheduledExecutorService? = null
    private var activity = java.lang.ref.WeakReference<android.app.Activity>(null)

    fun attach(owner: android.app.Activity) {
        synchronized(lock) { activity = java.lang.ref.WeakReference(owner) }
    }

    fun detach(owner: android.app.Activity) {
        synchronized(lock) { if (activity.get() === owner) activity.clear() }
    }

    fun start(
        context: android.content.Context,
        diagnosticStart: () -> String,
        diagnosticStartForMode: ((Int) -> String)? = null,
        diagnosticState: () -> String = { "{\"active\":true}" },
        status: () -> String,
        latency: () -> String,
        diagnosticFinish: (String) -> Long,
        diagnosticSummary: () -> String,
        droppedBanks: () -> Long,
        droppedBytes: () -> Long,
        sequenceGaps: () -> Long,
        log: (String) -> Unit,
        durationNanos: Long? = DiagnosticsCapture.DURATION_NANOS,
        mode: DiagnosticCaptureMode = DiagnosticCaptureMode.FIVE_SECONDS,
        pollIntervalMillis: Long = 100L,
        publishArchive: ((DiagnosticsCapture.Snapshot, File, String, Long, Long, Long) -> String)? = null,
        elapsedRealtimeNanos: () -> Long = { android.os.SystemClock.elapsedRealtimeNanos() },
        storagePreflight: Boolean = true,
        environmentSnapshotProvider: (android.content.Context) -> String = { environmentSnapshot(it) },
    ): Boolean {
        val appContext = context.applicationContext
        val executor: ScheduledExecutorService
        synchronized(lock) {
            if (worker != null) return false
            executor = Executors.newSingleThreadScheduledExecutor { runnable ->
                Thread(runnable, "diagnostic-capture").apply { isDaemon = true }
            }
            worker = executor
        }
        val capture = DiagnosticsCapture(durationNanos = durationNanos)
        executor.execute {
            try {
                if (storagePreflight && (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB ||
                    durationNanos == DiagnosticsCapture.DURATION_NANOS)) {
                    val rawCapacityBytes = if (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB)
                        24L * 1024L * 1024L + 385L * 64L
                    else 40_000_000L * 8L * 5L + 24_415L * 64L + 32L * 1024L * 1024L
                    // Raw staging and the final ZIP coexist until publication completes. Require
                    // space for both even when cache and Downloads share one underlying volume.
                    val requiredStorageBytes = rawCapacityBytes * 2L + 128L * 1024L * 1024L
                    val cacheAvailable = StatFs(appContext.cacheDir.absolutePath).availableBytes
                    val downloadsPath = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
                    val downloadsAvailable = StatFs(downloadsPath.absolutePath).availableBytes
                    if (cacheAvailable < requiredStorageBytes || downloadsAvailable < requiredStorageBytes) {
                        notifyUser(if (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB)
                            "Insufficient free storage for a complete 24 MiB diagnostic capture"
                        else "Insufficient free storage for a complete five-second diagnostic capture")
                        finishWorker(executor)
                        return@execute
                    }
                }
                val startResult = diagnosticStartForMode?.invoke(mode.nativeId) ?: diagnosticStart()
                if (startResult != "ok") {
                    val message = when (startResult) {
                        "receiver_closed" -> "Connect the receiver before capturing diagnostics"
                        "insufficient_memory" -> if (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB)
                            "Not enough available memory for the 24 MiB raw capture" else
                            "Not enough available memory for the complete five-second raw capture"
                        "allocation_failed" -> "Android could not allocate the raw capture buffer; close other apps and retry"
                        "memory_preflight_unsupported" -> "This device does not expose the memory information required for raw capture"
                        else -> "Raw capture could not start ($startResult)"
                    }
                    log("diagnostics: raw capture start rejected ($startResult)")
                    notifyUser(message)
                    finishWorker(executor)
                    return@execute
                }
                val androidNowNs = elapsedRealtimeNanos()
                val nativeStartState = runCatching { org.json.JSONObject(diagnosticState()) }.getOrNull()
                val nativeElapsedAtStart = nativeStartState?.optLong("elapsed_ns", 0L) ?: 0L
                val startNs = (androidNowNs - nativeElapsedAtStart).coerceAtLeast(0L)
                val startWallClockMs = System.currentTimeMillis() -
                    ((androidNowNs - startNs).coerceAtLeast(0L) / 1_000_000L)
                if (nativeStartState?.optBoolean("active", true) == false) {
                    diagnosticFinish("")
                    notifyUser("The receiver stopped before diagnostic capture could begin")
                    finishWorker(executor)
                    return@execute
                }
                if (!capture.begin(startNs, wallClockMillis = startWallClockMs)) {
                    diagnosticFinish("")
                    notifyUser("Could not start diagnostic capture")
                    finishWorker(executor)
                    return@execute
                }
                notifyUser(if (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB)
                    "Capturing diagnostics until 24 MiB of raw data is reached…"
                else "Capturing diagnostics for 5 seconds…")
                var lastEnvironmentSampleNs = Long.MIN_VALUE
                var environmentJson = "{}"
                lateinit var poll: Runnable
                poll = Runnable {
                    val sampleTimestamp = elapsedRealtimeNanos()
                    var nativeState = org.json.JSONObject()
                    var nativeActive = true
                    var nativeStopReason = "running"
                    try {
                        nativeState = org.json.JSONObject(diagnosticState())
                        nativeActive = nativeState.optBoolean("active", false)
                        nativeStopReason = nativeState.optString("stop_reason", "unknown")
                    } catch (e: Exception) {
                        nativeActive = false
                        nativeStopReason = "state_poll_failed"
                        log("diagnostics: native capture-state poll failed ($e)")
                    }
                    if (capture.isActive(sampleTimestamp) && nativeActive) {
                        try {
                            val statusJson = status()
                            val latencyJson = latency()
                            if (lastEnvironmentSampleNs == Long.MIN_VALUE ||
                                sampleTimestamp - lastEnvironmentSampleNs >= 1_000_000_000L) {
                                environmentJson = environmentSnapshotProvider(appContext)
                                lastEnvironmentSampleNs = sampleTimestamp
                            }
                            capture.record(sampleTimestamp, statusJson, latencyJson, environmentJson)
                        } catch (e: Exception) {
                            capture.recordFailure(sampleTimestamp, e)
                            log("diagnostics: telemetry sample failed ($e)")
                        }
                    }
                    val now = elapsedRealtimeNanos()
                    val timeActive = capture.isActive(now)
                    val continueCapture = timeActive && nativeActive
                    if (continueCapture) {
                        val remainingNanos = capture.remainingNanos(now)
                        val remainingMillis = if (remainingNanos == Long.MAX_VALUE) pollIntervalMillis
                            else ((remainingNanos + 999_999L) / 1_000_000L).coerceAtLeast(1L)
                        executor.schedule(poll, minOf(pollIntervalMillis, remainingMillis), TimeUnit.MILLISECONDS)
                        return@Runnable
                    }
                    try {
                        val nativeElapsed = nativeState.optLong("elapsed_ns", (now - startNs).coerceAtLeast(0L))
                        val actualEnd = if (!nativeActive && nativeStopReason != "state_poll_failed")
                            (startNs + nativeElapsed).coerceIn(startNs, now) else now
                        val stopReason = if (nativeActive && mode == DiagnosticCaptureMode.FIVE_SECONDS)
                            "time_limit" else nativeStopReason
                        val actualEndWallClockMs = System.currentTimeMillis() -
                            ((now - actualEnd).coerceAtLeast(0L) / 1_000_000L)
                        val snapshot = capture.finish(actualEnd, wallClockMillis = actualEndWallClockMs,
                            mode = mode, stopReason = stopReason)
                            ?: throw java.io.IOException("Diagnostic capture state expired")
                        val actualDurationMs = (snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs) / 1_000_000L
                        val captureDetails = "${mode.label}, ${actualDurationMs} ms, ${snapshot.stopReason}"
                        log("diagnostics: $captureDetails; finalizing raw data and exporting archive")
                        notifyUser("Capture ended ($captureDetails); saving files…")
                        // Native raw data stays in RAM throughout the selected capture mode. This call runs on
                        // the diagnostics worker thread and performs the first disk write only after capture stops.
                        val rawFile = File(appContext.cacheDir, "diagnostic-raw-$startNs.bin")
                        val rawByteCount = diagnosticFinish(rawFile.absolutePath)
                        if (rawByteCount < 0L || !rawFile.isFile || rawFile.length() != rawByteCount) {
                            rawFile.delete()
                            throw java.io.IOException("Could not dump the complete RAM-staged raw capture")
                        }
                        val rawSummary = diagnosticSummary()
                        val rawSummaryObject = org.json.JSONObject(rawSummary)
                        val rawPayloadBytes = rawSummaryObject.optLong("payload_bytes", -1L)
                        val rawSamples = rawSummaryObject.optLong("sample_count", -1L)
                        val rawTargetBytes = if (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB)
                            24L * 1024L * 1024L else 1_600_000_000L
                        val byteBudgetReached = rawSummaryObject.optBoolean("byte_budget_reached", false)
                        if (rawSummaryObject.optLong("framed_bytes", -1L) != rawByteCount ||
                            rawPayloadBytes < 0L || rawPayloadBytes > rawTargetBytes ||
                            rawSamples < 0L || rawSamples > Long.MAX_VALUE / 8L ||
                            rawSamples * 8L != rawPayloadBytes ||
                            (mode == DiagnosticCaptureMode.TWENTY_FOUR_MIB &&
                                byteBudgetReached && rawPayloadBytes != rawTargetBytes)) {
                            rawFile.delete()
                            throw java.io.IOException("Raw capture summary violates payload budget or file-size integrity")
                        }
                        val rawLossless = rawSummaryObject.optBoolean("lossless", false)
                        val bankDrops = runCatching(droppedBanks).getOrDefault(0L)
                        val byteDrops = runCatching(droppedBytes).getOrDefault(0L)
                        val gaps = runCatching(sequenceGaps).getOrDefault(0L)
                        val internalTelemetryPath = try {
                            DiagnosticTelemetryStore.save(appContext, snapshot).also {
                                log("diagnostics: verified telemetry snapshot in internal storage at $it (${snapshot.sampleCount} samples)")
                            }
                        } catch (e: Exception) {
                            log("diagnostics: internal telemetry save failed ($e)")
                            null
                        }
                        val result = publishArchive?.invoke(snapshot, rawFile, rawSummary, bankDrops, byteDrops, gaps)
                            ?: DiagnosticZipExporter.export(
                                appContext, snapshot, rawFile, rawSummary, bankDrops, byteDrops, gaps,
                                internalTelemetryPath = internalTelemetryPath,
                            )
                        log("diagnostics: verified $result ($rawByteCount raw bytes, $bankDrops dropped banks / $byteDrops omitted bytes, $gaps sequence gaps; raw summary $rawSummary)")
                        rawFile.delete()
                        val captureIncomplete = !rawLossless || bankDrops > 0L || byteDrops > 0L || gaps > 0L ||
                            !rawSummaryObject.optBoolean("complete", true)
                        if (internalTelemetryPath == null) {
                            notifyUser(if (captureIncomplete) "Saved $result; raw capture INCOMPLETE ($captureDetails); internal telemetry copy failed"
                                else "Saved $result ($captureDetails); internal telemetry copy failed")
                        } else {
                            notifyUser(if (captureIncomplete) "Saved $result; raw capture INCOMPLETE ($captureDetails)"
                                else "Saved $result ($captureDetails) and internal telemetry copy")
                        }
                    } catch (e: Exception) {
                        // If the post-capture dump itself failed, release the retained native RAM
                        // buffer rather than leaving several gigabytes reserved until disconnect.
                        runCatching { diagnosticFinish("") }
                        log("diagnostics: ZIP export failed ($e)")
                        notifyUser("Diagnostic export failed: ${e.message}")
                    } finally {
                        finishWorker(executor)
                    }
                }
                executor.execute(poll)
            } catch (e: Exception) {
                log("diagnostics: capture start failed ($e)")
                runCatching { diagnosticFinish("") }
                notifyUser("Diagnostic capture failed: ${e.message}")
                finishWorker(executor)
            }
        }
        return true
    }

    // Slow device-level readings are sampled once per second on this background worker, never
    // on USB/DSP/decoder/render threads. Unreadable sysfs fields remain null.
    private fun environmentSnapshot(context: android.content.Context): String {
        val cpuFrequencies = JSONArray()
        val cpuRoot = java.io.File("/sys/devices/system/cpu")
        cpuRoot.listFiles { file -> file.name.matches(Regex("cpu\\d+")) }
            ?.sortedBy { it.name.removePrefix("cpu").toIntOrNull() ?: Int.MAX_VALUE }
            ?.forEach { core ->
                fun readFrequency(name: String): Long? = runCatching {
                    java.io.File(core, "cpufreq/$name").readText().trim().toLong()
                }.getOrNull()
                cpuFrequencies.put(
                    JSONObject()
                        .put("core", core.name.removePrefix("cpu").toIntOrNull() ?: JSONObject.NULL)
                        .put("current_frequency_khz", readFrequency("scaling_cur_freq") ?: JSONObject.NULL)
                        .put("minimum_frequency_khz", readFrequency("scaling_min_freq") ?: JSONObject.NULL)
                        .put("maximum_frequency_khz", readFrequency("scaling_max_freq") ?: JSONObject.NULL)
                )
            }

        val thermalZones = JSONArray()
        java.io.File("/sys/class/thermal").listFiles { file -> file.name.startsWith("thermal_zone") }
            ?.sortedBy { it.name }
            ?.forEach { zone ->
                val type = runCatching { java.io.File(zone, "type").readText().trim() }.getOrNull()
                val rawTemperature = runCatching {
                    java.io.File(zone, "temp").readText().trim().toLong()
                }.getOrNull()
                thermalZones.put(
                    JSONObject()
                        .put("zone", zone.name)
                        .put("type", type ?: JSONObject.NULL)
                        .put("temperature_raw", rawTemperature ?: JSONObject.NULL)
                        .put("temperature_unit", "driver_defined_raw")
                )
            }

        val power = context.getSystemService(android.content.Context.POWER_SERVICE) as? PowerManager
        val thermalStatus = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && power != null) {
            runCatching { power.currentThermalStatus }.getOrNull()
        } else null
        return JSONObject()
            .put("cpu_core_frequencies", cpuFrequencies)
            .put("thermal_status", thermalStatus ?: JSONObject.NULL)
            .put("thermal_status_api", if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) "PowerManager.currentThermalStatus" else JSONObject.NULL)
            .put("thermal_zones", thermalZones)
            .toString()
    }

    private fun notifyUser(message: String) {
        val owner = synchronized(lock) { activity.get() } ?: return
        owner.runOnUiThread {
            android.widget.Toast.makeText(owner, message, android.widget.Toast.LENGTH_LONG).show()
        }
    }

    private fun finishWorker(finished: ScheduledExecutorService) {
        synchronized(lock) {
            finished.shutdown()
            if (worker === finished) worker = null
        }
    }
}
