#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Draws Words' bold and sloping letters, like makefont.py's: makestyles.py SEMIBOLD.ttf MEDIUM-ITALIC.ttf SEMIBOLD-ITALIC.ttf > styles.inc
(IBM Plex Sans, from @fontsource/ibm-plex-sans. The result is under the SIL Open Font License, as that is.)"""
import sys
from PIL import Image, ImageDraw, ImageFont
CHARS = list(range(32, 127)) + list(range(160, 256)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x25A1]
print('// SPDX-License-Identifier: OFL-1.1\n// Made by makestyles.py from IBM Plex Sans, Copyright 2017 IBM Corp. As font.inc.')
for style, file in (('BOLD', 1), ('SLOPE', 2), ('BOTH', 3)):
    for size in (14, 17, 22, 28):
        if (style, size) == ('BOLD', 17): continue              # font.inc has that
        f = ImageFont.truetype(sys.argv[file], size)
        up, down = f.getmetrics()
        bits, table = [], []
        for c in CHARS:
            im = Image.new('L', (size * 2 + 16, up + down + 4), 0)
            if c == 0x25A1: w = 9; ImageDraw.Draw(im).rectangle((9, up - 10, 15, up - 1), outline=255)
            else: w = round(f.getlength(chr(c))); ImageDraw.Draw(im).text((8, 0), chr(c), font=f, fill=255)
            im = im.point(lambda v: 0 if v < 43 else 85 if v < 118 else 170 if v < 200 else 255)
            l, t, r, b = im.getbbox() or (8, 0, 8, 0)
            table.append((len(bits), w, l - 8, t, r - l, b - t))
            for y in range(t, b):
                row = [im.getpixel((x, y)) // 85 for x in range(l, r)]
                row += [0] * (-len(row) % 4)
                for i in range(0, len(row), 4): bits.append(row[i] | row[i + 1] << 2 | row[i + 2] << 4 | row[i + 3] << 6)
        n = f'{style}{size}'
        print(f'static const uint8_t {n}_BITS[] = {{')
        for i in range(0, len(bits), 32): print(','.join(map(str, bits[i:i + 32])) + ',')
        print(f'}};\nstatic const Glyph {n}_GLYPHS[] = {{')
        for i in range(0, len(table), 8): print(''.join('{%d,%d,%d,%d,%d,%d},' % g for g in table[i:i + 8]))
        print(f'}};\nstatic const Font {n} = {{{n}_BITS, {n}_GLYPHS, {up}, {up + down}}};')
        sys.stderr.write(f'{n} {len(bits) + 10 * len(table)} {up + down}\n')
