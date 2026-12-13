package com.fpvdroid.app

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OpticalSequenceGenerationTest {
    @Test
    fun callbacksFromStoppedRunStayInvalidAfterRetry() {
        val generations = OpticalSequenceGeneration()
        val firstRun = generations.begin()

        generations.invalidate()
        val retry = generations.begin()

        // Both runs may have a transition numbered 1; only the run token distinguishes them.
        assertFalse(generations.isCurrent(firstRun))
        assertTrue(generations.isCurrent(retry))
    }

    @Test
    fun callbacksFromFailedRunStayInvalidAfterNextStart() {
        val generations = OpticalSequenceGeneration()
        val failedRun = generations.begin()

        generations.invalidate()
        val nextRun = generations.begin()

        assertFalse(generations.isCurrent(failedRun))
        assertTrue(generations.isCurrent(nextRun))
    }
}
