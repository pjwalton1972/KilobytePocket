@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ POCKET.EXE: the part you tap on the Psion's screen. It asks EPOC to load POCKET.LDD, which never comes
@ back if all's well. makeepoc.py makes the file; the table at the end is the calls it uses, by number.
        .text
        .arm
        .global _start
_start: stmfd   sp!, {r4, lr}
        adr     r0, card
        ldr     r12, load
        mov     lr, pc
        bx      r12
        cmp     r0, #0
        beq     refused                         @ it loaded, but came back
        adr     r0, inside
        ldr     r12, load
        mov     lr, pc
        bx      r12
        cmp     r0, #0
        beq     refused
        adr     r0, anywhere
        ldr     r12, load
        mov     lr, pc
        bx      r12
        cmp     r0, #0
        adrne   r0, missing
refused:
        adreq   r0, wrong
        ldr     r12, print
        mov     lr, pc
        bx      r12
        mov     r0, #0
        ldmfd   sp!, {r4, lr}
        bx      lr
        @ EPOC's strings: a length, then that many characters.
        .macro  string text
        .balign 4
        .word   9f - 8f
8:      .ascii  "\text"
9:      .balign 4
        .endm
card:   string  "D:\\POCKET.LDD"
inside: string  "C:\\POCKET.LDD"
anywhere: string "POCKET.LDD"
missing: string "Can't load POCKET.LDD: put it on the card with POCKET.EXE"
wrong:  string  "This isn't a Series 5mx, so this can't start"
        .global imports
imports:
print:  .word   494                             @ User::InfoPrint
load:   .word   585                             @ User::LoadLogicalDevice
