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
        .bss
        .balign 16384
pages:  .space  16384
