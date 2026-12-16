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
