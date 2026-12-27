        .section .start, "ax"
        .arm
        .global _start
_start: ldr     sp, =0x700000
        bl      __libc_init_array
        bl      main
1:      b       1b
