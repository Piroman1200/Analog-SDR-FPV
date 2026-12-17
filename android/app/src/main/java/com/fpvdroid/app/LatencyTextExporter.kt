package com.fpvdroid.app

import android.content.ContentValues
import android.content.Context
import android.os.Environment
import android.provider.MediaStore
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Saves only the raw native optical-latency result as a plain-text file. */
internal object LatencyTextExporter {
    fun export(context: Context, startedAtWallClockMs: Long, rawResultJson: String): String {
        val stamp = SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(Date(startedAtWallClockMs))
        val filename = "latency-test_${stamp}_raw.txt"
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, filename)
            put(MediaStore.MediaColumns.MIME_TYPE, "text/plain")
            put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }
        val resolver = context.contentResolver
        val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
            ?: throw IOException("Downloads provider refused to create the latency results file")
        try {
            resolver.openOutputStream(uri, "w")?.use {
                it.write(rawResultJson.toByteArray(Charsets.UTF_8))
                it.write('\n'.code)
            } ?: throw IOException("Downloads provider returned no output stream")
            val published = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
            if (resolver.update(uri, published, null, null) != 1)
                throw IOException("Could not publish latency results file")
        } catch (e: Exception) {
            resolver.delete(uri, null, null)
            throw e
        }
        return "Downloads/$filename"
    }
}
