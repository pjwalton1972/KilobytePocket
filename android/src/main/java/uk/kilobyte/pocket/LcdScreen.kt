// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.RectF
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.ViewGroup
import kotlin.math.min

/** The LCD, kept to its shape. Drag to move about when it's zoomed; if it's a touchscreen, a finger is the pen. */
@SuppressLint("ViewConstructor", "ClickableViewAccessibility")
open class LcdScreen(context: Context, private val shape: Float, private val touch: Boolean, private val tapped: () -> Unit) : ViewGroup(context), SurfaceHolder.Callback {
    protected val surface = SurfaceView(context)
    /** Where it all is, with anything printed round the display, and which part of that is the display. */
    protected val whole = RectF()
    protected open val glass = RectF(0f, 0f, 1f, 1f)
    private var lastX = 0f
    private var lastY = 0f
    private var moved = false

    init {
        surface.holder.addCallback(this)
        surface.isFocusable = false
        addView(surface)
        surface.setOnTouchListener { v, e ->
            if (touch) {
                val down = e.actionMasked != MotionEvent.ACTION_UP && e.actionMasked != MotionEvent.ACTION_CANCEL
                Native.pen(e.x / v.width, e.y / v.height, down)
                return@setOnTouchListener true
            }
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> { lastX = e.x; lastY = e.y; moved = false }
                MotionEvent.ACTION_MOVE -> {
                    if (!moved && kotlin.math.hypot(e.x - lastX, e.y - lastY) < 12 * resources.displayMetrics.density) return@setOnTouchListener true
                    if (moved) Native.pan((lastX - e.x) / v.width, (lastY - e.y) / v.height)
                    moved = true
                    lastX = e.x; lastY = e.y
                }
                MotionEvent.ACTION_UP -> if (!moved) tapped()
            }
            true
        }
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) =
        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), MeasureSpec.getSize(heightMeasureSpec))

    override fun onLayout(changed: Boolean, l: Int, t: Int, r: Int, b: Int) {
        val w = r - l
        val h = b - t
        if (w <= 0 || h <= 0) return
        val aw = min(w.toFloat(), h * shape)
        val ah = aw / shape
        whole.set((w - aw) / 2, (h - ah) / 2, (w + aw) / 2, (h + ah) / 2)
        val x = (whole.left + aw * glass.left).toInt()
        val y = (whole.top + ah * glass.top).toInt()
        val pw = (aw * glass.width()).toInt()
        val ph = (ah * glass.height()).toInt()
        surface.measure(MeasureSpec.makeMeasureSpec(pw, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(ph, MeasureSpec.EXACTLY))
        surface.layout(x, y, x + pw, y + ph)
        Native.setSize(pw, ph)
    }

    override fun surfaceCreated(holder: SurfaceHolder) = Native.setSurface(holder.surface)
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}
    override fun surfaceDestroyed(holder: SurfaceHolder) = Native.setSurface(null)
}
