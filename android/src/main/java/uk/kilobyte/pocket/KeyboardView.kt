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
    val corner: String = "",            // the small legend: on the Jornada, the number pad's
    val alt: String = "",               // and what Alt does there
) {
    val rect = RectF()                  // the key itself
    val area = RectF()                  // where a touch counts
}

/**
 * An on-screen keyboard. Shift, Ctrl, Alt and Fn can be held, or tapped to apply to the next key.
 */
abstract class KeyboardView(context: Context) : View(context) {
    var haptics = true
    protected val keys = mutableListOf<Key>()
    protected val touches = HashMap<Int, Key>()     // finger to key
    protected val latched = HashSet<Key>()          // a tapped modifier, waiting for its key
    private val handler = Handler(Looper.getMainLooper())
    private val sent = HashMap<Key, Int>()          // key to the code it's holding down
    private val usedWhileHeld = HashSet<Key>()
    private var repeating: Key? = null

    protected val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    protected val path = Path()
    protected abstract val face: Typeface
    protected abstract val body: Int
    /** Whether we repeat a held key, or the computer does it. */
    protected abstract val repeats: Boolean

    protected abstract fun modifier(k: Key): Boolean
    protected abstract fun send(code: Int, down: Boolean)
    protected abstract fun drawKey(c: Canvas, k: Key)
    /** An ordinary key goes down: it should call hold() if it's one that can be held. */
    protected abstract fun pressed(k: Key)

    protected fun active(code: Int) = keys.any { it.code == code && modifier(it) && (it in latched || touches.containsValue(it)) }

    override fun onDraw(canvas: Canvas) {
        canvas.drawColor(body)
        for (k in keys) drawKey(canvas, k)
    }

    protected fun text(c: Canvas, s: String, x: Float, y: Float, size: Float, colour: Int, room: Float) {
        paint.typeface = face
        paint.textSize = size
        paint.color = colour
        paint.style = Paint.Style.FILL
        paint.textAlign = Paint.Align.CENTER
        val w = paint.measureText(s)
        if (w > room) paint.textSize = size * room / w
        c.drawText(s, x, y - (paint.ascent() + paint.descent()) / 2, paint)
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
            send(k.code, true)
            return
        }
        for (m in touches.values) if (modifier(m)) usedWhileHeld += m
        pressed(k)
    }

    protected fun hold(k: Key, code: Int) {
        send(code, true)
        sent[k] = code
        if (!repeats) return
        handler.removeCallbacks(again)
        repeating = k
        handler.postDelayed(again, 500)
    }

    private val again = object : Runnable {
        override fun run() {
            val code = sent[repeating ?: return] ?: return
            send(code, true)
            handler.postDelayed(this, 80)
        }
    }

    private fun release(k: Key) {
        if (modifier(k)) {
            if (usedWhileHeld.remove(k)) send(k.code, false)
            else latched += k               // tapped on its own: wait for the next key
            return
        }
        if (repeating == k) { handler.removeCallbacks(again); repeating = null }
        sent.remove(k)?.let { send(it, false) }
        for (m in latched) send(m.code, false)
        latched.clear()
    }

    fun releaseAll() {
        handler.removeCallbacks(again)
        repeating = null
        for (c in sent.values) send(c, false)
        for (m in latched + touches.values.filter { modifier(it) }) send(m.code, false)
        sent.clear(); latched.clear(); touches.clear(); usedWhileHeld.clear()
        invalidate()
    }
}
