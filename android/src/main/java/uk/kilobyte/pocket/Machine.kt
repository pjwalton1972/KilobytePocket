// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket

/** The computers. [kind] is the native side's number for those that need their own ROM, or 0. */
enum class Machine(val label: String, val short: String, val about: String, val shape: Float, val kind: Int = 0,
                   val rom: String = "", val clock: String = "", val cardIs: String = "", val onKey: Int = 0, val cleared: String = "") {
    LX200("HP 200LX", "200LX", "1994. A pocket DOS PC, with FreeDOS", 2.69f),
    JORNADA("HP Jornada 720", "Jornada", "2000. Windows CE, in colour with a touchscreen. Needs its ROM", 640f / 240, 1,
        "This is HP's and Microsoft's own software, so it isn't included. You need the 32 MB ROM from a Jornada 720, as a .bin or in a zip. If there's a 256-byte settings file (EEPROM) with it, that's used too.",
        "206 MHz", "Windows calls it Storage Card", 0x7F, "Windows sets itself up again"),
    PSION5MX("Psion Series 5mx", "5mx", "1999. EPOC, with a touchscreen. Needs its ROM", PsionScreen.SHAPE, 2,
        "This is Psion's own software, so it isn't included. You need the ROM from a Series 5mx, 10 or 16 MB, as a .bin or in a zip. The Ericsson MC218's works too.",
        "36 MHz", "It's drive D", 0x26, "it starts as if it were new"),
    POCKET5MX("Pocket for the 5mx", "5mx", "Our own system for a Series 5mx: notes, a diary, contacts, a calculator, a word processor, a spreadsheet, the web, SSH and DOS. Needs no ROM", PsionScreen.SHAPE, 3,
        "", "36 MHz", "What you save, and DOS, are on it", 0x26);

    val whole get() = kind != 0
    /** A Series 5mx, whatever's running on it. */
    val psion get() = this == PSION5MX || this == POCKET5MX
}
