package com.fpvdroid.app

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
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
    @Volatile private var hasAudioFocus = true
    @Volatile private var ducked = false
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
        var output: AudioTrack? = null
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
                            try { track?.pause() } catch (_: Throwable) {}
                            try { track?.flush() } catch (_: Throwable) {}
                        }
                        AudioManager.AUDIOFOCUS_LOSS -> {
                            hasAudioFocus = false
                            running = false
                            track?.pause()
                            track?.flush()
                        }
                    }
                }
                .build()
            focusRequest = request
            if (audioManager.requestAudioFocus(request) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
                log("audio playback could not obtain audio focus")
                running = false
                return
            }
            val minimum = AudioTrack.getMinBufferSize(
                SAMPLE_RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT,
            )
            check(minimum > 0) { "AudioTrack minimum buffer query failed: $minimum" }
            val bufferBytes = max(minimum * 2, PCM_BLOCK_SAMPLES * 2 * 4)
            output = AudioTrack.Builder()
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
            track = output
            output.setVolume(if (ducked) volume * 0.2f else volume)
            var playing = false
            val pcm = ShortArray(PCM_BLOCK_SAMPLES)
            while (running) {
                val count = engine.readAudio(pcm)
                if (count < 0 || !hasAudioFocus) {
                    if (playing) {
                        output.pause()
                        output.flush()
                        playing = false
                    }
                    try {
                        Thread.sleep(10)
                    } catch (_: InterruptedException) {
                        if (!running) break
                    }
                    continue
                }
                if (count == 0) {
                    try {
                        Thread.sleep(2)
                    } catch (_: InterruptedException) {
                        if (!running) break
                    }
                    continue
                }
                if (!playing) {
                    output.play()
                    playing = true
                }
                var offset = 0
                while (running && offset < count) {
                    val written = output.write(pcm, offset, count - offset, AudioTrack.WRITE_BLOCKING)
                    check(written > 0) { "AudioTrack.write failed: $written" }
                    offset += written
                }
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
            focusRequest?.let { try { audioManager.abandonAudioFocusRequest(it) } catch (_: Throwable) {} }
        }
    }

    companion object {
        const val SAMPLE_RATE = 48_000
        private const val PCM_BLOCK_SAMPLES = 480
    }
}
