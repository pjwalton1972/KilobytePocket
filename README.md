# Kilobyte Pocket

An emulator for pocket-sized computers, from the maker of [Kilobyte](https://github.com/pjwalton1972/Kilobyte).
It starts with the **HP 200LX** (1994); the HP Jornada 720 is next.

Download `KilobytePocket.apk` from the [latest build](https://github.com/pjwalton1972/KilobytePocket/releases/tag/latest).

## The HP 200LX

It works now as a pocket DOS PC: the 80186 at 7.91 MHz, 640K, the CGA-style LCD in four greys, the timer, the
speaker and the drives. It starts with our own BIOS and FreeDOS, so nothing else is needed. HP's own programs (the
Filer, 1-2-3, the calculator and so on) are in the 200LX's ROM, which can't be used yet. HP's graphics calls (INT 5Fh)
are there, so programs written for the 200LX itself can run.

- **C:** is a 10 MB internal drive with FreeDOS on it.
- **A:** is the card. Open a DOS program, a zip, a whole folder or a floppy image, and it becomes a card. Anything
  too big for a floppy goes in **D:** instead.

Drives are kept in `KilobytePocket/HP 200LX` on the device. Your original files are never changed.

On a dual-screen handheld the LCD is on one screen and the keyboard on the other. On a phone, the keyboard is below.
Tap Shift, Ctrl, Alt or Fn to use it with the next key, or hold it.

| Key | Does |
|---|---|
| ON, or Android's Back | The menu |
| Fn + space | Zoom: 80, 53 or 40 columns, following the cursor. Drag the screen to look around |
| Fn + `+` | Pastes text from Android |
| Fn + `,` or `.` | Types the date or time |
| MENU | Alt |
| Shift + 0 | Caps Lock |

A real keyboard works too. On a gamepad: D-pad for the arrows, A Enter, B Esc, X space, Y Tab, L1 and R1 Page Up
and Page Down, Select zoom, Start the menu.

## Computers to come

- HP Jornada 720 (next) and Jornada 690
- Poqet PC
- NEC PC-8201A and its relatives
- NEC MobilePro (Windows CE)
- OpenPandora
- Others being considered: Psion Organiser II and Series 3/5/MX, Cambridge Z88, Amstrad NC100 and NC200

## Not done yet

HP's ROM and its built-in programs, HP's zoom modes for DOS programs, expanded memory, the serial and infrared ports,
printing, save states, and versions for other systems.

## Building

    cmake -B build && cmake --build build && ctest --test-dir build

`build/headless` runs a 200LX with no window; its options are at the top of `tests/headless.cpp`. The Android app
builds with `./gradlew :android:assembleRelease`.

- `core/lx200.*` the hardware, `core/lx200_bios.cpp` and `bios/bios.asm` the BIOS (`tools/makebios.sh`, needs nasm)
- `core/i8088.*`, `core/pcdisk.*` from Kilobyte: the CPU, and making FAT disks
- `android/` the app

HP's own calls were written from their descriptions in Ralf Brown's Interrupt List.

## Licence

Copyright (C) 2026 Pete Walton. GNU General Public License, version 3 or later: see `LICENSE`. What's included from
elsewhere is listed in `assets/NOTICES.txt`. There is no HP, Microsoft or Lotus software in this repository.
