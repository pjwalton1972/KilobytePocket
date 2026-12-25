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
import android.view.MotionEvent
import kotlin.math.min

/**
 * The 5mx's screen. Its touch panel goes on past the display to icons printed at the left and along
 * the bottom, which are a fixed part of how it works: they open the programs, the menu and so on.
 */
@SuppressLint("ViewConstructor")
class PsionScreen(context: Context) : LcdScreen(context, SHAPE, true, {}) {
    override val glass get() = RectF(LEFT / WIDE, TOP / HIGH, (LEFT + 640) / WIDE, (TOP + 240) / HIGH)

    /** x and y: where a pen would touch it, in the display's dots. */
    private class Icon(val name: String, val x: Float, val y: Float)
    private val programs = listOf("System", "Word", "Sheet", "Contacts", "Agenda", "Email", "Calc", "Jotter", "Extras")
        .zip(listOf(-15f, 54f, 130f, 207f, 284f, 361f, 438f, 515f, 595f)) { n, x -> Icon(n, x, 262f) }
    private val side = listOf("Menu", "Cut", "Infrared", "+", "-").zip(listOf(25f, 72f, 122f, 172f, 215f)) { n, y -> Icon(n, -25f, y) }
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val path = Path()
    private var held: Icon? = null

    init { setWillNotDraw(false) }

    private val dot get() = whole.width() / WIDE
    private fun px(x: Float) = whole.left + (x + LEFT) * dot
    private fun py(y: Float) = whole.top + (y + TOP) * dot

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val x = (e.x - whole.left) / dot - LEFT
        val y = (e.y - whole.top) / dot - TOP
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                held = if (y >= 238) programs.minByOrNull { kotlin.math.abs(it.x - x) } else if (x < 2) side.minByOrNull { kotlin.math.abs(it.y - y) } else null
                held?.let { Native.pen(it.x / 640, it.y / 240, true) }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { held?.let { Native.pen(it.x / 640, it.y / 240, false) }; held = null }
        }
        invalidate()
        return true
    }

    override fun onDraw(c: Canvas) {
        val u = dot
        paint.style = Paint.Style.FILL
        paint.color = CASE
        c.drawRect(whole, paint)
        // System is orange, as on the real one.
        paint.color = ORANGE
        c.drawRect(px(-LEFT), py(242f), px(20f), whole.bottom, paint)
        for (i in programs + side) if (i === held) {
            paint.color = 0x40000000
            if (i.y == 262f) c.drawRect(px(i.x - 37), py(242f), px(i.x + 37), whole.bottom, paint) else c.drawRect(whole.left, py(i.y - 22), px(-3f), py(i.y + 22), paint)
        }
        for (i in programs) {
            picture(c, i.name, px(i.x), py(254f), 9f * u)
            paint.style = Paint.Style.FILL
            paint.color = INK
            paint.typeface = FACE
            paint.textAlign = Paint.Align.CENTER
            paint.textSize = 11f * u
            c.drawText(i.name, px(i.x), py(275f), paint)
        }
        for (i in side) picture(c, i.name, px(i.x), py(i.y), 11f * u)
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = u
        paint.color = 0x50000000
        for (y in floatArrayOf(48f, 97f, 147f)) c.drawLine(whole.left + 4 * u, py(y), px(-5f), py(y), paint)
    }

    private fun picture(c: Canvas, name: String, x: Float, y: Float, s: Float) {
        fun line(vararg p: Float) { path.reset(); path.moveTo(x + s * p[0], y + s * p[1]); for (i in 2 until p.size step 2) path.lineTo(x + s * p[i], y + s * p[i + 1]); c.drawPath(path, paint) }
        fun box(l: Float, t: Float, r: Float, b: Float) = c.drawRect(x + s * l, y + s * t, x + s * r, y + s * b, paint)
        paint.color = INK
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = s * 0.15f
        when (name) {
            "System" -> { line(-0.5f, 0.9f, -0.7f, -0.4f); line(-0.1f, 0.5f, -0.15f, -0.9f); line(0.25f, 0.5f, 0.45f, -0.8f); line(0.55f, 0.8f, 1f, -0.3f); c.drawCircle(x + s * 0.05f, y + s * 0.75f, s * 0.25f, paint) }
            "Word" -> { box(-0.7f, -1f, 0.7f, 1f); for (i in -1..1) line(-0.4f, i * 0.5f, 0.4f, i * 0.5f) }
            "Sheet" -> { box(-1f, -0.9f, 1f, 0.9f); line(-1f, -0.3f, 1f, -0.3f); line(-1f, 0.3f, 1f, 0.3f); line(-0.35f, -0.9f, -0.35f, 0.9f); line(0.35f, -0.9f, 0.35f, 0.9f) }
            "Contacts" -> { box(-1.1f, -0.8f, 1.1f, 0.9f); c.drawCircle(x - s * 0.5f, y - s * 0.1f, s * 0.28f, paint); line(0.1f, -0.3f, 0.8f, -0.3f); line(0.1f, 0.2f, 0.8f, 0.2f) }
            "Agenda" -> { box(-1.2f, -0.8f, 1.2f, 0.8f); line(0f, -0.9f, 0f, 0.9f); line(-0.9f, -0.2f, -0.3f, -0.2f); line(0.3f, -0.2f, 0.9f, -0.2f); line(-0.9f, 0.3f, -0.3f, 0.3f); line(0.3f, 0.3f, 0.9f, 0.3f) }
            "Email" -> { box(-1.1f, -0.7f, 1.1f, 0.8f); line(-1.1f, -0.7f, 0f, 0.25f, 1.1f, -0.7f) }
            "Calc" -> { box(-0.7f, -1f, 0.7f, 1f); box(-0.4f, -0.7f, 0.4f, -0.3f); for (i in 0..1) { line(-0.4f, 0.15f + i * 0.4f, -0.2f, 0.15f + i * 0.4f); line(0.2f, 0.15f + i * 0.4f, 0.4f, 0.15f + i * 0.4f) } }
            "Jotter" -> { box(-0.8f, -0.7f, 0.8f, 1f); for (i in -1..1) line(i * 0.5f, -1f, i * 0.5f, -0.5f); line(-0.4f, 0.1f, 0.4f, 0.1f); line(-0.4f, 0.55f, 0.2f, 0.55f) }
            "Extras" -> { box(-1f, -0.6f, -0.4f, 1f); box(-0.3f, -0.9f, 0.3f, 1f); line(0.5f, -0.6f, 1f, -0.7f, 1.2f, 0.95f, 0.7f, 1f, 0.5f, -0.6f) }
            "Menu" -> { box(-0.8f, -1.1f, 0.8f, -0.6f); box(-0.6f, -0.6f, 0.6f, 1.1f); for (i in 0..2) line(-0.3f, -0.15f + i * 0.45f, 0.3f, -0.15f + i * 0.45f) }
            "Cut" -> { line(-0.7f, -1f, 0.35f, 0.5f); line(0.7f, -1f, -0.35f, 0.5f); c.drawCircle(x - s * 0.5f, y + s * 0.75f, s * 0.3f, paint); c.drawCircle(x + s * 0.5f, y + s * 0.75f, s * 0.3f, paint) }
            "Infrared" -> { box(-0.8f, 0.2f, 0.8f, 1f); for (i in 1..3) c.drawArc(RectF(x - s * 0.35f * i, y - s * (0.1f + 0.33f * i), x + s * 0.35f * i, y + s * (0.1f + 0.33f * i)), 215f, 110f, false, paint) }
            else -> { c.drawCircle(x - s * 0.15f, y - s * 0.15f, s * 0.7f, paint); line(0.35f, 0.35f, 1f, 1f); line(-0.5f, -0.15f, 0.2f, -0.15f); if (name == "+") line(-0.15f, -0.5f, -0.15f, 0.2f) }
        }
    }

    companion object {
        private const val LEFT = 46f
        private const val TOP = 2f
        private const val WIDE = LEFT + 640f + 2f
        private const val HIGH = TOP + 240f + 40f
        const val SHAPE = WIDE / HIGH
        private val CASE = 0xFFDEDCCF.toInt()
        private val INK = 0xFF1E211F.toInt()
        private val ORANGE = 0xFFE86A2C.toInt()
        private val FACE = Typeface.create("sans-serif-condensed", Typeface.BOLD)
    }
}
