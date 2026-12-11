package com.fpvdroid.app

import org.junit.Assert.*
import org.junit.Test

class RetuneSweepTest {
    @Test fun boundedPlanIsCentredAndUsesTunerStep() {
        assertEquals(listOf(5_799_000_000.0, 5_799_250_000.0, 5_799_500_000.0, 5_799_750_000.0,
            5_800_000_000.0, 5_800_250_000.0, 5_800_500_000.0, 5_800_750_000.0, 5_801_000_000.0),
            RetuneSweep.plan(5_800_000_000.0, 1_000_000.0, 250_000.0))
    }

    @Test fun planClipsAtHardwareLimitsWithoutLosingCentre() {
        val plan = RetuneSweep.plan(5_300_500_000.0, 1_000_000.0, 250_000.0)
        assertTrue(plan.isNotEmpty())
        assertTrue(plan.all { it in RetuneSweep.MIN_TUNE_HZ..RetuneSweep.MAX_TUNE_HZ })
        assertTrue(plan.all { it >= 5_299_500_000.0 && it <= 5_301_500_000.0 })
        assertTrue(plan.contains(5_300_500_000.0))
    }

    @Test fun configuredRangeChangesOnlyTheBoundedSweepWindow() {
        val halfMHz = RetuneSweep.plan(5.8e9, 500_000.0, 250_000.0)
        val twoMHz = RetuneSweep.plan(5.8e9, 2_000_000.0, 250_000.0)
        assertEquals(5.7995e9, halfMHz.first(), 0.0)
        assertEquals(5.8005e9, halfMHz.last(), 0.0)
        assertEquals(17, twoMHz.size)
        assertEquals(5.798e9, twoMHz.first(), 0.0)
        assertEquals(5.802e9, twoMHz.last(), 0.0)
    }

    @Test fun equalScoresUseStaticThenLockThenSyncTieBreaks() {
        val staticTie = listOf(
            RetuneMeasurement(5.800e9, true, 12L, 0.20f, 0.80f, 10f, true),
            RetuneMeasurement(5.801e9, true, 12L, 0.10f, 0.56f, 10f, true),
        )
        assertEquals(5.801e9, RetuneSweep.rank(staticTie)!!.frequencyHz, 0.0)

        val lockTie = listOf(
            RetuneMeasurement(5.800e9, true, 12L, 0.20f, 0.80f, 10f, true),
            RetuneMeasurement(5.801e9, true, 12L, 0.20f, 0.60f, 20f, true),
        )
        assertEquals(5.800e9, RetuneSweep.rank(lockTie)!!.frequencyHz, 0.0)

        val syncTie = listOf(
            RetuneMeasurement(5.800e9, true, 12L, 0.20f, 0.80f, 10f, true),
            RetuneMeasurement(5.801e9, true, 12L, 0.20f, 0.80f, 20f, false),
        )
        assertEquals(5.801e9, RetuneSweep.rank(syncTie)!!.frequencyHz, 0.0)
    }

    @Test fun invalidPlansAreRejected() {
        assertTrue(RetuneSweep.plan(Double.NaN, 1.0, 1.0).isEmpty())
        assertTrue(RetuneSweep.plan(5.8e9, -1.0, 1.0).isEmpty())
        assertTrue(RetuneSweep.plan(5.8e9, 1.0, 0.0).isEmpty())
        assertTrue(RetuneSweep.plan(5.2e9, 1.0, 1.0).isEmpty())
    }

    @Test fun decodedPictureQualityWinsAndCarrierWithoutVideoIsRejected() {
        val candidates = listOf(
            RetuneMeasurement(5.800e9, false, 0L, 0f, 1f, 30f, true),
            RetuneMeasurement(5.801e9, true, 12L, 0.45f, 0.95f, 18f, true),
            RetuneMeasurement(5.802e9, true, 12L, 0.12f, 0.90f, 15f, true),
        )
        assertEquals(5.802e9, RetuneSweep.rank(candidates)!!.frequencyHz, 0.0)
        assertNull(RetuneSweep.rank(listOf(candidates.first())))
    }

    @Test fun lifecycleReturnsBestCandidateAndRestoresWhenNoneUsable() {
        val sweep = RetuneSweep(halfRangeHz = 250_000.0, stepHz = 250_000.0)
        assertTrue(sweep.start(5.8e9))
        val first = sweep.currentHz!!
        assertTrue(sweep.submit(RetuneMeasurement(first, true, 12L, 0.3f, 0.8f, 15f, true)))
        assertEquals(5.8e9, sweep.advance()!!, 0.0)
        val centre = sweep.currentHz!!
        assertTrue(sweep.submit(RetuneMeasurement(centre, true, 12L, 0.1f, 0.95f, 18f, true)))
        assertEquals(5.80025e9, sweep.advance()!!, 0.0)
        val last = sweep.currentHz!!
        assertTrue(sweep.submit(RetuneMeasurement(last, false, 0L, 1f, 0f, 0f, false)))
        assertEquals(centre, sweep.advance()!!, 0.0)
        assertEquals(RetunePhase.TUNE_BEST, sweep.phase)
        assertTrue(sweep.confirmFinalTune())
        assertEquals(RetunePhase.FINISHED, sweep.phase)

        val empty = RetuneSweep(halfRangeHz = 0.0)
        assertTrue(empty.start(5.8e9))
        val only = empty.currentHz!!
        assertTrue(empty.submit(RetuneMeasurement(only, false, 0L, 1f, 0f, 0f, false)))
        assertEquals(5.8e9, empty.advance()!!, 0.0)
        assertEquals(RetunePhase.RESTORE_ORIGINAL, empty.phase)
        assertTrue(empty.confirmRestored())
    }

    @Test fun cancellationRequestsOriginalFrequency() {
        val sweep = RetuneSweep()
        assertTrue(sweep.start(5.8e9))
        assertEquals(5.8e9, sweep.cancel()!!, 0.0)
        assertTrue(sweep.cancelled)
        assertEquals(RetunePhase.RESTORE_ORIGINAL, sweep.phase)
        assertTrue(sweep.confirmRestored())
    }
}
