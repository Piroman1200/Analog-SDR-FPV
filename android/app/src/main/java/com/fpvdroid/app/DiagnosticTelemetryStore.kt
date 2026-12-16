package com.fpvdroid.app

import android.content.Context
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Persists the completed ten-second in-memory telemetry snapshot to app-private internal storage. */
internal object DiagnosticTelemetryStore {
    fun save(context: Context, snapshot: DiagnosticsCapture.Snapshot): String {
        val directory = File(context.filesDir, "diagnostics")
        if (!directory.exists() && !directory.mkdirs()) {
            throw IOException("Cannot create internal diagnostics directory")
        }
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US)
            .format(Date(snapshot.startWallClockMs))
        val filename = "SDR-FPV-diagnostic-$stamp-telemetry.jsonl"
        val destination = File(directory, filename)
        val temporary = File(directory, ".$filename.tmp")
        val bytes = snapshot.telemetryJsonl.toByteArray(Charsets.UTF_8)

        try {
            FileOutputStream(temporary).use { output ->
                output.write(bytes)
                output.flush()
                output.fd.sync()
            }
            if (temporary.length() != bytes.size.toLong()) {
                throw IOException("Internal telemetry file length does not match the captured buffer")
            }
            if (!temporary.renameTo(destination)) {
                throw IOException("Could not atomically finalize the internal telemetry file")
            }
            val saved = destination.readBytes()
            if (!saved.contentEquals(bytes)) {
                destination.delete()
                throw IOException("Internal telemetry read-back verification failed")
            }
            prune(directory, keep = 10)
            return "files/diagnostics/$filename"
        } catch (failure: Exception) {
            temporary.delete()
            throw failure
        }
    }

    private fun prune(directory: File, keep: Int) {
        directory.listFiles { file ->
            file.isFile && file.name.startsWith("SDR-FPV-diagnostic-") &&
                file.name.endsWith("-telemetry.jsonl")
        }?.sortedByDescending { it.lastModified() }
            ?.drop(keep)
            ?.forEach { it.delete() }
    }
}
