// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import kotlin.math.min

/**
 * The Jornada 720's keyboard, laid out from the real one. Windows CE does the work: these are its own
 * keys, with yellow for Fn, blue for Alt and small white figures for the number pad.
 */
@SuppressLint("ViewConstructor")
class JornadaKeyboard(context: Context, private val special: (Special, String) -> Unit) : KeyboardView(context) {
    override val face: Typeface = Typeface.create("sans-serif", Typeface.BOLD)
    override val body = 0xFF1A2036.toInt()
    override val repeats = false

    init {
        var x = 0f
        var row = 0
        fun k(label: String, code: Int, width: Float, shifted: Char = 0.toChar(), fn: String = "", corner: String = "", alt: String = "",
              special: Special = Special.NONE) {
            keys += Key(label, code, x, row, width, shifted, fnLabel = fn, corner = corner, alt = alt, special = special)
            x += width
        }
        k("esc", 0x01, 0.9f)
        x += 0.15f
        for (i in APPS.indices) k(APPS[i], 0x02 + i, 1f, special = Special.APP)
        x += 0.15f
        k("on/off", 0x7F, 1.1f, special = Special.ON)

        row = 1; x = 0f
        val pad1 = mapOf('7' to "7", '8' to "8", '9' to "9", '0' to "/")
        val fn1 = mapOf('1' to "~", '2' to "`", '3' to "\u00A3", '4' to "\u20AC")
        "1234567890-=".forEachIndexed { i, c -> k("$c", 0x11 + i, 1f, "!@#\$%^&*()_+"[i], fn1[c] ?: "", pad1[c] ?: "") }
        k("\u2190", 0x2C, 1.3f)

        row = 2; x = 0.55f
        val pad2 = mapOf('Y' to "4", 'U' to "5", 'I' to "6", 'O' to "\u00D7")
        "QWERTYUIOP\\".forEachIndexed { i, c -> k("$c", 0x21 + i, 1.063f, if (c == '\\') '|' else 0.toChar(), if (c == 'P') "{" else if (c == '\\') "}" else "", pad2[c] ?: "") }
        k("enter", 0x4C, WIDE - x)                  // it goes down into the next row

        row = 3; x = 0f
        k("tab", 0x51, 0.8f)
        val pad3 = mapOf('H' to "1", 'J' to "2", 'K' to "3", 'L' to "\u2212")
        "ASDFGHJKL".forEachIndexed { i, c -> k("$c", 0x31 + i, 1.04f, corner = pad3[c] ?: "") }
        k(";", 0x3A, 1.04f, ':', "[")
        k("'", 0x4B, 1.04f, '"', "]")

        row = 4; x = 0f
        k("shift", SHIFT, 1.18f, fn = "caps")
        val pad4 = mapOf('N' to "0", 'M' to ",")
        "ZXCVBNM".forEachIndexed { i, c -> k("$c", 0x41 + i, 1.08f, corner = pad4[c] ?: "") }
        k(",", 0x48, 1.08f, '<', corner = ".")
        k(".", 0x49, 1.08f, '>', corner = "+")
        k("\u25B2", 0x5A, 1.08f, alt = "pg up")
        k("shift", RSHIFT, WIDE - x)

        row = 5; x = 0f
        k("ctrl", CTRL, 1.18f, fn = "num")
        k("win", 0x71, 1f)
        k("alt", ALT, 1f)
        k("fn", FN, 0.95f)
        k("", 0x74, 4f)
        k("/", 0x78, 1.03f, '?')
        k("del", 0x79, 1f)
        k("\u25C4", 0x69, 1.05f, alt = "home")
        k("\u25BC", 0x6A, 1.04f, alt = "pg dn")
        k("\u25BA", 0x6B, WIDE - x, alt = "end")
    }

    override fun modifier(k: Key) = k.code == SHIFT || k.code == RSHIFT || k.code == CTRL || k.code == ALT || k.code == FN
    override fun send(code: Int, down: Boolean) = Native.jornadaKey(code, down)
    override fun pressed(k: Key) { if (k.special == Special.ON) special(k.special, k.label) else hold(k, k.code) }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        val u = (w - paddingLeft - paddingRight) / (WIDE + 0.3f)
        val v = min((h - paddingTop - paddingBottom) / 6f, u * 1.7f)    // the top row is shorter
        val x0 = paddingLeft + u * 0.15f
        val y0 = paddingTop + (h - paddingTop - paddingBottom - v * 5.75f) / 2
        for (k in keys) {
            val l = x0 + k.col * u
            val t = y0 + if (k.row == 0) 0f else (k.row - 0.25f) * v
            val high = v * if (k.row == 0) 0.75f else if (k.label == "enter") 2f else 1f
            k.area.set(l, t, l + k.width * u, t + high)
            k.rect.set(l + u * 0.04f, t + v * 0.04f, l + k.width * u - u * 0.04f, t + high - v * 0.05f)
        }
    }

    override fun drawKey(c: Canvas, k: Key) {
        val r = k.rect
        val down = touches.containsValue(k) || k in latched
        val w = r.width()
        val h = min(r.height(), w * 1.6f)
        val round = min(w, h) * 0.1f
        paint.style = Paint.Style.FILL
        paint.color = 0xFF0B0D14.toInt()
        c.drawRoundRect(r.left, r.top + h * 0.03f, r.right, r.bottom + h * 0.04f, round, round, paint)
        paint.color = if (down) 0xFFDDE3EA.toInt() else 0xFF3C4043.toInt()
        c.drawRoundRect(r, round, round, paint)
        // The flat top of the key, with the light catching its edge.
        paint.color = if (down) WHITE else 0xFF2A2D30.toInt()
        c.drawRoundRect(r.left + w * 0.02f, r.top + h * 0.02f, r.right - min(w, h) * 0.07f, r.bottom - h * 0.08f, round, round, paint)
        val ink = if (down) 0xFF15181A.toInt() else WHITE
        val yellow = if (down) 0xFF7A6A00.toInt() else 0xFFE8D85A.toInt()
        val blue = if (down) 0xFF00606C.toInt() else 0xFF5FC8D2.toInt()
        val x = r.centerX() - w * 0.02f
        val y = r.centerY() - h * 0.03f
        val s = min(h * 0.5f, w * 0.6f)
        when {
            k.special == Special.APP -> { icon(c, k.label, RectF(r.left, r.top, r.right - w * 0.05f, r.bottom - h * 0.08f), ink); return }
            k.label == "win" -> { flag(c, x, y, s * 0.42f, ink); return }
            k.label == "enter" -> {
                text(c, "enter", x, r.top + r.height() * 0.3f, s * 0.55f, ink, w * 0.84f)
                text(c, "\u21B5", x, r.top + r.height() * 0.58f, s * 0.9f, ink, w * 0.8f)
                return
            }
            k.alt.isNotEmpty() -> {
                text(c, k.label, r.left + w * 0.34f, r.top + h * 0.3f, s * 0.55f, ink, w * 0.5f)
                text(c, k.alt, x, r.top + r.height() * 0.68f, s * 0.6f, blue, w * 0.86f)
                return
            }
            k.shifted != 0.toChar() -> {
                text(c, k.shifted.toString(), r.left + w * 0.28f, r.top + r.height() * 0.24f, s * 0.62f, ink, w * 0.5f)
                text(c, k.label, r.left + w * 0.28f, r.top + r.height() * 0.63f, s * 0.72f, ink, w * 0.5f)
            }
            k.fnLabel.length > 1 -> {
                text(c, "${k.fnLabel}\u00A0lock", x, r.top + r.height() * 0.27f, s * 0.5f, yellow, w * 0.86f)
                text(c, k.label, x, r.top + r.height() * 0.66f, s * 0.62f, ink, w * 0.86f)
            }
            k.label.length > 1 -> text(c, k.label, x, y, s * 0.62f, when (k.code) { FN -> yellow; ALT -> blue; else -> ink }, w * 0.84f)
            k.label == "\u2190" -> text(c, k.label, x, y, s, ink, w * 0.8f)
            else -> text(c, k.label, r.left + w * 0.4f, r.top + r.height() * 0.42f, s, ink, w * 0.7f)
        }
        if (k.fnLabel.length == 1) text(c, k.fnLabel, r.left + w * 0.72f, r.top + r.height() * 0.24f, s * 0.6f, yellow, w * 0.4f)
        if (k.corner.isNotEmpty()) text(c, k.corner, r.left + w * 0.78f, r.top + r.height() * 0.78f, s * 0.45f, ink, w * 0.3f)
    }

    private fun flag(c: Canvas, x: Float, y: Float, s: Float, ink: Int) {
        paint.color = ink
        paint.style = Paint.Style.FILL
        val g = s * 0.12f
        for (i in 0..1) for (j in 0..1) {
            val l = if (i == 0) x - s else x + g
            val t = (if (j == 0) y - s else y + g) + if (i == 0) s * 0.12f else -s * 0.12f
            c.drawRect(l, t, l + s - g, t + s - g, paint)
        }
    }

    /** Pictures of what each quick-launch key opens. */
    private fun icon(c: Canvas, name: String, r: RectF, ink: Int) {
        val s = min(r.width() * 0.3f, r.height() * 0.32f)
        val x = r.centerX()
        val y = r.centerY()
        fun box(w: Float, h: Float) = c.drawRect(x - s * w, y - s * h, x + s * w, y + s * h, paint)
        fun line(x1: Float, y1: Float, x2: Float, y2: Float) = c.drawLine(x + s * x1, y + s * y1, x + s * x2, y + s * y2, paint)
        paint.color = ink
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = s * 0.2f
        when (name) {
            "web" -> { c.drawCircle(x, y, s, paint); c.drawOval(x - s * 0.45f, y - s, x + s * 0.45f, y + s, paint); line(-1f, 0f, 1f, 0f) }
            "mail" -> { box(1.3f, 0.85f); line(-1.3f, -0.85f, 0f, 0.2f); line(0f, 0.2f, 1.3f, -0.85f) }
            "recorder" -> { box(1.3f, 0.85f); c.drawCircle(x - s * 0.6f, y, s * 0.28f, paint); c.drawCircle(x + s * 0.6f, y, s * 0.28f, paint) }
            "contacts" -> { box(1.3f, 0.9f); c.drawCircle(x - s * 0.6f, y - s * 0.2f, s * 0.3f, paint); line(0.15f, -0.4f, 0.95f, -0.4f); line(0.15f, 0.1f, 0.95f, 0.1f) }
            "tasks" -> { box(0.85f, 1f); line(-0.45f, 0f, -0.1f, 0.45f); line(-0.1f, 0.45f, 0.5f, -0.45f) }
            "calendar" -> { box(1.2f, 0.95f); for (i in -1..1) { line(i * 0.6f, -0.95f, i * 0.6f, 0.95f); line(-1.2f, i * 0.48f, 1.2f, i * 0.48f) } }
            "viewer" -> { c.drawRect(x - s * 1.2f, y - s * 0.4f, x + s * 0.4f, y + s, paint); c.drawRect(x - s * 0.4f, y - s, x + s * 1.2f, y + s * 0.4f, paint) }
            "quick pad" -> { box(0.95f, 1f); for (i in -1..0) line(-0.5f, i * 0.45f, 0.5f, i * 0.45f); line(0f, 0.6f, 1.4f, -0.8f) }
            "access" -> { c.drawCircle(x + s * 0.4f, y - s * 0.4f, s * 0.5f, paint); line(0f, 0f, -0.9f, 0.9f); line(-0.6f, 0.6f, -0.25f, 0.95f) }
            else -> { box(1f, 1f); text(c, if (name == "excel") "X" else "W", x, y, s * 1.6f, ink, s * 1.6f) }
        }
    }

    companion object {
        private const val WIDE = 13.3f
        private const val SHIFT = 0x53
        private const val RSHIFT = 0x5C
        private const val CTRL = 0x72
        private const val ALT = 0x65
        private const val FN = 0x66
        private val WHITE = 0xFFF1F3F4.toInt()
        private val APPS = listOf("web", "mail", "recorder", "contacts", "tasks", "calendar", "viewer", "quick pad", "access", "excel", "word")
    }
}
