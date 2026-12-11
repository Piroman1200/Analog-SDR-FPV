package com.fpvdroid.app

/**
 * Bounds waiting for a retune command to appear in radio status, then requires a complete
 * stable acquisition/measurement interval while that frequency remains selected.
 */
internal enum class RetuneCandidateProgress { WAITING, READY, TIMED_OUT }

internal class RetuneCandidateWindow(
    private val measurementWindowMs: Long = 1_300L,
    private val tuneTimeoutMs: Long = 4_000L,
) {
    private var startedAtMs = -1L
    private var matchedAtMs = -1L

    fun start(nowMs: Long) {
        startedAtMs = nowMs
        matchedAtMs = -1L
    }

    fun matchedElapsedMs(nowMs: Long): Long =
        if (matchedAtMs < 0L || nowMs < matchedAtMs) -1L else nowMs - matchedAtMs

    fun update(nowMs: Long, frequencyMatches: Boolean): RetuneCandidateProgress {
        if (startedAtMs < 0L || nowMs < startedAtMs) start(nowMs)
        if (!frequencyMatches) {
            matchedAtMs = -1L
            return if (nowMs - startedAtMs >= tuneTimeoutMs)
                RetuneCandidateProgress.TIMED_OUT else RetuneCandidateProgress.WAITING
        }
        if (matchedAtMs < 0L && nowMs - startedAtMs >= tuneTimeoutMs)
            return RetuneCandidateProgress.TIMED_OUT
        if (matchedAtMs < 0L) matchedAtMs = nowMs
        return if (nowMs - matchedAtMs >= measurementWindowMs)
            RetuneCandidateProgress.READY else RetuneCandidateProgress.WAITING
    }
}
