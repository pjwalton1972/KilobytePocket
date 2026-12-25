// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.content.Context
import android.os.Environment
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipFile

enum class Kind { IMAGE, PROGRAM, ZIP, FOLDER }

/** Where things are kept: a KilobytePocket folder on shared storage, easy to reach from a PC. */
class Folders(private val context: Context) {
    val root = File(Environment.getExternalStorageDirectory(), "KilobytePocket")
    private val machine = File(root, "HP 200LX")
    val internal = File(machine, "internal drive.img")
    /** The cards in use, with whatever has been saved on them; the originals are left alone. */
    private val cards = File(machine, "cards")
    fun card(source: File) = File(cards, source.name + if (kind(source) == Kind.IMAGE) "" else ".img")

    fun make() { cards.mkdirs() }

    /** Internal storage, then any SD cards. */
    fun volumes(): List<File> {
        val found = context.getExternalFilesDirs(null).filterNotNull().mapNotNull { f ->
            f.path.indexOf("/Android/").takeIf { it > 0 }?.let { File(f.path.substring(0, it)) }
        }
        return (listOf(Environment.getExternalStorageDirectory()) + found).distinct()
    }

    fun kind(f: File): Kind? = if (f.isDirectory) Kind.FOLDER else when (f.extension.lowercase()) {
        "img", "ima", "dsk", "flp", "vfd" -> Kind.IMAGE
        "com", "exe", "bat" -> Kind.PROGRAM
        "zip" -> Kind.ZIP
        else -> null
    }

    /** Makes the card for a file or folder in [out]. Returns "" or what went wrong. */
    fun makeCard(source: File, out: File): String {
        val work = File(context.cacheDir, "card").apply { deleteRecursively(); mkdirs() }
        try {
            val names = mutableListOf<String>()
            val files = mutableListOf<String>()
            when (kind(source)) {
                Kind.IMAGE -> { source.copyTo(out, overwrite = true); return "" }
                Kind.FOLDER -> {
                    var total = 0L
                    for (f in source.walkTopDown()) if (f.isFile && !f.name.startsWith(".")) {
                        total += f.length()
                        if (total > LIMIT || files.size > 5000) return "That folder is too big for a card (${LIMIT shr 20} MB at most)"
                        names += f.relativeTo(source).path
                        files += f.path
                    }
                }
                Kind.ZIP -> ZipFile(source).use { z ->
                    val entries = usable(z)
                    entries.singleOrNull { File(it.name).extension.lowercase() in IMAGES }?.takeIf { entries.size <= 3 }?.let { e ->
                        z.getInputStream(e).use { i -> out.outputStream().use { o -> i.copyTo(o) } }
                        return ""
                    }
                    var total = 0L
                    // One folder around everything is just how it was zipped.
                    val wrap = entries.map { it.name.substringBefore('/', "") }.distinct().singleOrNull()?.takeIf { it.isNotEmpty() }?.let { "$it/" } ?: ""
                    for ((i, e) in entries.withIndex()) {
                        val f = File(work, "$i")
                        z.getInputStream(e).use { s -> f.outputStream().use { o ->
                            val b = ByteArray(1 shl 16)
                            while (true) {
                                val n = s.read(b)
                                if (n < 0) break
                                total += n
                                if (total > LIMIT) return "That zip is too big for a card (${LIMIT shr 20} MB at most)"
                                o.write(b, 0, n)
                            }
                        } }
                        names += e.name.removePrefix(wrap)
                        files += f.path
                    }
                }
                else -> { names += source.name; files += source.path }
            }
            if (files.isEmpty()) return "There are no files in there"
            return Native.makeCard(names.toTypedArray(), files.toTypedArray(), out.path)
        } catch (e: Exception) {
            return "Couldn't read that: it may be damaged or only partly copied"
        } finally { work.deleteRecursively() }
    }

    private fun usable(z: ZipFile): List<ZipEntry> = z.entries().asSequence().filter { e: ZipEntry ->
        !e.isDirectory && !e.name.contains("__MACOSX") && !e.name.substringAfterLast('/').startsWith(".") && ".." !in e.name.split('/', '\\')
    }.toList()

    companion object {
        private const val LIMIT = 64L shl 20
        private val IMAGES = setOf("img", "ima", "dsk", "flp", "vfd")
        /** Just the file's name, so that another app can't have us write outside our folder. */
        fun safeName(path: String): String {
            val n = path.substringAfterLast('/').substringAfterLast('\\')
            return if (n.isEmpty() || n == "." || n == "..") "card.img" else n
        }
    }
}
