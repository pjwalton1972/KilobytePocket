// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import kotlin.math.min

/** The 5mx's keyboard, laid out from the real one (with British legends). The small key beside Q opens our menu. */
@SuppressLint("ViewConstructor")
class PsionKeyboard(context: Context, private val special: (Special, String) -> Unit) : KeyboardView(context) {
    override val face: Typeface = Typeface.create("sans-serif", Typeface.NORMAL)
    override val body = 0xFF17191B.toInt()
    override val repeats = false

    init {
        var x = 0f
        var row = 0
        fun k(label: String, code: Int, width: Float = 1f, shifted: Char = 0.toChar(), fn: String = "", special: Special = Special.NONE) {
            keys += Key(label, code, x, row, width, shifted, fnLabel = fn, special = special)
            x += width
        }
        // Keys are wired in eight columns; a code is column << 4 | bit.
        k("Esc", 0x26, fn = "Off")
        val digits = intArrayOf(0x05, 0x04, 0x03, 0x02, 0x01, 0x00, 0x15, 0x14, 0x13, 0x12)
        for (i in 0..9) k("1234567890".substring(i, i + 1), digits[i], 1f, "!\"\u00A3\$%^&*()"[i], "_#\\@<>[]{}".substring(i, i + 1))
        k("Del", 0x11)

        row = 1; x = 0f
        k("\u2630", 0, 0.5f, special = Special.ON)
        val top = intArrayOf(0x25, 0x24, 0x23, 0x22, 0x21, 0x20, 0x35, 0x34, 0x33, 0x32)
        for (i in 0..9) k("QWERTYUIOP".substring(i, i + 1), top[i], 1.04f, fn = mapOf(2 to "\u20AC", 7 to "+", 8 to "\u2212", 9 to "=")[i] ?: "")
        k("Enter", 0x30, WIDE - x)

        row = 2; x = 0f
        k("Tab", 0x45, 0.75f, fn = "Caps")
        val middle = intArrayOf(0x44, 0x43, 0x42, 0x41, 0x40, 0x55, 0x54, 0x53, 0x31)
        for (i in 0..8) k("ASDFGHJKL".substring(i, i + 1), middle[i], 1.015f, fn = if (i == 8) ";" else "")
        k("'", 0x10, 1.015f, '~', ":")

        row = 3; x = 0f
        k("\u21E7", LSHIFT, 1.09f)
        val low = intArrayOf(0x65, 0x64, 0x63, 0x62, 0x61, 0x60, 0x52)
        for (i in 0..6) k("ZXCVBNM".substring(i, i + 1), low[i], 1.09f, fn = if (i == 6) "\u25D0\u2212" else "")
        k(".", 0x51, 1.09f, '?', "\u25D0+")
        k("\u25B3", 0x73, 1.09f, fn = "PgUp")
        k("\u21E7", RSHIFT, WIDE - x)

        row = 4; x = 0f
        k("Ctrl", CTRL, 1.09f)
        k("Fn", FN, 1.09f)
        k("Menu", 0x36, 1.09f)
        k("", 0x74, 4.37f, fn = "Backlight")
        k(",", 0x72, 1.09f, '/', "Help")
        k("\u25C1", 0x71, 1.09f, fn = "Home")
        k("\u25BD", 0x50, 1.09f, fn = "PgDn")
        k("\u25B7", 0x70, WIDE - x, fn = "End")
    }

    override fun modifier(k: Key) = k.code == LSHIFT || k.code == RSHIFT || k.code == CTRL || k.code == FN
    override fun send(code: Int, down: Boolean) = Native.ownKey(code, down)
    override fun pressed(k: Key) { if (k.special == Special.ON) special(k.special, k.label) else hold(k, k.code) }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        val u = (w - paddingLeft - paddingRight) / (WIDE + 0.3f)
        val v = min((h - paddingTop - paddingBottom) / 5.2f, u * 1.7f)
        val x0 = paddingLeft + u * 0.15f
        val y0 = paddingTop + (h - paddingTop - paddingBottom - v * 5) / 2
        for (k in keys) {
            val l = x0 + k.col * u
            val t = y0 + k.row * v
            val high = v * if (k.label == "Enter") 2f else 1f
            k.area.set(l, t, l + k.width * u, t + high)
            k.rect.set(l + u * 0.03f, t + v * 0.03f, l + k.width * u - u * 0.03f, t + high - v * 0.03f)
        }
    }

    override fun drawKey(c: Canvas, k: Key) {
        val r = k.rect
        val down = touches.containsValue(k) || k in latched
        val w = r.width()
        val h = min(r.height(), w * 1.6f)
        val small = min(h * 0.17f, w * 0.24f)
        if (k.special == Special.ON) { text(c, k.label, r.centerX(), r.centerY(), min(w, h) * 0.7f, ORANGE, w * 0.9f); return }
        // Each has sloping sides, with what Fn does on the front one.
        val round = min(w, h) * 0.08f
        paint.style = Paint.Style.FILL
        paint.color = if (down) 0xFF8B9298.toInt() else 0xFF34383B.toInt()
        c.drawRoundRect(r, round, round, paint)
        val front = r.bottom - h * 0.24f
        paint.color = if (down) 0xFFE8ECEE.toInt() else 0xFF1F2224.toInt()
        c.drawRoundRect(r.left + w * 0.07f, r.top + h * 0.03f, r.right - w * 0.07f, front, round * 1.6f, round * 1.6f, paint)
        val ink = if (down) 0xFF15181A.toInt() else 0xFFDADDD6.toInt()
        val s = min(h * 0.42f, w * 0.55f)
        val y = (r.top + front) / 2
        when {
            k.shifted != 0.toChar() -> {
                text(c, k.shifted.toString(), r.centerX(), r.top + (front - r.top) * 0.27f, s * 0.68f, ink, w * 0.6f)
                text(c, k.label, r.centerX(), r.top + (front - r.top) * 0.72f, s * 0.78f, ink, w * 0.6f)
            }
            k.label.length > 1 -> text(c, k.label, r.centerX(), y, s * 0.66f, ink, w * 0.78f)
            else -> text(c, k.label, r.centerX(), y, s, ink, w * 0.7f)
        }
        if (k.fnLabel.isNotEmpty()) text(c, k.fnLabel, r.centerX(), r.bottom - h * 0.12f, if (k.fnLabel.length > 2) small else small * 1.25f, if (down) 0xFF000000.toInt() else 0xFFB9C4B4.toInt(), w * 0.86f)
    }

    companion object {
        private const val WIDE = 12f
        private const val LSHIFT = 0x76
        private const val RSHIFT = 0x66
        private const val CTRL = 0x46
        private const val FN = 0x56
        private val ORANGE = 0xFFE86A2C.toInt()
    }
}
