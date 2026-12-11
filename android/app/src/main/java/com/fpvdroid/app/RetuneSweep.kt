package com.fpvdroid.app

import kotlin.math.abs
import kotlin.math.floor

/**
 * Deterministic Android-side model for the one-shot analog retune workflow.
 *
 * The native planner/ranker in native/radio/retune.* remains the reference implementation.
 * This class mirrors its bounded 250 kHz plan and quality ranking so the Android UI can
 * orchestrate the existing watch/status API without adding a second native control path.
 */
internal data class RetuneMeasurement(
    val frequencyHz: Double,
    val usableVideo: Boolean,
    val decodedFrames: Long,
    val staticNoise: Float,
    val lockFraction: Float,
    val syncSnrDb: Float,
    val colourValid: Boolean,
    val burstErrorRad: Float = 0f,
)

internal data class RetuneDecision(
    val frequencyHz: Double,
    val score: Float,
    val measurement: RetuneMeasurement,
)

internal enum class RetunePhase { IDLE, MEASURING, TUNE_BEST, RESTORE_ORIGINAL, FINISHED }

internal class RetuneSweep(
    private val halfRangeHz: Double = DEFAULT_HALF_RANGE_HZ,
    private val stepHz: Double = DEFAULT_STEP_HZ,
    private val minHz: Double = MIN_TUNE_HZ,
    private val maxHz: Double = MAX_TUNE_HZ,
) {
    var phase: RetunePhase = RetunePhase.IDLE
        private set
    var originalHz: Double = 0.0
        private set
    private var plan: List<Double> = emptyList()
    private var index = 0
    private val measurements = mutableListOf<RetuneMeasurement>()
    var decision: RetuneDecision? = null
        private set
    var cancelled: Boolean = false
        private set

    val currentHz: Double?
        get() = if (phase == RetunePhase.MEASURING) plan.getOrNull(index) else null

    fun start(centreHz: Double): Boolean {
        if (phase != RetunePhase.IDLE && phase != RetunePhase.FINISHED) return false
        val next = plan(centreHz, halfRangeHz, stepHz, minHz, maxHz)
        if (next.isEmpty()) return false
        originalHz = centreHz
        plan = next
        index = 0
        measurements.clear()
        decision = null
        cancelled = false
        phase = RetunePhase.MEASURING
        return true
    }

    /** Accept exactly one measurement for the frequency currently being evaluated. */
    fun submit(measurement: RetuneMeasurement): Boolean {
        val expected = currentHz ?: return false
        if (!measurement.frequencyHz.isFinite() || abs(measurement.frequencyHz - expected) > 1.0) return false
        if (measurements.size != index) return false
        measurements += measurement
        return true
    }

    /**
     * Move to the next candidate, or request the best valid candidate / restoration.
     * The caller must tune to the returned frequency and confirm the corresponding terminal action.
     */
    fun advance(): Double? {
        if (phase != RetunePhase.MEASURING || measurements.size != index + 1) return null
        index++
        if (index < plan.size) return plan[index]
        decision = rank(measurements)
        return if (decision != null) {
            phase = RetunePhase.TUNE_BEST
            decision!!.frequencyHz
        } else {
            phase = RetunePhase.RESTORE_ORIGINAL
            originalHz
        }
    }

    fun cancel(): Double? {
        if (phase != RetunePhase.MEASURING && phase != RetunePhase.TUNE_BEST) return null
        cancelled = true
        decision = null
        phase = RetunePhase.RESTORE_ORIGINAL
        return originalHz
    }

    fun confirmFinalTune(): Boolean {
        if (phase != RetunePhase.TUNE_BEST) return false
        phase = RetunePhase.FINISHED
        return true
    }

    fun confirmRestored(): Boolean {
        if (phase != RetunePhase.RESTORE_ORIGINAL) return false
        phase = RetunePhase.FINISHED
        return true
    }

    companion object {
        const val DEFAULT_HALF_RANGE_HZ = 1_000_000.0
        const val DEFAULT_STEP_HZ = 250_000.0
        const val MIN_TUNE_HZ = 5_300_000_000.0
        const val MAX_TUNE_HZ = 6_000_000_000.0

        /** Centre-relative grid, clipped to both the local range and the tuner limits. */
        fun plan(centreHz: Double, halfRangeHz: Double, stepHz: Double,
                 minHz: Double = MIN_TUNE_HZ, maxHz: Double = MAX_TUNE_HZ): List<Double> {
            if (!centreHz.isFinite() || !halfRangeHz.isFinite() || !stepHz.isFinite() ||
                !minHz.isFinite() || !maxHz.isFinite() || halfRangeHz < 0.0 ||
                stepHz <= 0.0 || minHz > maxHz || centreHz !in minHz..maxHz) return emptyList()
            val low = maxOf(minHz, centreHz - halfRangeHz)
            val high = minOf(maxHz, centreHz + halfRangeHz)
            val below = floor((centreHz - low) / stepHz).toInt()
            val above = floor((high - centreHz) / stepHz).toInt()
            if (below.toLong() + above > MAX_PLAN_STEPS) return emptyList()
            return (-below..above).map { centreHz + it * stepHz }
                .filter { it >= low - 0.5 && it <= high + 0.5 && it in minHz..maxHz }
                .distinct()
        }

        /** Static is dominant; continuity and sync stability prevent a quiet but unusable picture winning. */
        fun rank(candidates: List<RetuneMeasurement>): RetuneDecision? {
            var best: RetuneDecision? = null
            var bestSync = Float.NEGATIVE_INFINITY
            for (candidate in candidates) {
                if (!candidate.frequencyHz.isFinite() || candidate.frequencyHz <= 0.0 ||
                    !candidate.usableVideo || candidate.decodedFrames <= 0L ||
                    !candidate.staticNoise.isFinite() || candidate.staticNoise !in 0f..1f ||
                    !candidate.lockFraction.isFinite() || candidate.lockFraction !in 0f..1f ||
                    !candidate.syncSnrDb.isFinite() || !candidate.burstErrorRad.isFinite()) continue
                val sync = (candidate.syncSnrDb / 20f).coerceIn(0f, 1f)
                val colour = if (candidate.colourValid) (1f - abs(candidate.burstErrorRad) / 1.2f).coerceIn(0f, 1f) else 0f
                val score = (0.60f * (1f - candidate.staticNoise) +
                    0.25f * candidate.lockFraction + 0.10f * sync + 0.05f * colour).coerceIn(0f, 1f)
                val next = RetuneDecision(candidate.frequencyHz, score, candidate)
                val old = best
                if (old == null || score > old.score ||
                    (score == old.score && (candidate.staticNoise < old.measurement.staticNoise ||
                        (candidate.staticNoise == old.measurement.staticNoise &&
                            (candidate.lockFraction > old.measurement.lockFraction ||
                                (candidate.lockFraction == old.measurement.lockFraction && sync > bestSync)))))) {
                    best = next
                    bestSync = sync
                }
            }
            return best
        }

        private const val MAX_PLAN_STEPS = 100_000
    }
}
