#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes what tests/pascal.cpp runs: build.sh OUT
set -e
cd "$(dirname "$0")"
F="-march=armv4t -mtune=arm7tdmi -fno-exceptions -fno-rtti -fno-threadsafe-statics -ffunction-sections -fdata-sections -std=c++20 -Wall -Wextra"
P=../../pocket5mx/pascal
arm-none-eabi-g++ $F -mthumb -mthumb-interwork -Os -c $P/compiler.cpp -o "$1.1.o" &
arm-none-eabi-g++ $F -marm -O2 -c $P/runtime.cpp -o "$1.2.o"
arm-none-eabi-g++ $F -marm -O2 -c machine.cpp -o "$1.3.o"
arm-none-eabi-g++ $F -marm -O2 -c $P/canvas.cpp -o "$1.4.o"
wait
arm-none-eabi-g++ $F -marm -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Ttext=0x10000 -Wl,--section-start=.start=0x8000 -o "$1.elf" start.S $P/entry.S "$1.1.o" "$1.2.o" "$1.3.o" "$1.4.o"
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
