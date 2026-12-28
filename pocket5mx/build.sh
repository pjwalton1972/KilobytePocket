#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes Kilobyte Pocket's own system for the Psion Series 5mx (a home screen, notes and DOS): build.sh OUT. Needs arm-none-eabi-g++ with newlib and libstdc++.
set -e
cd "$(dirname "$0")"
python3 makecore.py > "$1.core.S"
python3 basic/makebasic.py "$1.basic.S" basic/calls.inc
python3 beeb/make6502.py > "$1.6502.S"
F="-march=armv4t -mtune=arm7tdmi -DI8088_FLAT -fno-exceptions -fno-rtti -fno-threadsafe-statics -ffunction-sections -fdata-sections -std=c++20 -Wall -Wextra"
# What isn't in a hurry is made small, in Thumb code, as there's 7 MB for everything. What is, is made fast.
FAST="vdu.cpp hardware.cpp dos.cpp ui.cpp notes.cpp document.cpp bookfile.cpp graphfile.cpp editor.cpp calendar.cpp alarms.cpp work.cpp link.cpp stream.cpp call.cpp page.cpp zip.cpp words.cpp outlines.cpp spell.cpp picture.cpp pages.cpp preview.cpp lock.cpp book.cpp sheet.cpp graph.cpp sheetpages.cpp term.cpp screen.cpp ssh.cpp random.cpp tunnel.cpp monocypher/monocypher.c monocypher/monocypher-ed25519.c fat.cpp ../core/i8088.cpp ../core/lx200.cpp ../core/uart.cpp ../core/netcard.cpp ../core/pppline.cpp ../core/lx200_bios.cpp ../core/lx200_graphics.cpp code.cpp pascal/runtime.cpp pascal/canvas.cpp beeb/machine.cpp beeb/painter.cpp story/level9art.cpp"
SMALL="main.cpp disks.cpp drives5mx.cpp programs.cpp share.cpp linked.cpp connections.cpp diary.cpp contacts.cpp vcard.cpp sums.cpp buttons.cpp files.cpp passwords.cpp forms.cpp download.cpp post.cpp mail.cpp web.cpp secrets.cpp telnet.cpp bbc.cpp menus.cpp pascal.cpp pascal/compiler.cpp micro.cpp tales.cpp story/story.cpp story/scott.cpp beeb/cpu6502.cpp"
# These are in a hurry too, but there's a lot of them.
BOTH="story/zmachine.cpp story/level9.cpp story/magnetic.cpp"
rm -rf "$1.o"; mkdir "$1.o"
one() { arm-none-eabi-g++ $F $1 -c "$2" -o "$3"; }
for f in $BOTH; do one "-marm -Os" $f "$1.o/$(basename $f).o"; done
for f in $FAST; do one "-marm -O2" $f "$1.o/$(basename $f).o" & [ $(($(jobs -p | wc -l) % 2)) = 1 ] || wait; done; wait
echo "extern const char BUILT[]; const char BUILT[] = \"KBBUILT $(date -u '+%Y-%m-%d %H:%M')\";" > "$1.o/built.cpp"; one "-mthumb -mthumb-interwork -Os" "$1.o/built.cpp" "$1.o/built.cpp.o"
for f in $SMALL; do one "-mthumb -mthumb-interwork -Os" $f "$1.o/$(basename $f).o" & [ $(($(jobs -p | wc -l) % 2)) = 1 ] || wait; done; wait
arm-none-eabi-g++ $F -marm -nostartfiles -T link.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments -o "$1.elf" start.S bbc.S pascal/entry.S pascal/tick.S "$1.core.S" "$1.basic.S" "$1.6502.S" -Ibeeb -Wa,-Ibeeb beeb/roms.S "$1.o"/*.o
arm-none-eabi-objcopy -O binary "$1.elf" "$1"
python3 -c "import sys, zlib; d = bytearray(open(sys.argv[1], 'rb').read()); assert d[4:12] == b'KBPOCKET'; d[12:16] = zlib.crc32(d[16:]).to_bytes(4, 'little'); open(sys.argv[1], 'wb').write(d)" "$1"
arm-none-eabi-size "$1.elf"
# What goes on the card: POCKET.EXE and .LDD, and a card with FreeDOS and those on it.
python3 makeepoc.py "$1" "$1.files"
g++ -O2 -std=c++20 -o "$1.makecard" makecard.cpp ../core/drives.cpp ../core/pcdisk.cpp
"$1.makecard" ../assets/freedos.img "$1.files/POCKET.EXE" "$1.files/POCKET.LDD" 10 "$1.files/Pocket card.img"
# The app has it too, for anyone without a 5mx.
[ "$2" != app ] || cp "$1" ../assets/pocket5mx.img
