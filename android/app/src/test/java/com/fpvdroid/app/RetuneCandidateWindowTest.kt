package com.fpvdroid.app

import org.junit.Assert.assertEquals
import org.junit.Test

class RetuneCandidateWindowTest {
    @Test fun delayedTuneGetsItsFullMeasurementWindowAfterStatusConfirmsFrequency() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(100)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(1_399, false))
        assertEquals(RetuneCandidateProgress.WAITING, window.update(2_500, true))
        assertEquals(RetuneCandidateProgress.WAITING, window.update(3_799, true))
        assertEquals(RetuneCandidateProgress.READY, window.update(3_800, true))
    }

    @Test fun tuneThatNeverAppearsIsBounded() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(0)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(3_999, false))
        assertEquals(RetuneCandidateProgress.TIMED_OUT, window.update(4_000, false))
    }

    @Test fun firstFrequencyMatchAfterTuneDeadlineIsRejected() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(0)
        assertEquals(RetuneCandidateProgress.TIMED_OUT, window.update(4_001, true))
    }

    @Test fun frequencyLossAfterTuneDeadlineTimesOutImmediately() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(0)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(100, true))
        assertEquals(RetuneCandidateProgress.TIMED_OUT, window.update(4_100, false))
    }

    @Test fun interruptedFrequencyMatchRestartsMeasurementWindow() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(0)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(100, true))
        assertEquals(RetuneCandidateProgress.WAITING, window.update(500, false))
        assertEquals(RetuneCandidateProgress.WAITING, window.update(1_799, true))
        assertEquals(RetuneCandidateProgress.READY, window.update(3_099, true))
    }

    @Test fun finalReacquisitionCanContinueAfterMinimumSettleWindow() {
        val window = RetuneCandidateWindow(measurementWindowMs = 1_300, tuneTimeoutMs = 4_000)
        window.start(100)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(200, true))
        assertEquals(RetuneCandidateProgress.READY, window.update(1_500, true))
        assertEquals(1_300L, window.matchedElapsedMs(1_500))
        assertEquals(3_900L, window.matchedElapsedMs(4_100))
    }

    @Test fun zeroBasedMonotonicClockIsSupported() {
        val window = RetuneCandidateWindow(measurementWindowMs = 100, tuneTimeoutMs = 400)
        window.start(0)
        assertEquals(RetuneCandidateProgress.WAITING, window.update(0, true))
        assertEquals(RetuneCandidateProgress.READY, window.update(100, true))
    }
}
