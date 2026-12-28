// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The BBC's own ROMs: see roms/WHOSE THESE ARE.txt. The processor needs each at a multiple of 256.
    .section .data.beebroms, "aw"            /* the first is changed a little: see machine.cpp */
    .global beebOs, beebBasic, beebDfs, beebLetters
    .balign 256
beebOs:      .incbin "roms/os12.rom"
beebBasic:   .incbin "roms/basic2.rom"
beebDfs:     .incbin "roms/dfs226.rom"
beebLetters: .incbin "roms/teletext.rom"
#ifdef __linux__
    .section .note.GNU-stack, "", %progbits
#endif
