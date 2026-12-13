package com.fpvdroid.app

import org.junit.Assert.*
import org.junit.Test

class OpticalRoiAlignmentTest {
    @Test fun findsTargetAndExcludesUnchangingInset() {
        val alignment = OpticalRoiAlignment()
        // 30 rows by 24 bins follow the black/white target. The lower-right inset does not.
        repeat(4) {
            for (row in 80 until 110) {
                val bins = IntArray(32) { bin ->
                    when {
                        bin >= 20 && row >= 98 -> 120 // live-video inset: no contrast
                        else -> if (it % 2 == 0) 230 else 16
                    }
                }
                alignment.add(row, bins)
            }
        }
        val roi = alignment.detect()
        assertNotNull(roi)
        assertTrue(roi!!.rowBegin >= 80 && roi.rowEnd <= 110)
        assertTrue(roi.binBegin >= 0 && roi.binEnd <= 32)
        assertTrue(roi.rowCount >= OpticalRoiAlignment.MIN_ROWS)
        assertTrue(roi.binCount >= OpticalRoiAlignment.MIN_BINS)
        assertTrue(roi.binEnd <= 20 || roi.rowEnd <= 98)
    }

    @Test fun refusesInsufficientContrastOrArea() {
        val flat = OpticalRoiAlignment()
        repeat(10) { sample -> repeat(40) { row ->
            flat.add(row, IntArray(32) { if (sample % 2 == 0) 120 else 140 })
        } }
        assertNull(flat.detect())

        val small = OpticalRoiAlignment()
        repeat(4) { sample -> repeat(8) { row ->
            small.add(row, IntArray(32) { if (sample % 2 == 0) 230 else 16 })
        } }
        assertNull(small.detect())
    }

    @Test fun ignoresMalformedRowsAndBins() {
        val alignment = OpticalRoiAlignment()
        alignment.add(-1, IntArray(32) { 0 })
        alignment.add(0, IntArray(31) { 0 })
        assertNull(alignment.detect())
    }
}
