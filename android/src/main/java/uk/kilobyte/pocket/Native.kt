// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

import android.view.Surface

/** The emulator core (native.cpp). */
object Native {
    init { System.loadLibrary("pocket") }

    external fun openInternal(path: String, freedos: ByteArray): Boolean
    /** "" if it worked, or what went wrong. */
    external fun makeCard(names: Array<String>, files: Array<String>, out: String, flash: Boolean): String
    /** The drive it's in, 'A' or 'D' ('S' if it's the only slot), or 0 if it's no good. D: needs a restart. */
    external fun insertCard(path: String): Int
    external fun eject()
    /** Puts the files on the card in [dir] as 0, 1, 2 and so on, and returns their names in hex. */
    external fun cardFiles(dir: String): Array<String>?
    external fun reset()
    /** False if that isn't its ROM. It carries on from what's in [state], and saves to it. */
    external fun openWhole(kind: Int, rom: String, settings: String, state: String): Boolean
    external fun makePocketCard(freedos: ByteArray, out: String): Boolean
    /** Puts a folder on a card file, unless it has one called that. */
    external fun bringFolder(card: String, folder: String, names: Array<String>, files: Array<ByteArray>): Boolean
    /** Its reset button, or its memory cleared as well. */
    external fun restartWhole(clear: Boolean)
    /** One of the computer's own key codes. [key] takes a PC's, whichever computer it is. */
    external fun ownKey(code: Int, down: Boolean)
    external fun asleep(): Boolean
    /** Whether there's a WiFi modem in the 5mx's serial port. */
    external fun setModem(on: Boolean)
    /** The pen, as a fraction of the screen; on the 5mx it can go off the left and the bottom. */
    external fun pen(x: Float, y: Float, down: Boolean)
    /** The fastest it may go, in percent. */
    external fun setPace(percent: Int)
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
