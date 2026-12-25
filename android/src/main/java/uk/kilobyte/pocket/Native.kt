// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.view.Surface

/** The emulator core (native.cpp). */
object Native {
    init { System.loadLibrary("pocket") }

    external fun openInternal(path: String, freedos: ByteArray): Boolean
    /** "" if it worked, or what went wrong. */
    external fun makeCard(names: Array<String>, files: Array<String>, out: String): String
    /** The drive it's in, 'A' or 'D', or 0 if it's no good. D: needs a restart. */
    external fun insertCard(path: String): Int
    external fun eject()
    external fun reset()
    external fun save(): Boolean
    external fun key(code: Int, down: Boolean)
    external fun type(c: Int)
    external fun setSpeed(times: Int)
    external fun setShades(shades: IntArray)
    external fun setRunning(on: Boolean)
    external fun setSurface(surface: Surface?)
    external fun setSize(width: Int, height: Int)
    external fun setZoom(zoom: Int)
    external fun pan(dx: Float, dy: Float)
}
