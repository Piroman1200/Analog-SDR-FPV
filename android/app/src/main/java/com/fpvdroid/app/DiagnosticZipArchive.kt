package com.fpvdroid.app

import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream
import org.json.JSONException
import org.json.JSONObject

/** Pure ZIP codec shared by the MediaStore publisher and deterministic in-memory tests. */
internal object DiagnosticZipArchive {
    private val expectedEntries = setOf("manifest.json", "telemetry.jsonl", "dongle-output.bin", "README.txt")

    fun write(
        output: OutputStream,
        manifest: ByteArray,
        telemetry: ByteArray,
        dongleOutput: ByteArray,
        readme: ByteArray,
    ) = writeEntries(output, linkedMapOf(
        "manifest.json" to manifest,
        "telemetry.jsonl" to telemetry,
        "dongle-output.bin" to dongleOutput,
        "README.txt" to readme,
    ))

    fun write(
        output: OutputStream,
        manifest: ByteArray,
        telemetry: ByteArray,
        dongleOutput: java.io.File,
        readme: ByteArray,
    ) {
        ZipOutputStream(BufferedOutputStream(output)).use { zip ->
            put(zip, "manifest.json", manifest)
            put(zip, "telemetry.jsonl", telemetry)
            zip.putNextEntry(ZipEntry("dongle-output.bin"))
            dongleOutput.inputStream().buffered(1024 * 1024).use { input -> input.copyTo(zip, 1024 * 1024) }
            zip.closeEntry()
            put(zip, "README.txt", readme)
            zip.finish()
        }
    }

    /** Shared ZIP writer for diagnostic and optical-latency archives. */
    fun writeEntries(output: OutputStream, entries: Map<String, ByteArray>) {
        require(entries.isNotEmpty())
        require(entries.keys.all { it.isNotBlank() && !it.startsWith("/") && !it.contains("..") })
        ZipOutputStream(BufferedOutputStream(output)).use { zip ->
            entries.forEach { (name, bytes) -> put(zip, name, bytes) }
            zip.finish()
        }
    }

    fun verify(input: InputStream) = verify(input, expectedEntries)

    fun verify(input: InputStream, expected: Set<String>) {
        require(expected.isNotEmpty())
        val found = linkedSetOf<String>()
        val sizes = linkedMapOf<String, Long>()
        var manifestBytes: ByteArray? = null
        ZipInputStream(BufferedInputStream(input)).use { zip ->
            val scratch = ByteArray(32 * 1024)
            while (true) {
                val entry = zip.nextEntry ?: break
                if (!expected.contains(entry.name) || !found.add(entry.name))
                    throw IOException("Unexpected or duplicate ZIP entry: ${entry.name}")
                val manifest = if (entry.name == "manifest.json") ByteArrayOutputStream() else null
                var length = 0L
                while (true) {
                    val count = zip.read(scratch)
                    if (count < 0) break
                    if (count == 0) continue
                    length += count
                    manifest?.write(scratch, 0, count)
                }
                zip.closeEntry() // reaching EOF validates the entry CRC
                sizes[entry.name] = length
                if (manifest != null) manifestBytes = manifest.toByteArray()
            }
        }
        if (found != expected) throw IOException("Archive is incomplete: $found")
        val files = try {
            JSONObject(String(manifestBytes ?: throw IOException("Archive has no manifest"), Charsets.UTF_8))
                .getJSONObject("files")
        } catch (e: JSONException) {
            throw IOException("Diagnostic manifest has no valid file-size table", e)
        }
        val declaredNames = linkedSetOf<String>()
        val keys = files.keys()
        while (keys.hasNext()) declaredNames += keys.next()
        if (declaredNames != expected)
            throw IOException("Diagnostic manifest file list does not match archive entries")
        for (name in expected) {
            if (files.optLong(name, Long.MIN_VALUE) != sizes[name])
                throw IOException("Diagnostic manifest size mismatch for $name")
        }
    }

    private fun put(zip: ZipOutputStream, name: String, bytes: ByteArray) {
        zip.putNextEntry(ZipEntry(name))
        zip.write(bytes)
        zip.closeEntry()
    }
}


/** Small transaction boundary for pending MediaStore rows; the callbacks are independently testable. */
internal object DiagnosticArchiveTransaction {
    fun <T> publish(
        writeAndVerify: () -> T,
        publish: () -> Boolean,
        deletePending: () -> Unit,
    ): T {
        try {
            val result = writeAndVerify()
            if (!publish()) throw IOException("Downloads provider did not publish the verified archive")
            return result
        } catch (failure: Exception) {
            runCatching(deletePending)
            throw failure
        }
    }

    fun idsToDelete(sortedNewestFirst: List<Long>, keep: Int): List<Long> {
        require(keep >= 0)
        return sortedNewestFirst.drop(keep)
    }
}
