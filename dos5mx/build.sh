#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes DOS for the Psion Series 5mx: build.sh OUT. Needs arm-none-eabi-g++ with newlib and libstdc++.
set -e
cd "$(dirname "$0")"
python3 makecore.py > "$1.core.S"
F="-march=armv4t -mtune=arm7tdmi -marm -O2 -DI8088_FLAT -fno-exceptions -fno-rtti -fno-threadsafe-statics -ffunction-sections -fdata-sections -std=c++20 -Wall -Wextra"
arm-none-eabi-g++ $F -nostartfiles -T link.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments -o "$1.elf" \
    start.S "$1.core.S" hardware.cpp main.cpp ../core/i8088.cpp ../core/lx200.cpp ../core/lx200_bios.cpp ../core/lx200_graphics.cpp
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
arm-none-eabi-size "$1.elf"
# What goes on the card: DOS5MX.EXE and .LDD, and a card with FreeDOS and those on it.
python3 makeepoc.py "$1" "$1.files"
g++ -O2 -std=c++20 -o "$1.makecard" makecard.cpp ../core/pcdisk.cpp
"$1.makecard" ../assets/freedos.img "$1.files/DOS5MX.EXE" "$1.files/DOS5MX.LDD" 30 "$1.files/DOS5MX card.img"
