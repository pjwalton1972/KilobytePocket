@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ The clock, while a Pascal program runs. If it's the program's own instructions that were interrupted, pascalBeat() is done
@ between two of them; if it's something of ours, that looks for itself soon enough. So a loop that never asks for anything can
@ still be stopped, and costs nothing for that.
        .text
        .arm
        .balign 4

@ void pascalBetween(uint32_t from, uint32_t to): where its instructions are, or 0 and 0 when it's over.
        .global pascalBetween
        .type   pascalBetween, %function
pascalBetween:
        ldr     r2, =from
        stmia   r2, {r0, r1}
        cmp     r1, #0
        ldrne   r1, =hook
        ldr     r2, =serialHook
        str     r1, [r2]
        bx      lr

@ From the end of start.S's handler, with r0 to r3, ip and where to go back to on the interrupts' own stack.
hook:   ldr     r0, =serialTick
        ldr     r0, [r0]
        cmp     r0, #0
        beq     serialDone
        ldr     r0, [sp, #20]
        ldr     r1, =from
        ldmia   r1, {r2, r3}
        cmp     r0, r2
        cmphs   r3, r0
        bls     serialDone
        str     r0, [r1, #8]
        adr     r0, beaten
        str     r0, [sp, #20]
        b       serialDone

@ On the program's own stack, with everything as the program had it.
beaten: stmfd   sp!, {r0}                       @ (where to go back to goes here)
        stmfd   sp!, {r0-r4, ip, lr}
        mrs     r0, cpsr
        stmfd   sp!, {r0}
        ldr     r1, =from
        ldr     r0, [r1, #8]
        str     r0, [sp, #32]
        ldr     r2, =pascalWhere
        str     r0, [r2]
        mov     r4, sp
        ldr     r1, =pascalOurs
        ldr     sp, [r1]
        ldr     ip, =pascalBeat
        mov     lr, pc
        bx      ip
        cmp     r0, #0
        ldrne   ip, =pascalStopped
        bxne    ip
        mov     sp, r4
        ldmfd   sp!, {r0}
        msr     cpsr_f, r0
        ldmfd   sp!, {r0-r4, ip, lr}
        ldmfd   sp!, {pc}
        .ltorg
        .bss
        .balign 4
from:   .space  12
