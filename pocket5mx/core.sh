#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes only the processor, for tests/core86: core.sh OUT
set -e
cd "$(dirname "$0")"
python3 makecore.py > "$1.S"
printf '.global _start\n_start: b core86_one\n' > "$1.first.S"
arm-none-eabi-gcc -march=armv4t -nostdlib -Wl,-Ttext=0x10000 -o "$1.elf" "$1.first.S" "$1.S"
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
