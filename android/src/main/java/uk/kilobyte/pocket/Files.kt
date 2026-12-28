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
    /** The computer in use. */
    var machine = Machine.LX200
    private fun home(m: Machine) = File(root, m.label)
    val internal = File(home(Machine.LX200), "internal drive.img")
    /** The cards in use, with whatever has been saved on them; the originals are left alone. */
    private val slot get() = File(home(machine), "cards")
    /** Most take any file on a card, and bigger cards; the 200LX's are for running DOS programs. */
    private val flash get() = machine.whole
    fun card(source: File) = File(slot, source.name + if (kind(source) == Kind.IMAGE) "" else ".img")
    val psirenCard get() = File(slot, "Psiren card.img")
    private val limit get() = if (flash) 200L shl 20 else 64L shl 20

    val rom get() = romOf(machine)
    private fun romOf(m: Machine) = File(home(m), "rom.bin")
    /** The Jornada's settings chip. */
    val settings get() = File(home(machine), "settings.bin")
    /** Its memory, as it was left. */
    val memory get() = File(home(machine), "memory.sav")

    fun make() { slot.mkdirs() }

    /** Psiren was called Pocket for the 5mx until December 2026: its folder and its card go by the new name, and so does what's remembered about them. */
    fun renamed(prefs: android.content.SharedPreferences) {
        val was = File(root, "Pocket for the 5mx"); val now = home(Machine.PSIREN)
        if (was.isDirectory && !now.exists()) was.renameTo(now)
        val card = File(now, "cards/Pocket card.img"); val to = File(now, "cards/Psiren card.img")
        if (card.exists() && !to.exists()) card.renameTo(to)
        val edit = prefs.edit()
        prefs.getString("card in POCKET5MX", null)?.let {
            if (now.isDirectory) edit.putString("card in PSIREN", if (it == "${was.path}/cards/Pocket card.img") to.path else it.replace("${was.path}/", "${now.path}/")).remove("card in POCKET5MX")
        }
        if (prefs.getString("machine", null) == "POCKET5MX") edit.putString("machine", Machine.PSIREN.name)
        edit.apply()
    }

    /** Which computer's ROM it is, or a zip with one in, or null. */
    fun romFor(f: File): Machine? = if (!f.isFile) null else when (f.extension.lowercase()) {
        "zip" -> runCatching { ZipFile(f).use { z -> usable(z).firstNotNullOfOrNull { e -> bySize(e).firstOrNull { m -> z.getInputStream(e).use { marked(it, m) } } } } }.getOrNull()
        "bin", "rom" -> Machine.entries.firstOrNull { m -> sized(f.length(), m) && runCatching { f.inputStream().use { marked(it, m) } }.getOrDefault(false) }
        else -> null
    }

    private fun sized(n: Long, m: Machine) = when (m) {
        Machine.JORNADA -> n == 32L shl 20
        Machine.PSION5MX -> n in (9L shl 20)..(16L shl 20)
        else -> false
    }
    private fun bySize(e: ZipEntry) = if (File(e.name).extension.lowercase() in setOf("bin", "rom")) Machine.entries.filter { sized(e.size, it) } else listOf()

    /** Each has something of its own near the start. */
    private fun marked(i: java.io.InputStream, m: Machine): Boolean {
        val b = ByteArray(0x90)
        java.io.DataInputStream(i).readFully(b)
        fun at(a: Int, vararg v: Int) = v.indices.all { b[a + it] == v[it].toByte() }
        return when (m) {
            Machine.JORNADA -> at(0x40, 'E'.code, 'C'.code, 'E'.code, 'C'.code)
            Machine.PSION5MX -> at(3, 0xEA) && at(0x8C, 0, 0, 0, 0x50)
            else -> false
        }
    }

    /** Any for this computer in the obvious places. */
    fun findRoms(): List<File> = listOf(root, home(machine), Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS))
        .flatMap { it.listFiles().orEmpty().toList() }.filter { it != rom && romFor(it) == machine }.take(5)

    /** Copies a ROM, and the settings chip if it's there, to where we keep them. Returns "" or what went wrong. */
    fun installRom(source: File): String {
        val m = romFor(source) ?: return "That isn't a ROM for any of these computers"
        val home = home(m)
        val tmp = File(home, "rom.new")
        val chip = File(home, "settings.bin")
        try {
            home.mkdirs()
            if (source.extension.lowercase() == "zip") ZipFile(source).use { z ->
                val entries = usable(z)
                fun take(e: ZipEntry, to: File) = z.getInputStream(e).use { i -> to.outputStream().use { o -> i.copyTo(o) } }
                take(entries.first { e -> m in bySize(e) && z.getInputStream(e).use { marked(it, m) } }, tmp)
                if (m == Machine.JORNADA) entries.firstOrNull { it.size == SETTINGS }?.let { take(it, chip) }
            } else {
                source.copyTo(tmp, overwrite = true)
                if (m == Machine.JORNADA) source.parentFile?.listFiles()?.firstOrNull { it.isFile && it.length() == SETTINGS && it.extension.lowercase() == "bin" }?.copyTo(chip, overwrite = true)
            }
            return if (tmp.renameTo(romOf(m))) "" else "Couldn't save the ROM: is the storage full?"
        } catch (e: Exception) {
            return "Couldn't read that: it may be damaged, or the storage may be full"
        } finally { tmp.delete() }
    }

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
        else -> if (flash) Kind.PROGRAM else null
    }

    /** A blank card. */
    fun blankCard(): File? {
        val f = (1..999).map { File(slot, if (it == 1) "Blank card.img" else "Blank card $it.img") }.firstOrNull { !it.exists() } ?: return null
        return if (Native.makeCard(arrayOf(), arrayOf(), f.path, true).isEmpty()) f else null
    }

    /** Copies what's on the card to a folder of its own. Returns it and how many files, or null. */
    fun copyOut(card: File): Pair<File, Int>? {
        val work = File(context.cacheDir, "out").apply { deleteRecursively(); mkdirs() }
        try {
            val to = File(home(machine), "from ${card.name.removeSuffix(".img")}")
            val names = Native.cardFiles(work.path) ?: return null
            for ((i, hex) in names.withIndex()) {
                val name = hex.chunked(2).map { it.toInt(16).toByte() }.toByteArray().decodeToString()
                if (name.split('/').any { it == ".." }) continue
                File(work, "$i").copyTo(File(to, name), overwrite = true)
            }
            return to to names.size
        } catch (e: Exception) { return null } finally { work.deleteRecursively() }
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
                        if (total > limit || files.size > 5000) return "That folder is too big for a card (${limit shr 20} MB at most)"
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
                                if (total > limit) return "That zip is too big for a card (${limit shr 20} MB at most)"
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
            return Native.makeCard(names.toTypedArray(), files.toTypedArray(), out.path, flash)
        } catch (e: Exception) {
            return "Couldn't read that: it may be damaged or only partly copied"
        } finally { work.deleteRecursively() }
    }

    private fun usable(z: ZipFile): List<ZipEntry> = z.entries().asSequence().filter { e: ZipEntry ->
        !e.isDirectory && !e.name.contains("__MACOSX") && !e.name.substringAfterLast('/').startsWith(".") && ".." !in e.name.split('/', '\\')
    }.toList()

    companion object {
        private const val SETTINGS = 256L
        private val IMAGES = setOf("img", "ima", "dsk", "flp", "vfd")
        /** Just the file's name, so that another app can't have us write outside our folder. */
        fun safeName(path: String): String {
            val n = path.substringAfterLast('/').substringAfterLast('\\')
            return if (n.isEmpty() || n == "." || n == "..") "card.img" else n
        }
    }
}
