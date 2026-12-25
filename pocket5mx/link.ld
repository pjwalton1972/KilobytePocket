/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In the first 8 MB of memory, which every 5mx has in one piece. */
ENTRY(_start)
MEMORY { ram : ORIGIN = 0xC0020000, LENGTH = 7M }
SECTIONS {
    .text : { *(.start) *(.text*) *(.rodata*) *(.glue*) *(.v4_bx) KEEP(*(.init)) KEEP(*(.fini)) } > ram
    .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) *(.ARM.extab*) __exidx_end = .; } > ram
    .init_array : { __preinit_array_start = .; KEEP(*(.preinit_array*)) __preinit_array_end = .;
                    __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; } > ram
    .data : { *(.data*) . = ALIGN(4); } > ram
    .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; end = .; } > ram
    .heap (NOLOAD) : { . += 0x380000; __heap_end = .; . += 0x8000; . = ALIGN(8); __stack = .; } > ram
}
