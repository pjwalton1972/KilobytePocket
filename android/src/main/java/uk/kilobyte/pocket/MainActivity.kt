// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.Manifest
import android.app.Activity
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.pm.PackageManager
import android.graphics.Rect
import android.hardware.display.DisplayManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.provider.Settings
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.Toast
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.concurrent.thread

@Suppress("DEPRECATION") // the flags work on every version we support
fun hideSystemUi(w: Window) {
    w.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
        View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
        View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
}

/** The LCD's four shades, lightest first. */
private enum class Look(val label: String, val shades: IntArray) {
    LCD("200LX", intArrayOf(0xA3A67C, 0x7E8161, 0x575A45, 0x23261D)),
    PAPER("black on white", intArrayOf(0xF2F1EA, 0xB0AFAA, 0x6B6A67, 0x141414)),
    BACKLIT("backlit blue-green", intArrayOf(0x6FE0CF, 0x4FA699, 0x2F665F, 0x08211E)),
    DARK("white on black", intArrayOf(0x000000, 0x5C5C5C, 0xA6A6A6, 0xF4F4F4)),
}

class MainActivity : Activity() {
    private lateinit var prefs: SharedPreferences
    private lateinit var folders: Folders
    private lateinit var root: FrameLayout
    private lateinit var lcd: LcdScreen
    private lateinit var keyboard: KeyboardView
    private lateinit var panel: ListPanel
    private val handler = Handler(Looper.getMainLooper())

    private var second: SecondScreen? = null
    private var safe = Rect()
    private var resumed = false
    private var started = false
    private var busy = false
    private var card: File? = null
    private var drive = ' '
    private var pendingOpen: Intent? = null
    private var panelBack: () -> Unit = {}
    private var browsing: File? = null
    private var stick = 0
    private var ticks = 0
    private lateinit var machine: Machine
    private val whole get() = machine.whole
    private val psion get() = machine.psion

    // ------------------------------------------------------------ life cycle

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("settings", Context.MODE_PRIVATE)
        folders = Folders(this)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        machine = runCatching { Machine.valueOf(prefs.getString("machine", "")!!.replace("POCKET5MX", "PSIREN")) }.getOrDefault(Machine.LX200)
        folders.machine = machine
        val tapped = { if (!keyboardShown()) { prefs.edit().putBoolean("keyboard", true).apply(); arrange() } }
        lcd = if (psion) PsionScreen(this) else LcdScreen(this, machine.shape, whole, tapped)
        keyboard = when (machine) {
            Machine.LX200 -> Lx200Keyboard(this, ::special)
            Machine.JORNADA -> JornadaKeyboard(this, ::special)
            Machine.PSION5MX, Machine.PSIREN -> PsionKeyboard(this, ::special)
        }.apply { haptics = prefs.getBoolean("haptics", true) }
        panel = ListPanel(this) { panelBack() }.apply { visibility = View.GONE }
        root = object : FrameLayout(this) {
            override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) { super.onSizeChanged(w, h, oldw, oldh); post { arrange() } }
        }
        root.setBackgroundColor(0xFF1B1F1D.toInt())
        root.addView(lcd)
        root.addView(keyboard)
        root.addView(panel, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        root.setOnApplyWindowInsetsListener { _, insets ->
            val c = insets.displayCutout
            safe = if (c == null) Rect() else Rect(c.safeInsetLeft, c.safeInsetTop, c.safeInsetRight, c.safeInsetBottom)
            panel.setPadding(safe.left, safe.top, safe.right, safe.bottom)
            arrange()
            insets
        }
        root.isFocusable = true
        root.isFocusableInTouchMode = true
        root.defaultFocusHighlightEnabled = false
        setContentView(root)
        root.requestFocus()
        hideSystemUi(window)
        Native.setSpeed(prefs.getInt("speed", 1))
        Native.setPace(prefs.getInt("pace", 100))
        Native.setShades(shades())
        Native.setZoom(prefs.getInt("zoom", 0))
        if (intent?.action == Intent.ACTION_VIEW && savedInstanceState == null) pendingOpen = intent
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.action == Intent.ACTION_VIEW) { pendingOpen = intent; if (started && resumed) openPending() }
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        hideSystemUi(window)
        placeScreens()
        if (!allowed()) askForStorage() else if (!started) { if (!busy) start() } else { openPending(); updateRunning() }
        handler.removeCallbacks(tick)
        handler.postDelayed(tick, 5000)
    }

    override fun onPause() {
        resumed = false
        handler.removeCallbacks(tick)
        keyboard.releaseAll()
        updateRunning()
        if (started) save()
        super.onPause()
    }

    override fun onDestroy() {
        second?.dismiss()
        second = null
        super.onDestroy()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemUi(window)
    }

    private val tick = object : Runnable {
        override fun run() {
            handler.postDelayed(this, 5000)
            // Keep up with what's written to the drives, off the main thread.
            if (started && (!whole || ++ticks % 12 == 0)) thread { Native.save() }
        }
    }

    private fun save() {
        fun failed() = toast("Couldn't save to ${folders.root}: is the storage full?")
        // A whole computer's memory takes a moment.
        if (whole) thread { if (!Native.save()) runOnUiThread { failed() } }
        else if (!Native.save()) failed()
    }
    private fun updateRunning() = Native.setRunning(resumed && started && !busy && panel.visibility != View.VISIBLE)
    private fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_LONG).show()
    /** The 5mx's own screen is a different green. */
    private fun shades() = if (psion && look() == Look.LCD) intArrayOf(0x99AA88, 0x6B7A60, 0x3E4A38, 0x101410) else look().shades
    private fun look() = runCatching { Look.valueOf(prefs.getString("look", "")!!) }.getOrDefault(Look.LCD)

    // ------------------------------------------------------------ storage

    private fun allowed() = if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager()
        else checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    private fun askForStorage() {
        panelBack = { finish() }
        showPanel("Welcome to Kilobyte Pocket", "It keeps its computers' drives and memory in a KilobytePocket folder on this device, and opens programs, card images and ROMs from anywhere on it. It needs your permission to do that.", listOf(
            Row("Allow access to files") {
                if (Build.VERSION.SDK_INT >= 30) {
                    try { startActivity(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:$packageName"))) } catch (e: Exception) {
                        // Some handhelds only have the general list.
                        try { startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                        catch (e: Exception) { toast("Allow All files access for Kilobyte Pocket in Android's settings") }
                    }
                } else requestPermissions(arrayOf(Manifest.permission.WRITE_EXTERNAL_STORAGE, Manifest.permission.READ_EXTERNAL_STORAGE), 1)
            },
            Row("Close") { finish() },
        ))
    }

    private fun start() {
        folders.renamed(prefs)
        folders.make()
        if (whole) { startWhole(); return }
        if (!Native.openInternal(folders.internal.path, assets.open("freedos.img").use { it.readBytes() })) {
            panelBack = { finish() }
            showPanel("The internal drive won't open", "Either the storage is full, or this file is damaged. Move it away and a new one will be made:\n${folders.internal.path}", listOf(Row("Close") { finish() }))
            return
        }
        started = true
        closePanel()
        val last = prefs.getString("card", null)?.let { File(it) }
        Native.setModem(prefs.getBoolean("modem", true))
        if (last != null && last.exists()) insert(last, quiet = true) else Native.reset()
        openPending()
        updateRunning()
    }

    private fun startWhole() {
        if (machine == Machine.PSIREN) { if (!psirenFiles()) return }
        else if (!folders.rom.exists()) { askForRom(); return }
        Native.setModem(prefs.getBoolean("modem", true))
        work({ Native.openWhole(machine.kind, folders.rom.path, folders.settings.path, folders.memory.path) }) { ok ->
            if (!ok) { folders.rom.delete(); askForRom("That ROM won't start: it may be damaged. Choose it again, or another."); return@work }
            started = true
            // Before it runs, so that it finds the card it had.
            prefs.getString(cardKey, null)?.let { File(it) }?.takeIf { it.exists() }?.let { insert(it, quiet = true) }
            closePanel()
            openPending()
        }
    }

    /** Our own system comes with the app, and starts with a card of its own. */
    private fun psirenFiles(): Boolean {
        val ok = runCatching {
            val image = assets.open("psiren.img").use { it.readBytes() }
            if (!folders.rom.exists() || !folders.rom.readBytes().contentEquals(image)) folders.rom.writeBytes(image)
            val first = folders.psirenCard
            // They used to be 16 MB. Psiren offers to use what's new.
            if (first.length() in 1L..(20L shl 20)) java.io.RandomAccessFile(first, "rw").use { it.setLength(first.length() + (64L shl 20)) }
            if (!first.exists()) {
                check(Native.makePsirenCard(assets.open("freedos.img").use { it.readBytes() }, first.path))
                if (prefs.getString(cardKey, null) == null) prefs.edit().putString(cardKey, first.path).apply()
            }
            // Games for Adventures, each brought once, so that one that's been deleted stays that way. It doesn't matter if there's no room for them.
            val all = assets.list("stories") ?: emptyArray()
            val had = prefs.getStringSet("stories", null) ?: emptySet()
            // These were changed for ones that have pictures, and the last of them again for a copy with nothing missing.
            val redone = Regex("(INGRID|LANCELT|SCAPEGH|TIMEMAG|GNOME)[1-3]\\.DAT")
            val fresh = all.filter { it !in had || (redone.matches(it) && "pictures" !in had) || (it == "GNOME3.DAT" && "gnome3 whole" !in had) }.toTypedArray()
            if (fresh.isNotEmpty() && Native.bringFolder(first.path, "STORIES", fresh, Array(fresh.size) { i -> assets.open("stories/${fresh[i]}").use { it.readBytes() } }))
                prefs.edit().putStringSet("stories", all.toSet() + "pictures" + "gnome3 whole").apply()
        }.isSuccess
        if (!ok) {
            panelBack = { setMachine(Machine.LX200) }
            showPanel("There's no room for its card", "It needs 80 MB in ${folders.root}", listOf(Row("Go back to the HP 200LX") { setMachine(Machine.LX200) }))
        }
        return ok
    }

    /** These are nothing without their ROMs, which only their owners can supply. */
    private fun askForRom(why: String = "") {
        val text = why.ifEmpty { machine.rom }
        work({ folders.findRoms() }) { found ->
            panelBack = { setMachine(Machine.LX200) }
            showPanel("The ${machine.label} needs its ROM", text,
                found.map { f -> Row("Use ${f.name}", f.parent ?: "") { useRom(f) } } +
                Row("Look for it", "On this device or an SD card") { browse(folders.volumes()[0]) } +
                Row("Go back to the HP 200LX") { setMachine(Machine.LX200) })
        }
    }

    private fun useRom(f: File) = work({ folders.installRom(f) }) { err ->
        when {
            err.isNotEmpty() -> if (panel.visibility == View.VISIBLE) panel.setNote(err) else toast(err)
            folders.romFor(f) == machine -> { started = false; closePanel(); startWhole() }
            else -> setMachine(folders.romFor(f) ?: machine)
        }
    }

    private fun setMachine(m: Machine) {
        if (m == machine) { closePanel(); return }
        work({ !started || Native.save() }) { ok ->
            if (!ok) toast("Couldn't save to ${folders.root}: is the storage full?")
            started = false
            prefs.edit().putString("machine", m.name).apply()
            recreate()
        }
    }

    private fun machines() {
        panelBack = { openMenu() }
        showPanel("Computers", "Each one keeps its place while you use another", Machine.entries.map { m ->
            Row(m.label + if (m == machine) "  (this one)" else "", m.about) { setMachine(m) }
        }, machine.ordinal)
    }

    private fun openPending() {
        val uri = pendingOpen?.data ?: return
        pendingOpen = null
        if (uri.scheme == "file") { choose(File(uri.path ?: return)); return }
        work({
            // Another app's file: take a copy.
            runCatching {
                val name = contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null } ?: "card.img"
                File(File(cacheDir, "opened").apply { mkdirs() }, Folders.safeName(name)).also { f ->
                    contentResolver.openInputStream(uri)!!.use { i -> f.outputStream().use { o -> i.copyTo(o) } }
                }
            }.getOrNull()
        }) { f -> if (f == null) toast("Couldn't open that file") else choose(f) }
    }

    /** Does a job off the main thread with the computer paused, then something with the result. */
    private fun <T> work(job: () -> T, then: (T) -> Unit) {
        busy = true
        updateRunning()
        thread {
            val r = job()
            runOnUiThread { busy = false; then(r); updateRunning() }
        }
    }

    // ------------------------------------------------------------ cards

    /** Opens a file or folder as the card. */
    private fun choose(source: File) {
        if (folders.romFor(source) != null) { useRom(source); return }
        if (whole && !started) { toast("That isn't a ${machine.label}'s ROM"); return }
        val made = folders.card(source)
        if (folders.kind(source) == null) { toast("That isn't a DOS program, a zip or a card image"); return }
        if (!made.exists()) { build(source, made); return }
        val changed = source.walkTopDown().maxDepth(6).any { it.lastModified() > made.lastModified() }
        if (!changed) { insert(made); return }
        panelBack = { openMenu() }
        showPanel(source.name, "You've used this before, and the original has changed since", listOf(
            Row("Use the card as you left it", "With anything you've saved on it") { insert(made) },
            Row("Make the card again", "From the original, without what you saved on it") { build(source, made) },
        ))
    }

    private fun build(source: File, made: File) {
        val tmp = File(made.path + ".new")
        work({ folders.makeCard(source, tmp) }) { err ->
            if (err.isNotEmpty() || !tmp.renameTo(made)) {
                tmp.delete()
                val why = err.ifEmpty { "Couldn't save the card" }
                if (panel.visibility == View.VISIBLE) panel.setNote(why) else toast(why)
            } else insert(made)
        }
    }

    private fun insert(made: File, quiet: Boolean = false) = work({ Native.insertCard(made.path) }) { d ->
        if (d == 0) {
            toast("${made.name} isn't a card the ${machine.label} can read")
            if (quiet && !whole) Native.reset()
        } else {
            card = made
            drive = d.toChar()
            prefs.edit().putString(cardKey, made.path).apply()
            if (!whole && (quiet || drive == 'D')) Native.reset()
            closePanel()
            if (!quiet) toast(if (whole) "${made.name} is in the slot. ${machine.cardIs}" else "${made.name} is in drive $drive:")
        }
    }

    private val cardKey get() = when (machine) { Machine.LX200 -> "card"; Machine.JORNADA -> "jornada card"; else -> "card in ${machine.name}" }

    private fun blankCard() = work({ folders.blankCard() }) { f -> if (f == null) toast("Couldn't make a card: is the storage full?") else insert(f) }

    private fun copyOut() {
        val c = card ?: return
        work({ folders.copyOut(c) }) { r -> panel.setNote(if (r == null) "Couldn't copy from the card" else "${r.second} ${if (r.second == 1) "file is" else "files are"} now in ${r.first}") }
    }

    // ------------------------------------------------------------ menu and browser

    private fun showPanel(title: String, text: String, rows: List<Row>, select: Int = 0) {
        keyboard.releaseAll()
        panel.show(title, text, rows, select)
        updateRunning()
    }

    private fun closePanel() {
        panel.visibility = View.GONE
        updateRunning()
    }

    private fun openMenu(select: Int = 0) {
        if (!started) return
        panelBack = { closePanel() }
        if (panel.visibility != View.VISIBLE) save()
        val rows = mutableListOf<Row>()
        fun again() = openMenu(panel.selection)
        fun toggle(title: String, key: String, default: Boolean, detail: String = "", changed: () -> Unit) {
            val on = prefs.getBoolean(key, default)
            rows += Row("$title: ${if (on) "on" else "off"}", detail) { prefs.edit().putBoolean(key, !on).apply(); changed(); again() }
        }
        fun screenRow() {
            rows += Row("Screen: ${if (psion && look() == Look.LCD) "5mx" else look().label}") {
                prefs.edit().putString("look", Look.entries[(look().ordinal + 1) % Look.entries.size].name).apply()
                Native.setShades(shades())
                again()
            }
        }
        rows += Row("Resume") { closePanel() }
        rows += Row("Computer: ${machine.label}", "Choose another") { machines() }
        rows += Row("Open a card", if (whole) "Any file, a zip, a folder or a card image" else "A DOS program, a zip, a folder or a disk image") { browse(browsing ?: folders.root) }
        card?.let { c -> rows += Row("Take the card out", c.name) { Native.eject(); if (drive == 'D') Native.reset(); card = null; prefs.edit().remove(cardKey).apply(); again() } }
        if (whole && card != null) rows += Row("Copy the card's files to this device", "Into KilobytePocket/${machine.label}") { copyOut() }
        if (whole && card == null) rows += Row("New blank card", "To save things on") { blankCard() }
        if (whole) {
            rows += Row("Switch it off", if (psion) "Press Esc, or tap the screen, to wake it" else "Press its on/off key to wake it, just as you left it") { closePanel(); switchOff() }
            rows += Row("Paste", "Types what you've copied in Android") { closePanel(); paste() }
            rows += Row("Reset button", "If it gets stuck. What you've saved on it is kept") { Native.restartWhole(false); closePanel() }
            val at = rows.size
            if (machine != Machine.PSIREN) rows += Row("Clear its memory", "Back to how it left the shop") { askToClear(at) }
            val pace = prefs.getInt("pace", 100)
            rows += Row("Speed: " + if (pace == 100) "${machine.short} (${machine.clock})" else "${pace / 100} times a ${machine.short}", "Or as near as this device can manage") {
                val n = when (pace) { 100 -> 200; 200 -> if (psion) 400 else 100; else -> 100 }
                prefs.edit().putInt("pace", n).apply()
                Native.setPace(n)
                again()
            }
            if (psion) toggle("WiFi modem", "modem", true, if (machine == Machine.PSIREN) "In its serial port, for Web and DOS. It uses this device's connection" else "In its serial port. Dial 777 for the internet, using this device's") { Native.setModem(prefs.getBoolean("modem", true)) }
            if (psion) screenRow()
        } else {
            rows += Row("Restart the 200LX") { Native.reset(); closePanel() }
            val speed = prefs.getInt("speed", 1)
            rows += Row("Speed: " + if (speed == 1) "200LX (7.91 MHz)" else "$speed times a 200LX") {
                val n = when (speed) { 1 -> 2; 2 -> 4; 4 -> 8; else -> 1 }
                prefs.edit().putInt("speed", n).apply()
                Native.setSpeed(n)
                again()
            }
            toggle("WiFi modem", "modem", true, "On COM1, and as a network card for DOS. It uses this device's connection") { Native.setModem(prefs.getBoolean("modem", true)) }
            rows += Row("Zoom: " + ZOOMS[prefs.getInt("zoom", 0)], "Or Fn and the space bar. Drag the screen to look around") { nextZoom(); again() }
            screenRow()
        }
        if (otherDisplay() != null) {
            toggle("Use both screens", "dual", true) { placeScreens() }
            if (prefs.getBoolean("dual", true)) toggle("Swap the screens", "swap", false) { placeScreens() }
        }
        if (second == null) toggle("Keyboard on screen", "keyboard", true, if (whole) "" else "Tap the 200LX's screen to bring it back") { arrange() }
        toggle("Keys buzz", "haptics", true) { keyboard.haptics = prefs.getBoolean("haptics", true) }
        rows += Row("About and licences") {
            panelBack = { openMenu(rows.size - 2) }
            val text = assets.open("NOTICES.txt").use { it.readBytes() }.decodeToString().trim()
            showPanel("About Kilobyte Pocket", "", text.split("\n\n").map { Row("", it) {} })
        }
        rows += Row("Close Kilobyte Pocket") { finish() }
        val v = runCatching { packageManager.getPackageInfo(packageName, 0).versionName }.getOrNull() ?: ""
        showPanel("Kilobyte Pocket $v", (if (whole) machine.label else "HP 200LX, with FreeDOS") + (card?.let { if (whole) "\n${it.name} is in the slot" else "\n${it.name} is in drive $drive:" } ?: ""), rows, select)
    }

    private fun askToClear(from: Int) {
        panelBack = { openMenu(from) }
        showPanel("Clear the ${machine.short}'s memory?", "Everything saved on it goes, and ${machine.cleared}. This can't be undone.", listOf(
            Row("Keep it") { openMenu(from) },
            Row("Clear it") { Native.restartWhole(true); closePanel() },
        ))
    }

    private fun nextZoom() {
        if (whole) return
        val z = (prefs.getInt("zoom", 0) + 1) % ZOOMS.size
        prefs.edit().putInt("zoom", z).apply()
        Native.setZoom(z)
        lcd.requestLayout()
    }

    /** Our own file browser. */
    private fun browse(dir: File) {
        browsing = dir
        val volumes = folders.volumes()
        val atTop = volumes.any { it == dir }
        val rows = mutableListOf<Row>()
        if (!atTop) dir.parentFile?.let { up -> rows += Row("..  (up a folder)") { browse(up) } }
        else for (v in volumes) if (v != dir) rows += Row(if (v == volumes[0]) "Internal storage" else "SD card  ${v.name}") { browse(v) }
        val files = dir.listFiles()?.filter { !it.name.startsWith(".") }.orEmpty().sortedBy { it.name.lowercase() }
        if (!atTop && dir != folders.root && files.any { it.isFile }) rows += Row("Use this whole folder as a card", "Everything in ${dir.name}") { choose(dir) }
        for (f in files) if (f.isDirectory) rows += Row("${f.name}/") { browse(f) }
        if (whole && !started) {
            for (f in files) if (f.isFile && folders.romFor(f) == machine) rows += Row(f.name, "${machine.label} ROM") { useRom(f) }
            panelBack = { if (started) openMenu() else askForRom() }
            showPanel(dir.path, "Choose the ${machine.label}'s ROM, or a zip with it in", rows, if (rows.size > 1 && !atTop) 1 else 0)
            return
        }
        for (f in files) if (f.isFile) {
            val what = when (folders.kind(f)) { Kind.IMAGE -> "Card or disk image"; Kind.PROGRAM -> if (whole) "File" else "DOS program"; Kind.ZIP -> "Zip"; else -> null } ?: continue
            rows += Row(f.name, what) { choose(f) }
        }
        panelBack = { openMenu() }
        showPanel(dir.path, if (whole) "Choose a file, a zip or a card image, or open a folder and use the whole of it" else "Choose a program, a zip of one, or a disk image. If a program needs other files, open their folder and use the whole of it", rows, if (rows.size > 1 && !atTop) 1 else 0)
    }

    // ------------------------------------------------------------ screens

    private fun otherDisplay() = (getSystemService(Context.DISPLAY_SERVICE) as DisplayManager)
        .getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).firstOrNull()

    private fun keyboardShown() = prefs.getBoolean("keyboard", true)

    /** The LCD on the main screen and the keyboard on the other, if there is one. */
    private fun placeScreens() {
        val display = if (prefs.getBoolean("dual", true)) otherDisplay() else null
        val away: View = if (prefs.getBoolean("swap", false)) lcd else keyboard
        if (display != null && second?.isShowing == true && second?.display?.displayId == display.displayId && away.parent !== root) return
        for (v in listOf(lcd, keyboard)) if (v.parent !== root || display != null) (v.parent as? ViewGroup)?.removeView(v)
        second?.dismiss()
        second = null
        if (display != null) {
            val holder = FrameLayout(this).apply { setBackgroundColor(0xFF1B1F1D.toInt()); addView(away) }
            val s = SecondScreen(this, display, holder, ::dispatchKeyEvent, ::dispatchGenericMotionEvent)
            try { s.show(); second = s } catch (e: WindowManager.InvalidDisplayException) { holder.removeView(away) }
        }
        for (v in listOf(lcd, keyboard)) if (v.parent == null) root.addView(v, 0)
        arrange()
    }

    private fun arrange() {
        val w = root.width
        val h = root.height
        if (w == 0 || h == 0) return
        fun place(v: View, l: Int, t: Int, r: Int, b: Int) {
            v.layoutParams = FrameLayout.LayoutParams(maxOf(1, r - l), maxOf(1, b - t)).apply { leftMargin = l; topMargin = t }
        }
        keyboard.visibility = View.VISIBLE
        if (second != null) {
            val whole = FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
            if (lcd.parent === root) { place(lcd, safe.left, safe.top, w - safe.right, h - safe.bottom); keyboard.layoutParams = whole }
            else { place(keyboard, safe.left, safe.top, w - safe.right, h - safe.bottom); lcd.layoutParams = whole }
            return
        }
        val left = safe.left
        val right = w - safe.right
        val top = safe.top
        if (!keyboardShown()) {
            keyboard.visibility = View.GONE
            place(lcd, left, top, right, h - safe.bottom)
            return
        }
        // The LCD as wide as it can be, leaving the keyboard at least half the height.
        val lcdH = minOf(((right - left) / machine.shape).toInt(), (h - top) * 47 / 100)
        // On a tall phone, the pair sit together with the keys within reach of the thumbs.
        val keysH = minOf(h - safe.bottom - top - lcdH, ((right - left) * 0.76f).toInt())
        val split = h - safe.bottom - keysH
        place(lcd, left, if (split - top - lcdH > lcdH / 2) (top + split - lcdH) / 2 else top, right, if (split - top - lcdH > lcdH / 2) (top + split + lcdH) / 2 else split)
        place(keyboard, left, split, right, h - safe.bottom)
    }

    // ------------------------------------------------------------ keys

    private fun tap(vararg codes: Int) {
        for (c in codes) Native.key(c, true)
        for (c in codes.reversed()) Native.key(c, false)
    }

    private fun type(s: String) { for (c in s) Native.type(c.code) }

    private fun tapOwn(vararg codes: Int) {
        for (c in codes) Native.ownKey(c, true)
        for (c in codes.reversed()) Native.ownKey(c, false)
    }

    /** The 5mx's off is Fn and Esc. */
    private fun switchOff() { if (Native.asleep()) return; if (psion) tapOwn(0x56, machine.onKey) else tapOwn(machine.onKey) }

    private fun special(what: Special, name: String) {
        if (whole) { if (Native.asleep()) tapOwn(machine.onKey) else openMenu(); return }
        when (what) {
            Special.ON -> openMenu()
            Special.OFF -> finish()
            Special.APP -> toast("$name is one of HP's built-in programs. They live in the 200LX's ROM, which Kilobyte Pocket can't use yet")
            Special.ZOOM -> nextZoom()
            Special.PRINT -> tap(0x2A, 0x37)
            Special.BREAK -> tap(0x1D, 0x46)
            Special.DATE -> type(SimpleDateFormat("dd/MM/yy", Locale.UK).format(Date()))
            Special.TIME -> type(SimpleDateFormat("HH:mm", Locale.UK).format(Date()))
            Special.PASTE -> paste()
            else -> {}
        }
    }

    private fun paste() {
        val clip = (getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).primaryClip
        val s = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(this)?.toString().orEmpty().take(2000)
        if (s.isEmpty()) { toast("There's nothing to paste"); return }
        // A little at a time: DOS only remembers fifteen keys.
        val step = object : Runnable {
            var i = 0
            override fun run() { if (i < s.length && resumed) { Native.type(s[i++].code); handler.postDelayed(this, 45) } }
        }
        step.run()
    }

    /** The Windows key, or the 5mx's Menu. */
    private val menuKey get() = if (psion) 0x36 else 0x71

    /** A real keyboard's key, or a gamepad's button, as a PC key; 0 if it's neither. */
    private fun codeFor(e: KeyEvent): Int {
        when (e.keyCode) {
            KeyEvent.KEYCODE_DPAD_UP -> return 0x48
            KeyEvent.KEYCODE_DPAD_DOWN -> return 0x50
            KeyEvent.KEYCODE_DPAD_LEFT -> return 0x4B
            KeyEvent.KEYCODE_DPAD_RIGHT -> return 0x4D
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_DPAD_CENTER -> return 0x1C
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_ESCAPE -> return 0x01
            KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_SPACE -> return 0x39
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_TAB -> return 0x0F
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_PAGE_UP -> return 0x49
            KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_PAGE_DOWN -> return 0x51
            KeyEvent.KEYCODE_DEL -> return 0x0E
            KeyEvent.KEYCODE_FORWARD_DEL -> return 0x53
            KeyEvent.KEYCODE_INSERT -> return 0x52
            KeyEvent.KEYCODE_MOVE_HOME -> return 0x47
            KeyEvent.KEYCODE_MOVE_END -> return 0x4F
            KeyEvent.KEYCODE_SHIFT_LEFT -> return 0x2A
            KeyEvent.KEYCODE_SHIFT_RIGHT -> return 0x36
            KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> return 0x1D
            KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> return 0x38
            KeyEvent.KEYCODE_CAPS_LOCK -> return 0x3A
            KeyEvent.KEYCODE_SCROLL_LOCK, KeyEvent.KEYCODE_BREAK -> return 0x46
        }
        if (e.keyCode in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F10) return 0x3B + e.keyCode - KeyEvent.KEYCODE_F1
        if (e.keyCode in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z) return LETTERS[e.keyCode - KeyEvent.KEYCODE_A]
        // Digits by position; with Shift, the character depends on the keyboard's country.
        if (e.keyCode in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 && !e.isShiftPressed) return if (e.keyCode == KeyEvent.KEYCODE_0) 0x0B else e.keyCode - KeyEvent.KEYCODE_1 + 2
        return 0
    }

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        val down = e.action == KeyEvent.ACTION_DOWN
        val first = down && e.repeatCount == 0
        if (panel.visibility == View.VISIBLE) {
            when (e.keyCode) {
                KeyEvent.KEYCODE_DPAD_UP -> if (down) panel.move(-1)
                KeyEvent.KEYCODE_DPAD_DOWN -> if (down) panel.move(1)
                KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_PAGE_UP -> if (down) panel.move(-8)
                KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_PAGE_DOWN -> if (down) panel.move(8)
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> if (first && !busy) panel.choose()
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_L2 -> if (first && !busy) panel.back()
                else -> return super.dispatchKeyEvent(e)
            }
            return true
        }
        when (e.keyCode) {
            KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_MODE, KeyEvent.KEYCODE_MENU -> { if (first) openMenu(); return true }
            KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_R2 -> { if (whole) Native.ownKey(menuKey, down) else if (first) nextZoom(); return true }
            KeyEvent.KEYCODE_META_LEFT, KeyEvent.KEYCODE_META_RIGHT -> if (whole) { Native.ownKey(menuKey, down); return true }
        }
        val code = codeFor(e)
        if (code != 0) { Native.key(code, down); return true }
        val c = e.unicodeChar
        if (c in 32..126) { if (down) Native.type(c); return true }
        return super.dispatchKeyEvent(e)
    }

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE) return super.dispatchGenericMotionEvent(e)
        var now = 0
        for ((ax, ay) in listOf(MotionEvent.AXIS_X to MotionEvent.AXIS_Y, MotionEvent.AXIS_HAT_X to MotionEvent.AXIS_HAT_Y)) {
            if (e.getAxisValue(ay) < -0.5f) now = now or 1
            if (e.getAxisValue(ay) > 0.5f) now = now or 2
            if (e.getAxisValue(ax) < -0.5f) now = now or 4
            if (e.getAxisValue(ax) > 0.5f) now = now or 8
        }
        if (now == stick) return true
        val open = panel.visibility == View.VISIBLE
        for ((i, code) in ARROWS.withIndex()) {
            val bit = 1 shl i
            if (now and bit == stick and bit) continue
            val pressed = now and bit != 0
            if (!open) Native.key(code, pressed) else if (pressed) panel.move(intArrayOf(-1, 1, -8, 8)[i])
        }
        stick = now
        return true
    }

    companion object {
        private val ZOOMS = listOf("the whole screen", "medium (53 columns)", "large (40 columns)")
        private val ARROWS = intArrayOf(0x48, 0x50, 0x4B, 0x4D)
        private val LETTERS = intArrayOf(0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C)
    }
}
