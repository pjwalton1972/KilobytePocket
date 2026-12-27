@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ Going into a Pascal program and out of it again. It has a stack of its own, and most of what it asks for is done on ours.
        .text
        .arm
        .balign 4

@ int pascalEnter(uint32_t code, uint32_t data, uint32_t stack): 0 once it's come back, or 1 from pascalLeave().
        .global pascalEnter
        .type   pascalEnter, %function
pascalEnter:
        stmfd   sp!, {r4-r11, lr}
        ldr     r3, =pascalOurs
        ldr     ip, [r3]
        stmfd   sp!, {r1, r2, ip}         @ (an even number in all, as C likes it)
        str     sp, [r3]
        mov     r9, r1
        mov     sp, r2
        mov     r11, #0
        mov     lr, pc
        bx      r0
        ldr     r3, =pascalOurs
        ldr     sp, [r3]
        ldmfd   sp!, {r1, r2, ip}
        str     ip, [r3]
        mov     r0, #0
        ldmfd   sp!, {r4-r11, lr}
        bx      lr

@ void pascalLeave(uint32_t where): back to what called the first pascalEnter, whose pascalOurs that was.
        .global pascalLeave
        .type   pascalLeave, %function
pascalLeave:
        mov     sp, r0
        ldmfd   sp!, {r1, r2, ip}
        ldr     r3, =pascalOurs
        str     ip, [r3]
        mov     r0, #1
        ldmfd   sp!, {r4-r11, lr}
        bx      lr

@ What the program calls: x_NAME goes to p_NAME, on our stack, having noted where from. Two words that were on the stack go with it.
        .macro  far name
        .global x_\name
        .type   x_\name, %function
x_\name:
        stmfd   sp!, {r4, r5, r6, lr}
        ldr     ip, =p_\name
        b       across
        .endm
across:
        ldr     r5, =pascalWhere
        str     lr, [r5]
        str     r11, [r5, #4]
        mov     r4, sp
        ldr     r5, [r4, #16]
        ldr     r6, [r4, #20]
        ldr     lr, =pascalOurs
        ldr     sp, [lr]
        stmfd   sp!, {r5, r6}
        mov     lr, pc
        bx      ip
        mov     sp, r4
        ldmfd   sp!, {r4, r5, r6, lr}
        bx      lr
        far     checkIO
        far     realDivide
        far     realTrunc
        far     realRound
        far     writeString
        far     writeInt
        far     writeChar
        far     writeBool
        far     writeReal
        far     writeLine
        far     writeRecord
        far     readString
        far     readInt
        far     readChar
        far     readReal
        far     readLine
        far     readRecord
        far     getMem
        far     freeMem
        far     strReal
        far     valReal
        far     call
        far     line

@ stop(number, where): there's no coming back from this, so it only has to be on our stack.
        .global x_stop
        .type   x_stop, %function
x_stop: ldr     r2, =pascalWhere
        str     r1, [r2]
        ldr     r2, =pascalOurs
        ldr     sp, [r2]
        ldr     ip, =p_stop
        bx      ip
        .ltorg

@ void pascalOn(void (*f)(void*), void* what, void* stack): f(what), with that for a stack.
        .global pascalOn
        .type   pascalOn, %function
pascalOn:
        stmfd   sp!, {r4, lr}
        mov     r4, sp
        mov     sp, r2
        mov     r3, r0
        mov     r0, r1
        mov     lr, pc
        bx      r3
        mov     sp, r4
        ldmfd   sp!, {r4, lr}
        bx      lr

        .bss
        .balign 4
        .global pascalOurs, pascalWhere, pascalFrame
pascalOurs: .space 4
pascalWhere: .space 4
pascalFrame: .space 4
