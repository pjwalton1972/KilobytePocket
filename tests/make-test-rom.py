#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Makes a stand-in for a Jornada 720's ROM, for testing without HP's: make-test-rom.py OUT
or for a Psion 5mx's: make-test-rom.py OUT psion
It draws stripes on the screen, and turns it one colour when the pen touches it."""
import struct, sys

# From 0x80, with the display's registers in the table (offset << 16 | value) at the end:
#   start: mov r0,#0x48000000
#    adr r1,table
#   1: ldr r2,[r1],#4
#    cmp r2,#0
#    beq 2f
#    mov r3,r2,lsr #16
#    strb r2,[r0,r3]
#    b 1b
#   2: mov r7,#0
#   paint: add r1,r0,#0x200000
#    mov r3,#0x12c00
#   3: movs r4,r7
#    moveq r4,r3,lsl #21
#    orreq r4,r4,r4,lsr #16
#    str r4,[r1],#4
#    subs r3,r3,#1
#    bne 3b
#    mov r5,#0x90000000
#    add r5,r5,#0x40000
#   4: ldr r6,[r5]
#    tst r6,#0x200
#    bne 4b
#    ldr r7,green
#    b paint
#   green: .word 0x05e005e0
#   table: .word 0x01FC0001, 0x00400005, 0x00470002, 0x00460080, 0
CODE = [
    0xE3A00312, 0xE28F1058, 0xE4912004, 0xE3520000, 0x0A000002, 0xE1A03822,
    0xE7C02003, 0xEAFFFFF9, 0xE3A07000, 0xE2801602, 0xE3A03B4B, 0xE1B04007,
    0x01A04A83, 0x01844824, 0xE4814004, 0xE2533001, 0x1AFFFFF9, 0xE3A05209,
    0xE2855701, 0xE5956000, 0xE3160C02, 0x1AFFFFFC, 0xE59F7000, 0xEAFFFFF0,
    0x05E005E0, 0x01FC0001, 0x00400005, 0x00470002, 0x00460080, 0x00000000]

# The 5mx's, from 0x90. The display's palette comes before its dots.
#   start: mov r0,#0x80000000
#    mov r1,#0xC0000000
#    str r1,[r0,#0x210]
#    mov r2,#1
#    str r2,[r0,#0x200]
#    mov r3,#0
#   1: mov r4,r3
#    cmp r3,#0
#    orreq r4,r4,#0x2000
#    strh r4,[r1],#2
#    add r3,r3,#1
#    cmp r3,#16
#    bne 1b
#    mov r7,#0
#   paint: mov r1,#0xC0000000
#    add r1,r1,#0x20
#    mov r3,#0x4B00
#   4: movs r5,r7
#    moveq r5,r3
#    orreq r5,r5,r5,lsl #16
#    str r5,[r1],#4
#    subs r3,r3,#1
#    bne 4b
#   5: ldr r6,[r0,#0x504]
#    tst r6,#0x80
#    beq 5b
#    ldr r7,dark
#    b paint
#   dark: .word 0xAAAAAAAA
PSION = [
    0xE3A00102, 0xE3A01103, 0xE5801210, 0xE3A02001, 0xE5802200, 0xE3A03000,
    0xE1A04003, 0xE3530000, 0x03844A02, 0xE0C140B2, 0xE2833001, 0xE3530010,
    0x1AFFFFF8, 0xE3A07000, 0xE3A01103, 0xE2811020, 0xE3A03C4B, 0xE1B05007,
    0x01A05003, 0x01855805, 0xE4815004, 0xE2533001, 0x1AFFFFF9, 0xE5906504,
    0xE3160080, 0x0AFFFFFC, 0xE59F7000, 0xEAFFFFF1, 0xAAAAAAAA]

if sys.argv[2:] == ["psion"]:
    rom = bytearray(16 << 20)
    struct.pack_into("<I", rom, 0, 0xEA000022)   # b 0x90
    struct.pack_into("<I", rom, 0x8C, 0x50000000)
    struct.pack_into(f"<{len(PSION)}I", rom, 0x90, *PSION)
else:
    rom = bytearray(32 << 20)
    struct.pack_into("<I", rom, 0, 0xEA00001E)   # b 0x80
    rom[0x40:0x44] = b"ECEC"
    struct.pack_into(f"<{len(CODE)}I", rom, 0x80, *CODE)
open(sys.argv[1], "wb").write(rom)
