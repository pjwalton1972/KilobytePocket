#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Draws the terminal's letters, each filling its place on the screen, in the 5mx's four greys: makemono.py MEDIUM.ttf SEMIBOLD.ttf > mono.inc
(IBM Plex Mono, from @fontsource/ibm-plex-mono. The result is under the SIL Open Font License, as that is.)"""
import sys
from PIL import Image, ImageDraw, ImageFont
CHARS = list(range(32, 127)) + list(range(161, 256)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC]
SIZES = [(8, 10, 2, .98), (9, 13, 1, 1.0), (11, 17, 1, 1.05), (14, 21, 1, 1.08)]     # width, height, which weight, and how much of a letter's height is in it
S = 8
print('// SPDX-License-Identifier: OFL-1.1\n// Made by makemono.py from IBM Plex Mono, Copyright 2017 IBM Corp. Two bits a dot, the left one lowest; rows are whole bytes.')
for n, (w, h, weight, tall) in enumerate(SIZES):
    em = 200
    f = ImageFont.truetype(sys.argv[weight], em)
    up = f.getmetrics()[0]
    wide = f.getlength('M')
    top = up - round(em * (.76 if h < 12 else .80))                 # above capitals, where accents go
    high = em * tall
    rows = []
    for c in CHARS:
        im = Image.new('L', (round(wide), round(em * 1.6)), 0)
        ImageDraw.Draw(im).text((0, 0), chr(c), font=f, fill=255)
        im = im.crop((0, top, round(wide), top + round(high))).resize((w, h), Image.BOX)
        cut = (40, 105, 180) if h < 12 else (48, 120, 200)
        for y in range(h):
            v = 0
            for x in range(w):
                p = im.getpixel((x, y))
                v |= (0 if p < cut[0] else 1 if p < cut[1] else 2 if p < cut[2] else 3) << x * 2
            rows += [v >> i & 255 for i in range(0, w * 2, 8)]
    print(f'static const uint8_t MONO{n}[] = {{')
    for i in range(0, len(rows), 32): print(','.join(map(str, rows[i:i + 32])) + ',')
    print('};')
print('static const Mono MONOS[] = {' + ', '.join(f'{{{w}, {h}, MONO{n}}}' for n, (w, h, _, _) in enumerate(SIZES)) + '};')
