#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Packs the shapes of the letters that documents are shown in: makeoutlines.py FOLDER > outlines.inc
FOLDER has the Regular, Bold, Italic and BoldItalic .ttf of Carlito, LiberationSans, LiberationSerif and LiberationMono, which are the
same widths as Calibri, Arial, Times New Roman and Courier New. (The result is under the SIL Open Font License, as those are.)"""
import glob, os, sys
from fontTools.ttLib import TTFont
from fontTools.pens.recordingPen import DecomposingRecordingPen
# In the order that ui::glyph has them.
CHARS = list(range(32, 127)) + list(range(160, 256)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x25A1]
FACES = ['Carlito', 'LiberationSans', 'LiberationSerif', 'LiberationMono']
STYLES = ['Regular', 'Bold', 'Italic', 'BoldItalic']
print('// SPDX-License-Identifier: OFL-1.1')
print('// Made by makeoutlines.py from Carlito, Copyright 2010-2013 tyPoland Lukasz Dziedzic, with Reserved Font Name "Carlito", and the Liberation')
print('// fonts, Digitized data copyright 2010 Google Corporation and Copyright 2012 Red Hat, Inc., with Reserved Font Name Liberation.')
print('// https://openfontlicense.org')
def number(v):                          # 7 bits, or 15 with the top one of the first set
    if v < 128: return [v]
    assert v < 32768, v
    return [128 | v >> 8, v & 255]
def zigzag(v): return v * 2 if v >= 0 else -v * 2 - 1
def points(font, glyphs, name):
    """Each contour as (x, y, on the curve?), in 1024ths of the size."""
    pen = DecomposingRecordingPen(glyphs)
    glyphs[name].draw(pen)
    k = 1024 / font['head'].unitsPerEm
    out, now = [], []
    for op, a in pen.value:
        if op == 'moveTo': now = [(*a[0], 1)]
        elif op == 'lineTo': now.append((*a[0], 1))
        elif op == 'qCurveTo':
            if a[-1] is None: now = [(*p, 0) for p in a[:-1]]           # nothing but curves
            else: now += [(*p, 0) for p in a[:-1]] + [(*a[-1], 1)]
        elif op in ('closePath', 'endPath'):
            c = [(round(x * k), round(y * k), on) for x, y, on in now]
            if len(c) > 1 and c[0] == c[-1]: c.pop()
            if len(c) > 2: out.append(c)
    return out
total = 0
names = []
for f, face in enumerate(FACES):
    for s, style in enumerate(STYLES):
        path = glob.glob(os.path.join(sys.argv[1], '**', f'{face}-{style}.ttf'), recursive=True)[0]
        font = TTFont(path); cmap = font.getBestCmap(); glyphs = font.getGlyphSet()
        em = font['head'].unitsPerEm
        data, at, wide = [], [], []
        for c in CHARS:
            at.append(len(data))
            if c in cmap: name = cmap[c]; shape = points(font, glyphs, name); w = glyphs[name].width
            else:
                w = em * 5 // 8
                shape = [[(70, 0, 1), (70, 660, 1), (560, 660, 1), (560, 0, 1)], [(130, 60, 1), (500, 60, 1), (500, 600, 1), (130, 600, 1)]]
            wide.append(round(w * 2048 / em))
            data += [len(shape)]
            x = y = 0
            for c in shape:
                data += number(len(c))
                for px, py, on in c:
                    data += number(zigzag(px - x) * 2 + on) + number(zigzag(py - y))
                    x, y = px, py
        def top(ch): return round(max(p[1] for c in points(font, glyphs, cmap[ord(ch)]) for p in c))
        h = font['hhea']
        n = f'O{f}{s}'
        total += len(data) + 4 * len(CHARS)
        print(f'static const uint8_t {n}_BITS[] = {{')
        for i in range(0, len(data), 40): print(','.join(map(str, data[i:i + 40])) + ',')
        print(f'}};\nstatic const uint16_t {n}_AT[] = {{{",".join(map(str, at))}}}, {n}_WIDE[] = {{{",".join(map(str, wide))}}};')
        names.append(f'{{{n}_BITS, {n}_AT, {n}_WIDE, {top("x")}, {top("H")}, {round(h.ascent * 1024 / em)}, {round(-h.descent * 1024 / em)}}}')
print('const Outline OUTLINES[4][4] = {')
for f in range(4): print('    {' + ', '.join(names[f * 4:f * 4 + 4]) + '},')
print('};')
sys.stderr.write(f'{total} bytes\n')
