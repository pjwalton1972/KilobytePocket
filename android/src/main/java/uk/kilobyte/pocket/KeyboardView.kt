// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.min

/** What a key does that isn't a PC key. */
enum class Special { NONE, APP, ON, PASTE, DATE, TIME, ZOOM, PRINT, BREAK, CAPS, OFF }

class Key(
    val label: String,
    val code: Int,                      // PC scan code
    val col: Float,
    val row: Int,
    val width: Float = 1f,
    val shifted: Char = 0.toChar(),     // what Shift gives, if it isn't just the capital
    val fnCode: Int = 0,
    val fn: Special = Special.NONE,
    val fnLabel: String = "",
    val special: Special = Special.NONE,
    val dark: Boolean = false,
) {
    val rect = RectF()                  // the key itself
    val area = RectF()                  // where a touch counts
}

/**
 * The 200LX's keyboard, laid out from the real one: 14 columns by 6 rows, with the number pad
 * at the right. Shift, Ctrl, Alt and Fn can be held, or tapped to apply to the next key.
 */
@SuppressLint("ViewConstructor")
class KeyboardView(context: Context, private val special: (Special, String) -> Unit) : View(context) {
    var haptics = true
    private val keys = mutableListOf<Key>()
    private val handler = Handler(Looper.getMainLooper())
    private val touches = HashMap<Int, Key>()       // finger to key
    private val sent = HashMap<Key, Int>()          // key to the PC key it's holding down
    private val latched = HashSet<Key>()            // a tapped modifier, waiting for its key
    private val usedWhileHeld = HashSet<Key>()
    private var repeating: Key? = null

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val italic = Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC)

    init {
        fun k(label: String, code: Int, col: Number, row: Int, width: Number = 1f, shifted: Char = 0.toChar(), fnCode: Int = 0,
              fn: Special = Special.NONE, fnLabel: String = "", special: Special = Special.NONE, dark: Boolean = false) {
            keys += Key(label, code, col.toFloat(), row, width.toFloat(), shifted, fnCode, fn, fnLabel, special, dark)
        }
        k("ESC", 0x01, 0, 0)
        k("\\", 0x2B, 1, 0, shifted = '|')
        for (i in 1..10) k("F$i", 0x3A + i, 1 + i, 0)
        k("\u25B2", 0x48, 12, 0, fnCode = 0x49, fnLabel = "PG UP")
        k("ON", 0, 13, 0, special = Special.ON, fn = Special.OFF, fnLabel = "OFF")

        k("TAB", 0x0F, 0, 1)
        val apps = listOf("FILER" to '!', "APPT" to '@', "PHONE" to '#', "MEMO" to '$', "QUICKEN" to '~', "LOTUS" to '^', "HP CALC" to '&', "MORE" to '`')
        apps.forEachIndexed { i, (name, c) -> k(name, 0, 1 + i, 1, shifted = c, special = Special.APP) }
        k("\u2190", 0x0E, 9, 1, fnCode = 0x46, fnLabel = "SCRL")
        k("DEL", 0x53, 10, 1, fnCode = 0x52, fnLabel = "INS")
        k("\u25C4", 0x4B, 11, 1, fnCode = 0x47, fnLabel = "HOME")
        k("\u25BC", 0x50, 12, 1, fnCode = 0x51, fnLabel = "PG DN")
        k("\u25BA", 0x4D, 13, 1, fnCode = 0x4F, fnLabel = "END")

        "QWERTYUIOP".forEachIndexed { i, c -> k("$c", 0x10 + i, i, 2) }
        "ASDFGHJKL".forEachIndexed { i, c -> k("$c", 0x1E + i, i + 0.5f, 3) }
        k("CTRL", CTRL, 0, 4)
        "ZXCVBNM".forEachIndexed { i, c -> k("$c", 0x2C + i, 1 + i, 4) }
        k("ENTER", 0x1C, 8, 4, 2)
        k("\u21E7", SHIFT, 0, 5)
        k("ALT", ALT, 1, 5)
        k("Fn", FN, 2, 5)
        k("", 0x39, 3, 5, 3, fn = Special.ZOOM, fnLabel = "ZOOM")
        k(",", 0x33, 6, 5, shifted = ';', fn = Special.DATE, fnLabel = "DATE")
        k(".", 0x34, 7, 5, shifted = ':', fn = Special.TIME, fnLabel = "TIME")
        k("MENU", ALT, 8, 5, fn = Special.BREAK, fnLabel = "BREAK", dark = true)
        k("\u21E7", SHIFT, 9, 5)

        k("7", 0x08, 10, 2, shifted = '{', dark = true)
        k("8", 0x09, 11, 2, shifted = '}', dark = true)
        k("9", 0x0A, 12, 2, shifted = '(', dark = true)
        k("/", 0x35, 13, 2, shifted = ')', dark = true)
        k("4", 0x05, 10, 3, shifted = '[', dark = true)
        k("5", 0x06, 11, 3, shifted = ']', dark = true)
        k("6", 0x07, 12, 3, shifted = '\'', dark = true)
        k("*", 0x37, 13, 3, shifted = '"', dark = true)
        k("1", 0x02, 10, 4, shifted = '<', dark = true)
        k("2", 0x03, 11, 4, shifted = '>', dark = true)
        k("3", 0x04, 12, 4, shifted = '?', dark = true)
        k("-", 0x0C, 13, 4, shifted = '_', dark = true)
        k("0", 0x0B, 10, 5, fn = Special.PRINT, fnLabel = "PRT SC", dark = true)
        k(".", 0x34, 11, 5, shifted = ':', dark = true)
        k("=", 0x0D, 12, 5, shifted = '=', dark = true)
        k("+", 0x4E, 13, 5, shifted = '%', fn = Special.PASTE, fnLabel = "PASTE", dark = true)
    }

    private fun modifier(k: Key) = k.label != "MENU" && (k.code == SHIFT || k.code == CTRL || k.code == ALT || k.code == FN)
    private fun active(code: Int) = keys.any { it.code == code && modifier(it) && (it in latched || touches.containsValue(it)) }

    // ------------------------------------------------------------ layout and drawing

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        // Keys can be stretched tall, to fill a phone's width of keyboard, but not silly.
        val u = (w - paddingLeft - paddingRight) / 14.3f
        val v = min((h - paddingTop - paddingBottom) / 6.2f, u * 1.75f)
        val x0 = paddingLeft + u * 0.15f
        val y0 = paddingTop + (h - paddingTop - paddingBottom - v * 6) / 2
        for (k in keys) {
            val l = x0 + k.col * u
            val t = y0 + k.row * v
            k.area.set(l, t, l + k.width * u, t + v)
            k.rect.set(l + u * 0.07f, t + v * 0.26f, l + k.width * u - u * 0.07f, t + v * 0.94f)
        }
    }

    override fun onDraw(canvas: Canvas) {
        canvas.drawColor(BODY)
        for (k in keys) drawKey(canvas, k)
    }

    private fun text(c: Canvas, s: String, x: Float, y: Float, size: Float, colour: Int, room: Float) {
        paint.typeface = italic
        paint.textSize = size
        paint.color = colour
        paint.style = Paint.Style.FILL
        paint.textAlign = Paint.Align.CENTER
        val w = paint.measureText(s)
        if (w > room) paint.textSize = size * room / w
        c.drawText(s, x, y - (paint.ascent() + paint.descent()) / 2, paint)
    }

    private fun drawKey(c: Canvas, k: Key) {
        val r = k.rect
        val down = touches.containsValue(k) || k in latched
        val small = min(k.area.height() * 0.24f, k.area.width() * 0.4f)
        val top = (k.area.top + r.top) / 2
        val cap = min(r.height() * 0.62f, k.area.width() * 0.6f)
        // The legends on the case above: orange for Shift, violet for Fn.
        val orange = if (k.label == "0") "CAPS" else if (k.shifted != 0.toChar() && k.shifted.toString() != k.label) k.shifted.toString() else ""
        val both = orange.isNotEmpty() && k.fnLabel.isNotEmpty()
        val room = r.width() * if (both) 0.48f else 1f
        if (orange.isNotEmpty()) text(c, orange, if (both) r.left + r.width() * 0.22f else r.centerX(), top, small * if (orange.length == 1) 1.25f else 1f, ORANGE, room)
        if (k.fnLabel.isNotEmpty()) text(c, k.fnLabel, if (both) r.right - r.width() * 0.26f else r.centerX(), top, small, VIOLET, room)

        val round = min(r.width(), r.height()) * 0.14f
        paint.style = Paint.Style.FILL
        paint.color = 0xFF0E1110.toInt()
        c.drawRoundRect(r.left, r.top + r.height() * 0.06f, r.right, r.bottom + r.height() * 0.05f, round, round, paint)
        paint.color = when { down -> 0xFFFFFFFF.toInt(); k.dark -> 0xFF343B3A.toInt(); else -> CREAM }
        c.drawRoundRect(r, round, round, paint)
        val ink = if (k.dark && !down) CREAM else 0xFF1C1F1D.toInt()
        val x = r.centerX()
        val y = r.centerY()
        when {
            k.special == Special.APP -> {
                val f = RectF(r.left + r.width() * 0.07f, r.top + r.height() * 0.07f, r.right - r.width() * 0.07f, r.bottom - r.height() * 0.07f)
                paint.color = TEAL
                c.drawRoundRect(f, round, round, paint)
                appIcon(c, k.label, f)
            }
            k.code == FN -> {
                paint.color = 0xFF6D57A5.toInt()
                c.drawRoundRect(r.left + r.width() * 0.07f, r.top + r.height() * 0.07f, r.right - r.width() * 0.07f, r.bottom - r.height() * 0.07f, round, round, paint)
                text(c, "Fn", x, y, cap * 0.8f, CREAM, r.width() * 0.7f)
            }
            k.code == SHIFT -> arrow(c, r)
            else -> text(c, k.label, x, y, if (k.label.length > 1) cap * 0.72f else cap, ink, r.width() * 0.84f)
        }
    }

    private val path = Path()

    private fun arrow(c: Canvas, r: RectF) {
        val s = min(r.width(), r.height()) * 0.34f
        val x = r.centerX()
        val y = r.centerY()
        path.reset()
        path.moveTo(x, y - s); path.lineTo(x + s, y); path.lineTo(x + s * 0.45f, y); path.lineTo(x + s * 0.45f, y + s * 0.8f)
        path.lineTo(x - s * 0.45f, y + s * 0.8f); path.lineTo(x - s * 0.45f, y); path.lineTo(x - s, y); path.close()
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = s * 0.24f
        paint.color = ORANGE
        c.drawPath(path, paint)
    }

    /** The picture on a blue key, with its name under it. */
    private fun appIcon(c: Canvas, name: String, f: RectF) {
        val s = min(f.width() * 0.3f, f.height() * 0.22f)
        val x = f.centerX()
        val y = f.top + f.height() * 0.36f
        paint.color = 0xFFF3ECE0.toInt()
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = s * 0.25f
        when (name) {
            "FILER" -> {
                path.reset()
                path.moveTo(x - s * 1.3f, y + s * 0.8f); path.lineTo(x - s * 1.3f, y - s * 0.8f); path.lineTo(x - s * 0.3f, y - s * 0.8f)
                path.lineTo(x, y - s * 0.4f); path.lineTo(x + s * 1.3f, y - s * 0.4f); path.lineTo(x + s * 1.3f, y + s * 0.8f); path.close()
                c.drawPath(path, paint)
            }
            "APPT" -> { c.drawCircle(x, y, s, paint); c.drawLine(x, y, x, y - s * 0.7f, paint); c.drawLine(x, y, x + s * 0.55f, y, paint) }
            "PHONE" -> {
                path.reset()
                path.moveTo(x - s, y - s * 0.7f); path.quadTo(x - s * 0.8f, y + s, x + s, y + s * 0.8f)
                paint.strokeWidth = s * 0.4f
                paint.strokeCap = Paint.Cap.ROUND
                c.drawPath(path, paint)
                paint.strokeCap = Paint.Cap.BUTT
            }
            "MEMO" -> for (i in -1..1) c.drawLine(x - s, y + i * s * 0.6f, x + s, y + i * s * 0.6f, paint)
            else -> text(c, mapOf("QUICKEN" to "Q", "LOTUS" to "123", "HP CALC" to "+ \u2212 \u00D7", "MORE" to "&\u2026")[name] ?: "", x, y, s * 2f, 0xFFF3ECE0.toInt(), f.width() * 0.86f)
        }
        text(c, name, x, f.bottom - f.height() * 0.2f, f.height() * 0.27f, 0xFF10302D.toInt(), f.width() * 0.92f)
    }

    // ------------------------------------------------------------ touches

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                val k = at(e.getX(i), e.getY(i))
                if (k != null && !touches.containsValue(k)) { touches[e.getPointerId(i)] = k; press(k) }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> touches.remove(e.getPointerId(e.actionIndex))?.let { release(it) }
            MotionEvent.ACTION_CANCEL -> releaseAll()
        }
        invalidate()
        return true
    }

    private fun at(x: Float, y: Float) = keys.firstOrNull { it.area.contains(x, y) }

    private fun press(k: Key) {
        if (haptics) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
        if (modifier(k)) {
            // A second tap lets go of a latched one.
            if (latched.remove(k)) { usedWhileHeld += k; return }
            usedWhileHeld -= k
            if (k.code != FN) Native.key(k.code, true)
            return
        }
        for (m in touches.values) if (modifier(m)) usedWhileHeld += m
        val fn = active(FN)
        when {
            fn && k.fn != Special.NONE -> special(k.fn, k.label)
            fn && k.fnCode != 0 -> hold(k, k.fnCode)
            k.label == "0" && active(SHIFT) -> { Native.key(0x3A, true); Native.key(0x3A, false) }
            active(SHIFT) && k.shifted != 0.toChar() -> Native.type(k.shifted.code)
            k.special != Special.NONE -> special(k.special, k.label)
            else -> hold(k, k.code)
        }
    }

    private fun hold(k: Key, code: Int) {
        Native.key(code, true)
        sent[k] = code
        handler.removeCallbacks(again)
        repeating = k
        handler.postDelayed(again, 500)
    }

    private val again = object : Runnable {
        override fun run() {
            val code = sent[repeating ?: return] ?: return
            Native.key(code, true)
            handler.postDelayed(this, 80)
        }
    }

    private fun release(k: Key) {
        if (modifier(k)) {
            if (usedWhileHeld.remove(k)) { if (k.code != FN) Native.key(k.code, false) }
            else latched += k               // tapped on its own: wait for the next key
            return
        }
        if (repeating == k) { handler.removeCallbacks(again); repeating = null }
        sent.remove(k)?.let { Native.key(it, false) }
        for (m in latched) if (m.code != FN) Native.key(m.code, false)
        latched.clear()
    }

    fun releaseAll() {
        handler.removeCallbacks(again)
        repeating = null
        for (c in sent.values) Native.key(c, false)
        for (m in latched + touches.values.filter { modifier(it) }) if (m.code != FN) Native.key(m.code, false)
        sent.clear(); latched.clear(); touches.clear(); usedWhileHeld.clear()
        invalidate()
    }

    companion object {
        const val SHIFT = 0x2A
        const val CTRL = 0x1D
        const val ALT = 0x38
        const val FN = 0x100
        private val BODY = 0xFF2A302D.toInt()
        private val CREAM = 0xFFE9D8C3.toInt()
        private val TEAL = 0xFF4F9E98.toInt()
        private val ORANGE = 0xFFF07B38.toInt()
        private val VIOLET = 0xFFA796DB.toInt()
    }
}
