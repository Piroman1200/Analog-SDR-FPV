package com.fpvdroid.app

/**
 * Bounded, deterministic aggregation of opt-in host-pipeline samples.
 *
 * A decoded bank can produce many raster rows (and, in fusion, multiple decoder-path
 * observations). Count its host-stage timings once by emitting-bank identity.
 */
internal class OpticalPipelineAccumulator(
    private val maxSamples: Int = 256,
    private val maxSeenKeys: Int = 512,
) {
    private val samples = LinkedHashMap<String, LongArray>()
    private val seenKeys = LinkedHashSet<String>()

    init {
        require(maxSamples > 0)
        require(maxSeenKeys >= maxSamples)
    }

    /** Returns true only when this is a new, complete, strictly ordered bank sample. */
    fun add(
        bankGeneration: Long,
        bankSequence: Long,
        callbackNs: Long,
        enqueueNs: Long,
        dspDequeueNs: Long,
        demodStartNs: Long,
        demodCompleteNs: Long,
        decodeEnqueueNs: Long,
        decodeDequeueNs: Long,
        decodeStartNs: Long,
        lineCallbackNs: Long,
    ): Boolean {
        if (bankSequence <= 0L) return false
        val key = "$bankGeneration:$bankSequence"
        if (seenKeys.contains(key)) return false
        val boundaries = longArrayOf(
            callbackNs, enqueueNs, dspDequeueNs, demodStartNs, demodCompleteNs,
            decodeEnqueueNs, decodeDequeueNs, decodeStartNs, lineCallbackNs,
        )
        if (boundaries.any { it == 0L }) return false
        for (i in 1 until boundaries.size) {
            if (boundaries[i] <= boundaries[i - 1]) return false
        }

        val intervals = try {
            longArrayOf(
                Math.subtractExact(enqueueNs, callbackNs),
                Math.subtractExact(dspDequeueNs, enqueueNs),
                Math.subtractExact(demodCompleteNs, demodStartNs),
                Math.subtractExact(decodeDequeueNs, decodeEnqueueNs),
                Math.subtractExact(lineCallbackNs, decodeStartNs),
            )
        } catch (_: ArithmeticException) {
            return false
        }
        samples[key] = intervals
        seenKeys.add(key)
        while (samples.size > maxSamples) samples.remove(samples.keys.first())
        while (seenKeys.size > maxSeenKeys) seenKeys.remove(seenKeys.first())
        return true
    }

    fun size(): Int = samples.size

    fun medianMs(stage: Int): Double? {
        require(stage in 0..4)
        val values = samples.values.map { it[stage] }.sorted()
        if (values.isEmpty()) return null
        val middle = values.size / 2
        val ns = if (values.size % 2 == 0)
            (values[middle - 1].toDouble() + values[middle].toDouble()) * 0.5
        else values[middle].toDouble()
        return ns / 1e6
    }

    fun clear() {
        samples.clear()
        seenKeys.clear()
    }
}

/** Zero denotes a missing timestamp in the diagnostic JSON; signed non-zero nanoTime values are valid. */
internal fun hasValidMonotonicTimestamp(timestampNs: Long): Boolean = timestampNs != 0L

/** Split the Android target's three monotonic timestamps into independently reportable intervals. */
internal data class OpticalPresentationIntervals(
    val requestToVsyncMs: Double,
    val vsyncToPresentMs: Double,
)

internal fun opticalPresentationIntervals(
    requestTimeNs: Long,
    frameTimeNs: Long,
    presentationTimeNs: Long,
): OpticalPresentationIntervals? {
    // System.nanoTime() has an arbitrary origin: negative values are valid. Zero is
    // reserved here for missing JSON fields; ordering, not sign, defines monotonicity.
    if (requestTimeNs == 0L || frameTimeNs == 0L || presentationTimeNs == 0L) return null
    val requestToVsyncNs: Long
    val vsyncToPresentNs: Long
    try {
        requestToVsyncNs = Math.subtractExact(frameTimeNs, requestTimeNs)
        vsyncToPresentNs = Math.subtractExact(presentationTimeNs, frameTimeNs)
    } catch (_: ArithmeticException) {
        return null
    }
    if (requestToVsyncNs < 0L || vsyncToPresentNs < 0L) return null
    return OpticalPresentationIntervals(
        requestToVsyncNs / 1e6,
        vsyncToPresentNs / 1e6,
    )
}


/** Whether a poll contains new telemetry or a changed cumulative drop counter. */
internal fun opticalTelemetryHasUpdates(
    drainedRows: Int,
    bankCount: Int,
    presentationCount: Int,
    dropped: Long,
    previousDropped: Long,
    presentationDrops: Long,
    previousPresentationDrops: Long,
): Boolean = drainedRows > 0 || bankCount > 0 || presentationCount > 0 ||
    dropped != previousDropped || presentationDrops != previousPresentationDrops

/** Drain immediately after a full batch; back off briefly when the native queue is caught up. */
internal fun opticalPollDelayMs(drainedRows: Int, batchLimit: Int = 4096): Long {
    require(batchLimit > 0)
    return if (drainedRows >= batchLimit) 0L else 12L
}
