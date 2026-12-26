@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ BASIC runs as a program does on RISC OS, in user mode. Whenever it asks for something, the clock ticks or it does something it
@ can't, it's stopped here with its registers put away, and basicStopped() in bbc.cpp sees to it.
        .text
        .arm
        .balign 4

@ void basicRun(): starts it from basicRegisters, and comes back when it's over. Interrupts are masked again by then.
        .global basicRun
        .type   basicRun, %function
        .type   basicPages, %function
        .type   basicFlush, %function
        .type   basicCall, %function
        .type   basicTick, %function
        .type   basicAbort, %function
        .type   basicWild, %function
        .type   basicStrange, %function
basicRun:
        stmfd   sp!, {r4-r11, lr}
        ldr     r0, =base
        str     sp, [r0]
        ldr     r1, =small
        msr     cpsr_c, #0xD7
        mov     sp, r1
        msr     cpsr_c, #0xDB
        mov     sp, r1
        msr     cpsr_c, #0xD3
        b       back

@ What the vectors go to while it runs.
        .global basicCall, basicTick, basicAbort, basicWild, basicStrange
basicCall:
        stmfd   sp!, {r0, lr}
        ldr     r0, =basicRegisters + 4
        stmia   r0, {r1-r14}^
        mov     r0, r0
        sub     r0, r0, #4
        ldmfd   sp!, {r1, r2}
        str     r1, [r0]
        str     r2, [r0, #60]
        mrs     r1, spsr
        str     r1, [r0, #64]
        mov     r0, #0
        b       ask

basicTick:
        sub     lr, lr, #4
        stmfd   sp!, {r0, r1, r2, lr}
        mov     r2, #1
        b       put
basicAbort:
        sub     lr, lr, #8
        stmfd   sp!, {r0, r1, r2, lr}
        mov     r2, #2
        b       put
basicWild:
        sub     lr, lr, #4
        stmfd   sp!, {r0, r1, r2, lr}
        mov     r2, #3
        b       put
basicStrange:
        sub     lr, lr, #4
        stmfd   sp!, {r0, r1, r2, lr}
        mov     r2, #4
@ In that one's own mode. If it was us that did it, for BASIC, then its registers are away already.
put:    mrs     r1, spsr
        and     r0, r1, #0x1F
        cmp     r0, #0x10
        addne   sp, sp, #16
        bne     1f
        ldr     r0, =basicRegisters
        str     r1, [r0, #64]
        add     r0, r0, #12
        stmia   r0, {r3-r14}^
        mov     r0, r0
        ldr     r1, [sp, #0]
        str     r1, [r0, #-12]
        ldr     r1, [sp, #4]
        str     r1, [r0, #-8]
        ldr     r1, [sp, #8]
        str     r1, [r0, #-4]
        ldr     r1, [sp, #12]
        str     r1, [r0, #48]
        add     sp, sp, #16
1:      mov     r0, r2
        msr     cpsr_c, #0xD3
        ldr     r1, =base
        ldr     sp, [r1]

ask:    bl      basicStopped
        cmp     r0, #0
        bne     over
back:   ldr     r0, =basicRegisters
        ldr     r1, [r0, #64]
        msr     spsr_cxsf, r1
        ldr     lr, [r0, #60]
        ldmia   r0, {r0-r14}^
        mov     r0, r0
        movs    pc, lr

over:   ldr     r0, =base
        ldr     sp, [r0]
        ldmfd   sp!, {r4-r11, lr}
        bx      lr

@ uint32_t basicPages(): where the MMU's table is. void basicFlush(): it's been changed.
        .global basicPages, basicFlush
basicPages:
        mrc     p15, 0, r0, c2, c0, 0
        bx      lr
basicFlush:
        mov     r0, #0x80000000                 @ anything that's still to be written goes before this can be read
        ldr     r0, [r0, #0x100]
        mov     r1, #0
        mcr     p15, 0, r1, c7, c7, 0
        mcr     p15, 0, r1, c8, c7, 0
        mov     r0, r0
        mov     r0, r0
        bx      lr
        .ltorg

        .bss
        .balign 4
base:   .space  4
        .global basicRegisters
basicRegisters: .space 68
        .space  128
small:
