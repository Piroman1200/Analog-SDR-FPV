package com.fpvdroid.app

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
import android.os.SystemClock
import kotlin.math.max

/**
 * Pulls bounded mono PCM from the native DSP queue and feeds Android AudioTrack.
 * It owns one worker thread; it never runs audio writes on the UI or radio DSP thread.
 */
class AudioPlayback(
    context: Context,
    private val engine: Engine,
    private val log: (String) -> Unit = {},
) {
    @Volatile private var running = false
    @Volatile private var volume = 1f
    @Volatile private var track: AudioTrack? = null
    @Volatile private var hasAudioFocus = false
    @Volatile private var ducked = false
    @Volatile private var permanentFocusLoss = false
    private val audioManager = requireNotNull(context.getSystemService(AudioManager::class.java))
    private var focusRequest: AudioFocusRequest? = null
    private var worker: Thread? = null

    @Synchronized
    fun setEnabled(enabled: Boolean) {
        if (enabled) {
            if (worker?.isAlive == true) return
            running = true
            worker = Thread(::run, "fpv-audio").apply { start() }
        } else {
            running = false
            worker?.interrupt()
            worker?.join()
            worker = null
        }
    }

    fun setVolume(value: Float) {
        volume = value.coerceIn(0f, 1f)
        try { track?.setVolume(if (ducked) volume * 0.2f else volume) } catch (_: Throwable) {}
    }

    private fun run() {
        hasAudioFocus = false
        ducked = false
        var output: AudioTrack? = null
        var focusRequested = false
        try {
            Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
            val attributes = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_GAME)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
            val request = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
                .setAudioAttributes(attributes)
                .setOnAudioFocusChangeListener { change ->
                    when (change) {
                        AudioManager.AUDIOFOCUS_GAIN -> {
                            permanentFocusLoss = false
                            ducked = false
                            hasAudioFocus = true
                            try { track?.setVolume(volume) } catch (_: Throwable) {}
                        }
                        AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK -> {
                            ducked = true
                            try { track?.setVolume(volume * 0.2f) } catch (_: Throwable) {}
                        }
                        AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> {
                            hasAudioFocus = false
                        }
                        AudioManager.AUDIOFOCUS_LOSS -> {
                            // Do not terminate the playback worker. Focus can become available again
                            // while the receiver remains enabled; retry on the next non-silent PCM block.
                            hasAudioFocus = false
                            permanentFocusLoss = true
                        }
                    }
                }
                .build()
            focusRequest = request
            val minimum = AudioTrack.getMinBufferSize(
                SAMPLE_RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT,
            )
            check(minimum > 0) { "AudioTrack minimum buffer query failed: $minimum" }
            val bufferBytes = max(minimum, PCM_BLOCK_SAMPLES * 2 * 2) // At least 20 ms, without doubling the platform minimum.
            val audioTrack = AudioTrack.Builder()
                .setAudioAttributes(attributes)
                .setAudioFormat(
                    AudioFormat.Builder()
                        .setSampleRate(SAMPLE_RATE)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .build(),
                )
                .setBufferSizeInBytes(bufferBytes)
                .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build()
            output = audioTrack
            track = audioTrack
            audioTrack.setVolume(if (ducked) volume * 0.2f else volume)
            var playing = false
            var lastSample = 0
            var lastNonSilentMs = 0L
            var silentSinceMs = 0L
            val pcm = ShortArray(PCM_BLOCK_SAMPLES)
            fun fadeAndPause() {
                if (!playing) return
                if (hasAudioFocus && lastSample != 0) {
                    val fade = ShortArray(240)
                    for (i in fade.indices) {
                        fade[i] = (lastSample * (fade.size - i - 1) / fade.size).toShort()
                    }
                    var fadeOffset = 0
                    while (running && hasAudioFocus && fadeOffset < fade.size) {
                        val written = audioTrack.write(fade, fadeOffset, fade.size - fadeOffset, AudioTrack.WRITE_BLOCKING)
                        if (written <= 0) break
                        fadeOffset += written
                    }
                }
                try { audioTrack.pause() } catch (_: Throwable) {}
                try { audioTrack.flush() } catch (_: Throwable) {}
                playing = false
                lastSample = 0
            }
            while (running) {
                val count = engine.readAudio(pcm)
                val nowMs = SystemClock.elapsedRealtime()
                if (count < 0) {
                    fadeAndPause()
                    if (focusRequested) {
                        focusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
                        focusRequested = false
                    }
                    hasAudioFocus = false
                    silentSinceMs = 0
                    lastNonSilentMs = 0
                    try { Thread.sleep(10) } catch (_: InterruptedException) { if (!running) break }
                    continue
                }
                if (!hasAudioFocus && focusRequested) {
                    fadeAndPause()
                    if (permanentFocusLoss) {
                        focusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
                        focusRequested = false
                        permanentFocusLoss = false
                    }
                    try { Thread.sleep(10) } catch (_: InterruptedException) { if (!running) break }
                    continue
                }
                val hasSignal = count > 0 && (0 until count).any { pcm[it].toInt() != 0 }
                if (!hasSignal) {
                    if (silentSinceMs == 0L) silentSinceMs = nowMs
                    if (playing && nowMs - silentSinceMs >= 20) fadeAndPause()
                    if (focusRequested && lastNonSilentMs != 0L && nowMs - lastNonSilentMs >= 1000) {
                        fadeAndPause()
                        focusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
                        focusRequested = false
                        hasAudioFocus = false
                    }
                    try { Thread.sleep(if (count < 0) 10 else 2) } catch (_: InterruptedException) { if (!running) break }
                    continue
                }

                silentSinceMs = 0
                lastNonSilentMs = nowMs
                if (!focusRequested) {
                    focusRequested = true
                    if (audioManager.requestAudioFocus(request) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
                        focusRequested = false
                        hasAudioFocus = false
                        try { Thread.sleep(100) } catch (_: InterruptedException) { if (!running) break }
                        continue
                    }
                    hasAudioFocus = true
                }
                if (!hasAudioFocus) {
                    try { Thread.sleep(10) } catch (_: InterruptedException) { if (!running) break }
                    continue
                }
                if (!playing) {
                    audioTrack.play()
                    playing = true
                }
                var offset = 0
                while (running && hasAudioFocus && offset < count) {
                    val written = audioTrack.write(pcm, offset, count - offset, AudioTrack.WRITE_BLOCKING)
                    check(written > 0) { "AudioTrack.write failed: $written" }
                    offset += written
                }
                lastSample = pcm[count - 1].toInt()
            }
        } catch (error: Throwable) {
            if (running) log("audio playback stopped: ${error.message ?: error.javaClass.simpleName}")
        } finally {
            running = false
            track = null
            if (output != null) {
                try { output.pause() } catch (_: Throwable) {}
                try { output.flush() } catch (_: Throwable) {}
                try { output.stop() } catch (_: Throwable) {}
                output.release()
            }
            if (focusRequested) focusRequest?.let { try { audioManager.abandonAudioFocusRequest(it) } catch (_: Throwable) {} }
            hasAudioFocus = false
            permanentFocusLoss = false
            ducked = false
        }
    }

    companion object {
        const val SAMPLE_RATE = 48_000
        private const val PCM_BLOCK_SAMPLES = 480
    }
}
