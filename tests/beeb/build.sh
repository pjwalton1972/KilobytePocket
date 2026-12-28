#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes only the BBC Micro's processor, for tests/core6502: build.sh OUT
set -e
cd "$(dirname "$0")"
python3 ../../pocket5mx/beeb/make6502.py > "$1.S"
cat > "$1.first.S" <<'S'
        .arm
        .global _start, beebRead, beebWrite
_start: b       beebRun
        .word   beebTable
beebRead:                               @ something that says it was asked, and what for
        ldr     r2, =0x4000
        str     r1, [r2]
        eor     r0, r1, #0x5A
        and     r0, r0, #255
        mov     r1, #99                 @ and spoils whatever it may
        mov     r2, #99
        mov     r3, #99
        mov     r12, #99
        cmp     r1, r2
        bx      lr
beebWrite:
        ldr     r3, =0x4000
        str     r1, [r3]
        str     r2, [r3, #4]
        mov     r12, #99
        cmp     r12, #98
        bx      lr
        .ltorg
S
arm-none-eabi-gcc -march=armv4t -nostdlib -Wl,-Ttext=0x10000 -o "$1.elf" "$1.first.S" "$1.S"
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
