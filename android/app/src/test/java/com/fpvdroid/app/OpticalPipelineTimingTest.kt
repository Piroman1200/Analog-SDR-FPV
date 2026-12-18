package com.fpvdroid.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class OpticalPipelineTimingTest {
    private fun add(acc: OpticalPipelineAccumulator, generation: Long, sequence: Long, base: Long): Boolean =
        acc.add(
            bankGeneration = generation,
            bankSequence = sequence,
            callbackNs = base,
            enqueueNs = base + 100_000,
            dspDequeueNs = base + 300_000,
            demodStartNs = base + 400_000,
            demodCompleteNs = base + 800_000,
            decodeEnqueueNs = base + 810_000,
            decodeDequeueNs = base + 900_000,
            decodeStartNs = base + 910_000,
            lineCallbackNs = base + 1_000_000,
        )

    @Test fun deduplicatesRowsByEmittingBankAndSeparatesGenerations() {
        val acc = OpticalPipelineAccumulator()
        assertTrue(add(acc, 7, 42, 1_000_000))
        // A second raster row from the same emitting bank must not count its timings again.
        assertFalse(add(acc, 7, 42, 9_000_000))
        // A stream-generation change makes the same sequence number a distinct bank identity.
        assertTrue(add(acc, 8, 42, 11_000_000))
        assertEquals(2, acc.size())
    }

    @Test fun rejectsIncompleteOrNonMonotonicSamplesWithoutConsumingIdentity() {
        val acc = OpticalPipelineAccumulator()
        assertFalse(acc.add(1, 5, 1, 2, 3, 4, 5, 6, 7, 8, 0))
        assertFalse(acc.add(1, 5, 1, 2, 3, 4, 5, 6, 8, 7, 9))
        // A corrected record for the same bank can still be accepted.
        assertTrue(add(acc, 1, 5, 1_000_000))
        assertEquals(1, acc.size())
    }

    @Test fun computesStageMediansInMillisecondsAndClears() {
        val acc = OpticalPipelineAccumulator()
        assertTrue(add(acc, 1, 1, 1_000_000))
        assertTrue(add(acc, 1, 2, 3_000_000))
        assertEquals(0.1, acc.medianMs(0)!!, 1e-9)
        assertEquals(0.2, acc.medianMs(1)!!, 1e-9)
        assertEquals(0.4, acc.medianMs(2)!!, 1e-9)
        assertEquals(0.09, acc.medianMs(3)!!, 1e-9)
        assertEquals(0.09, acc.medianMs(4)!!, 1e-9)
        acc.clear()
        assertEquals(0, acc.size())
        assertNull(acc.medianMs(0))
    }

    @Test fun boundsRetainedSamplesAndDeduplicationKeys() {
        val acc = OpticalPipelineAccumulator(maxSamples = 2, maxSeenKeys = 2)
        assertTrue(add(acc, 1, 1, 1_000_000))
        assertTrue(add(acc, 1, 2, 3_000_000))
        assertTrue(add(acc, 1, 3, 5_000_000))
        assertEquals(2, acc.size())
        assertFalse(add(acc, 1, 3, 7_000_000))
    }

    @Test fun acceptsSignedMonotonicClockValuesAndRejectsOverflow() {
        val acc = OpticalPipelineAccumulator()
        assertTrue(add(acc, 1, 1, -10_000_000))
        assertEquals(1, acc.size())

        // The sequence is ordered, but the second subtraction cannot fit in a signed Long.
        assertFalse(acc.add(
            bankGeneration = 2,
            bankSequence = 1,
            callbackNs = Long.MIN_VALUE,
            enqueueNs = Long.MIN_VALUE + 1,
            dspDequeueNs = Long.MAX_VALUE - 7,
            demodStartNs = Long.MAX_VALUE - 6,
            demodCompleteNs = Long.MAX_VALUE - 5,
            decodeEnqueueNs = Long.MAX_VALUE - 4,
            decodeDequeueNs = Long.MAX_VALUE - 3,
            decodeStartNs = Long.MAX_VALUE - 2,
            lineCallbackNs = Long.MAX_VALUE - 1,
        ))
    }

    @Test fun acceptsSignedNonZeroMonotonicTimestampOrigins() {
        assertTrue(hasValidMonotonicTimestamp(-10L))
        assertTrue(hasValidMonotonicTimestamp(10L))
        assertFalse(hasValidMonotonicTimestamp(0L))
    }

    @Test fun splitsOnlyOrderedMonotonicPresentationTimestamps() {
        val timing = opticalPresentationIntervals(1_000_000, 3_000_000, 8_000_000)!!
        assertEquals(2.0, timing.requestToVsyncMs, 1e-9)
        assertEquals(5.0, timing.vsyncToPresentMs, 1e-9)
        assertNull(opticalPresentationIntervals(0, 3, 8))
        assertNull(opticalPresentationIntervals(4, 3, 8))
        assertNull(opticalPresentationIntervals(4, 8, 7))
        // Equal monotonic timestamps are valid zero-duration boundaries.
        assertEquals(0.0, opticalPresentationIntervals(4, 4, 4)!!.requestToVsyncMs, 0.0)
        val signedClock = opticalPresentationIntervals(-10_000_000, -8_000_000, -3_000_000)!!
        assertEquals(2.0, signedClock.requestToVsyncMs, 1e-9)
        assertEquals(5.0, signedClock.vsyncToPresentMs, 1e-9)
        assertNull(opticalPresentationIntervals(Long.MIN_VALUE, Long.MAX_VALUE - 1, Long.MAX_VALUE))
    }
    @Test fun idleOpticalPollDoesNotRepublishUnchangedTelemetry() {
        assertFalse(opticalTelemetryHasUpdates(0, 0, 0, 12, 12, 3, 3))
        assertTrue(opticalTelemetryHasUpdates(1, 0, 0, 12, 12, 3, 3))
        assertTrue(opticalTelemetryHasUpdates(0, 1, 0, 12, 12, 3, 3))
        assertTrue(opticalTelemetryHasUpdates(0, 0, 1, 12, 12, 3, 3))
        assertTrue(opticalTelemetryHasUpdates(0, 0, 0, 13, 12, 3, 3))
        assertTrue(opticalTelemetryHasUpdates(0, 0, 0, 12, 12, 4, 3))
    }

    @Test fun opticalPollImmediatelyDrainsAFullBatchAndBrieflyBacksOffWhenCaughtUp() {
        assertEquals(0L, opticalPollDelayMs(4096))
        assertEquals(0L, opticalPollDelayMs(5000))
        assertEquals(12L, opticalPollDelayMs(4095))
        assertEquals(12L, opticalPollDelayMs(0))
    }


}
