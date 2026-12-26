#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes Kilobyte Pocket's own system for the Psion Series 5mx (a home screen, notes and DOS): build.sh OUT. Needs arm-none-eabi-g++ with newlib and libstdc++.
set -e
cd "$(dirname "$0")"
python3 makecore.py > "$1.core.S"
F="-march=armv4t -mtune=arm7tdmi -marm -O2 -DI8088_FLAT -fno-exceptions -fno-rtti -fno-threadsafe-statics -ffunction-sections -fdata-sections -std=c++20 -Wall -Wextra"
arm-none-eabi-g++ $F -nostartfiles -T link.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments -o "$1.elf" \
    start.S "$1.core.S" hardware.cpp main.cpp dos.cpp ui.cpp notes.cpp diary.cpp calendar.cpp alarms.cpp contacts.cpp vcard.cpp sums.cpp work.cpp buttons.cpp link.cpp call.cpp page.cpp zip.cpp document.cpp files.cpp words.cpp outlines.cpp spell.cpp picture.cpp pages.cpp preview.cpp lock.cpp passwords.cpp forms.cpp book.cpp bookfile.cpp graphfile.cpp graph.cpp sheetpages.cpp sheet.cpp web.cpp term.cpp screen.cpp ssh.cpp random.cpp secrets.cpp tunnel.cpp monocypher/monocypher.c monocypher/monocypher-ed25519.c fat.cpp ../core/i8088.cpp ../core/lx200.cpp ../core/uart.cpp ../core/netcard.cpp ../core/pppline.cpp ../core/lx200_bios.cpp ../core/lx200_graphics.cpp
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
python3 -c "import sys, zlib; d = bytearray(open(sys.argv[1], 'rb').read()); assert d[4:12] == b'KBPOCKET'; d[12:16] = zlib.crc32(d[16:]).to_bytes(4, 'little'); open(sys.argv[1], 'wb').write(d)" "$1"
arm-none-eabi-size "$1.elf"
# What goes on the card: POCKET.EXE and .LDD, and a card with FreeDOS and those on it.
python3 makeepoc.py "$1" "$1.files"
g++ -O2 -std=c++20 -o "$1.makecard" makecard.cpp ../core/drives.cpp ../core/pcdisk.cpp
"$1.makecard" ../assets/freedos.img "$1.files/POCKET.EXE" "$1.files/POCKET.LDD" 30 "$1.files/Pocket card.img"
# The app has it too, for anyone without a 5mx.
[ "$2" != app ] || cp "$1" ../assets/pocket5mx.img
