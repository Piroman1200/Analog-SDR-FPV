package com.fpvdroid.app

import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class RadioStatusTest {
    @Test
    fun missingStaticNoiseIsConservativelyTreatedAsUnusable() {
        val status = RadioStatus.parse("""{"mode":"watch","video":{"locked":true,"std":"PAL"}}""")
        assertEquals(1.0f, status.video!!.staticNoise, 0.0f)
    }


    @Test
    fun nonFiniteStaticNoiseIsConservativelyTreatedAsUnusable() {
        val nan = RadioStatus.parse("""{"video":{"static_noise":"NaN"}}""")
        val positiveInfinity = RadioStatus.parse("""{"video":{"static_noise":"Infinity"}}""")
        assertEquals(1.0f, nan.video!!.staticNoise, 0.0f)
        assertEquals(1.0f, positiveInfinity.video!!.staticNoise, 0.0f)
    }

    @Test
    fun measuredStaticNoiseIsParsedAndClamped() {
        val low = RadioStatus.parse("""{"video":{"static_noise":0.23}}""")
        val high = RadioStatus.parse("""{"video":{"static_noise":1.7}}""")
        assertEquals(0.23f, low.video!!.staticNoise, 0.0001f)
        assertEquals(1.0f, high.video!!.staticNoise, 0.0f)
    }
}
