package com.fpvdroid.app

import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** Pure ZIP codec shared by the MediaStore publisher and deterministic in-memory tests. */
internal object DiagnosticZipArchive {
    private val expectedEntries = setOf("manifest.json", "telemetry.jsonl", "dongle-output.bin", "README.txt")

    fun write(
        output: OutputStream,
        manifest: ByteArray,
        telemetry: ByteArray,
        dongleOutput: ByteArray,
        readme: ByteArray,
    ) {
        ZipOutputStream(BufferedOutputStream(output)).use { zip ->
            put(zip, "manifest.json", manifest)
            put(zip, "telemetry.jsonl", telemetry)
            put(zip, "dongle-output.bin", dongleOutput)
            put(zip, "README.txt", readme)
            zip.finish()
        }
    }

    fun verify(input: InputStream) {
        val found = linkedSetOf<String>()
        ZipInputStream(BufferedInputStream(input)).use { zip ->
            val scratch = ByteArray(32 * 1024)
            while (true) {
                val entry = zip.nextEntry ?: break
                if (!expectedEntries.contains(entry.name) || !found.add(entry.name))
                    throw IOException("Unexpected or duplicate ZIP entry: ${entry.name}")
                while (zip.read(scratch) >= 0) { /* consume to validate CRC */ }
                zip.closeEntry()
            }
        }
        if (found != expectedEntries) throw IOException("Diagnostic archive is incomplete: $found")
    }

    private fun put(zip: ZipOutputStream, name: String, bytes: ByteArray) {
        zip.putNextEntry(ZipEntry(name))
        zip.write(bytes)
        zip.closeEntry()
    }
}
