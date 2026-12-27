@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ Begun with the MMU off, at the address it's linked for. It needs nothing from EPOC.
        .section .start, "ax"
        .arm
        .global _start
_start: b       begin
        .ascii  "KBPOCKET"
        .word   0                               @ build.sh puts the rest's checksum here, to tell one from another
begin:  msr     cpsr_c, #0xD3                   @ supervisor, with interrupts masked: we look for them ourselves
        ldr     sp, =__stack
        ldr     r0, =__bss_start
        ldr     r1, =__bss_end
        mov     r2, #0
1:      cmp     r0, r1
        strlo   r2, [r0], #4
        blo     1b
        @ Interrupts are looked for at 0, where the ROM is: some memory of ours goes there instead.
        mov     r0, #0xC0000000
        adr     r1, vectors
        mov     r2, #16
4:      ldr     r3, [r1], #4
        str     r3, [r0], #4
        subs    r2, r2, #1
        bne     4b
        @ Everything is where it really is, a megabyte at a time; only memory is cached.
        ldr     r0, =pages
        mov     r1, #0
2:      mov     r2, r1, lsl #20
        orr     r2, r2, #0xC00                  @ anyone may read and write
        orr     r2, r2, #0x012
        mov     r3, r1, lsr #8
        cmp     r3, #0xC
        orreq   r2, r2, #0x00C
        str     r2, [r0, r1, lsl #2]
        add     r1, r1, #1
        cmp     r1, #4096
        bne     2b
        ldr     r2, =0xC0000C12
        str     r2, [r0]
        msr     cpsr_c, #0xD2                   @ the stack for interrupts, which are only let in while the serial port's on
        ldr     sp, =irqstack
        msr     cpsr_c, #0xD3
        mcr     p15, 0, r0, c2, c0, 0
        mov     r1, #1
        mcr     p15, 0, r1, c3, c0, 0
        mcr     p15, 0, r1, c7, c7, 0
        mcr     p15, 0, r1, c8, c7, 0
        mov     r1, #0x7D                       @ MMU, cache and write buffer on
        mcr     p15, 0, r1, c1, c0, 0
        mov     r0, r0
        mov     r0, r0
        bl      __libc_init_array
        bl      main
3:      b       3b
        .ltorg

@ void standby(): stops everything until a key or an interrupt that's allowed. As EPOC does it, the memory
@ is told to look after itself first (DRAMCFG's low bits), after which it mustn't be used; so this has to be in
@ the cache before it starts, and it uses no stack.
        .global standby
        .balign 16
standby:
        adr     r0, standby
        adr     r1, awake
1:      ldr     r2, [r0], #16
        cmp     r0, r1
        bls     1b
        mov     r0, #0x80000000
        ldr     r3, [r0, #0x100]
        bic     r1, r3, #0x7F
        str     r1, [r0, #0x100]
        mov     r1, #8                          @ 50 microseconds, by timer 1
        str     r1, [r0, #0xC08]
        mov     r1, #25
        str     r1, [r0, #0xC00]
        mov     r1, #0x88
        str     r1, [r0, #0xC08]
2:      ldr     r1, [r0, #0xC04]
        movs    r1, r1, lsl #16
        bgt     2b
        mov     r1, #0
        str     r1, [r0, #0xC08]
        str     r1, [r0, #0x40C]
        mov     r1, r1
        mov     r1, r1
        mov     r1, r1
        str     r3, [r0, #0x100]
awake:  bx      lr

vectors:
        .rept   8
        ldr     pc, [pc, #24]
        .endr
        .word   3b, 3b, 3b, 3b, 3b, 3b, serial, 3b

@ What the serial port has received goes into a ring of 64 KB, before the port's own 16 bytes fill up.
serial: sub     lr, lr, #4
        stmfd   sp!, {r0-r3, ip, lr}
        mov     r0, #0x80000000
        ldr     r1, [r0, #0x500]
        tst     r1, #0x800                      @ the tick that hw::tick() is for
        movne   r2, #0
        strne   r2, [r0, #0x418]
        ldrne   r3, =serialTick
        movne   r2, #1
        strne   r2, [r3]
        ldr     r3, =serialIn
        ldr     r2, [r3]
        ldr     r1, =serialRing
1:      ldr     ip, [r0, #0x710]
        tst     ip, #0x10
        bne     2f
        ldr     ip, [r0, #0x700]
        strb    ip, [r1, r2]
        add     r2, r2, #1
        bic     r2, r2, #0x10000
        b       1b
2:      str     r2, [r3]
        ldr     r1, =serialHook                 @ see pascal/tick.S
        ldr     r1, [r1]
        cmp     r1, #0
        bxne    r1
        .global serialDone
serialDone:
        ldmfd   sp!, {r0-r3, ip, pc}^
        .ltorg
        .bss
        .balign 4
        .global serialHook
serialHook: .space 4
        .balign 16384
pages:  .space  16384
        .space  256
irqstack:
