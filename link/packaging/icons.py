#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Makes each system's kind of icon from page/icon.svg (needs rsvg-convert). They're kept with the rest, so this is only for when it changes."""
import os, struct, subprocess
here = os.path.dirname(os.path.abspath(__file__))
top = os.path.dirname(here)
png = {n: subprocess.run(['rsvg-convert', '-w', str(n), '-h', str(n), top + '/page/icon.svg'], check=True, capture_output=True).stdout for n in (16, 32, 48, 64, 128, 256, 512, 1024)}
def write(name, b):
    with open(name, 'wb') as f: f.write(b)
write(here + '/icon.png', png[256])
kinds = [(b'icp4', 16), (b'icp5', 32), (b'icp6', 64), (b'ic07', 128), (b'ic08', 256), (b'ic09', 512), (b'ic10', 1024)]
body = b''.join(k + struct.pack('>I', len(png[n]) + 8) + png[n] for k, n in kinds)
write(here + '/icon.icns', b'icns' + struct.pack('>I', len(body) + 8) + body)

# Windows has it inside the program: an object file that Go puts in by itself. Three levels: what kind, which, what language.
sizes = (16, 32, 48, 64, 256)
group = struct.pack('<HHH', 0, 1, len(sizes)) + b''.join(struct.pack('<BBBBHHIH', n & 255, n & 255, 0, 0, 1, 32, len(png[n]), i + 1) for i, n in enumerate(sizes))
manifest = b'''<?xml version="1.0" encoding="UTF-8" standalone="yes"?><assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0"><application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware></windowsSettings></application><trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo></assembly>'''
tree = {3: {i + 1: png[n] for i, n in enumerate(sizes)}, 14: {1: group}, 24: {1: manifest}}
def resources():
    folder = lambda n: struct.pack('<IIHHHH', 0, 0, 0, 0, 0, n)
    at = 16 + 8 * len(tree)
    second = b''; third = b''; first = folder(len(tree))
    leaves = [(k, i, d) for k, v in tree.items() for i, d in v.items()]
    twos = at; threes = at + sum(16 + 8 * len(v) for v in tree.values()); entries = threes + 24 * len(leaves)
    data = b''; relocations = []; table = b''; start = entries + 16 * len(leaves); n = 0
    for k, v in tree.items():
        first += struct.pack('<II', k, 0x80000000 | twos + len(second))
        second += folder(len(v))
        for i, d in v.items():
            second += struct.pack('<II', i, 0x80000000 | threes + 24 * n)
            third += folder(1) + struct.pack('<II', 1033, entries + 16 * n)
            relocations.append(entries + 16 * n)
            table += struct.pack('<IIII', start + len(data), len(d), 0, 0)
            data += d + b'\0' * (-len(d) % 8); n += 1
    return first + second + third + table + data, relocations
raw, where = resources()
for arch, machine, kind in (('amd64', 0x8664, 3), ('arm64', 0xAA64, 2)):
    at = 20 + 40
    r = b''.join(struct.pack('<IIH', w, 0, kind) for w in where)
    head = struct.pack('<HHIIIHH', machine, 1, 0, at + len(raw) + len(r), 1, 0, 0)
    section = b'.rsrc\0\0\0' + struct.pack('<IIIIIIHHI', 0, 0, len(raw), at, at + len(raw), 0, len(where), 0, 0x40000040)
    symbol = b'.rsrc\0\0\0' + struct.pack('<IhHBB', 0, 1, 0, 3, 0)
    write(f'{top}/icon_windows_{arch}.syso', head + section + raw + r + symbol + struct.pack('<I', 4))
