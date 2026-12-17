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
        if (boundaries.any { it <= 0L }) return false
        for (i in 1 until boundaries.size) {
            if (boundaries[i] <= boundaries[i - 1]) return false
        }

        val intervals = longArrayOf(
            enqueueNs - callbackNs,
            dspDequeueNs - enqueueNs,
            demodCompleteNs - demodStartNs,
            decodeDequeueNs - decodeEnqueueNs,
            lineCallbackNs - decodeStartNs,
        )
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
    if (requestTimeNs <= 0L || frameTimeNs < requestTimeNs || presentationTimeNs < frameTimeNs)
        return null
    return OpticalPresentationIntervals(
        (frameTimeNs - requestTimeNs) / 1e6,
        (presentationTimeNs - frameTimeNs) / 1e6,
    )
}
