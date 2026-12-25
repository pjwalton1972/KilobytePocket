#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Draws the letters for the bare 5mx's screen, in its four greys: makefont.py MEDIUM.ttf SEMIBOLD.ttf > font.inc
(IBM Plex Sans, from @fontsource/ibm-plex-sans. The result is under the SIL Open Font License, as that is.)"""
import sys
from PIL import Image, ImageDraw, ImageFont
EXTRA = [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x25A1]
ALL = list(range(32, 127)) + list(range(160, 256)) + EXTRA
print('// SPDX-License-Identifier: OFL-1.1\n// Made by makefont.py from IBM Plex Sans, Copyright 2017 IBM Corp. Two bits a dot, the left one lowest.')
for name, file, size, chars in (('TEXT', 1, 17, ALL), ('SMALL', 1, 14, ALL), ('BIG', 1, 22, ALL), ('HUGE_', 1, 28, ALL), ('BOLD', 2, 17, ALL), ('CLOCK', 2, 58, [ord(c) for c in '0123456789:'])):
    f = ImageFont.truetype(sys.argv[file], size)
    up, down = f.getmetrics()
    bits, table = [], []
    for c in chars:
        ch = chr(c)
        if c == 0x25A1:                          # for what there's no letter for
            w, box = 9, (1, up - 10, 8, up)
            im = Image.new('L', (size * 2, up + down + 4), 0); ImageDraw.Draw(im).rectangle((1, up - 10, 7, up - 1), outline=255)
        else:
            w = round(f.getlength(ch))
            im = Image.new('L', (size * 2 + 8, up + down + 4), 0); ImageDraw.Draw(im).text((4, 0), ch, font=f, fill=255)
            im = im.point(lambda v: 0 if v < 43 else 85 if v < 118 else 170 if v < 200 else 255)
            box = im.getbbox() or (4, 0, 4, 0)
        left = 0 if c == 0x25A1 else 4
        l, t, r, b = box
        table.append((len(bits), w, l - left, t, r - l, b - t))
        for y in range(t, b):
            row = [im.getpixel((x, y)) // 85 for x in range(l, r)]
            row += [0] * (-len(row) % 4)
            for i in range(0, len(row), 4): bits.append(row[i] | row[i + 1] << 2 | row[i + 2] << 4 | row[i + 3] << 6)
    print(f'static const uint8_t {name}_BITS[] = {{')
    for i in range(0, len(bits), 32): print(','.join(map(str, bits[i:i + 32])) + ',')
    print(f'}};\nstatic const Glyph {name}_GLYPHS[] = {{')
    for i in range(0, len(table), 8): print(''.join('{%d,%d,%d,%d,%d,%d},' % g for g in table[i:i + 8]))
    print(f'}};\nconst Font {name} = {{{name}_BITS, {name}_GLYPHS, {up}, {up + down}}};')
