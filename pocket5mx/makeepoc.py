#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Makes EPOC's own kind of program files, for which there's no longer a linker: makeepoc.py DOS.bin FOLDER
puts POCKET.EXE and POCKET.LDD in FOLDER."""
import os, struct, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))

def assemble(name):
    with tempfile.TemporaryDirectory() as t:
        elf, out = os.path.join(t, 'elf'), os.path.join(t, 'bin')
        subprocess.run(['arm-none-eabi-gcc', '-march=armv4t', '-nostdlib', '-Wl,-Ttext=0', '-o', elf, os.path.join(here, name)], check=True)
        subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, out], check=True)
        names = {n: int(a, 16) for a, _, n in (l.split() for l in subprocess.run(['arm-none-eabi-nm', elf], check=True, capture_output=True, text=True).stdout.splitlines())}
        return open(out, 'rb').read(), names

def crc(data):
    c = 0
    for b in data:
        c ^= b << 8
        for _ in range(8): c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c

def e32(uids, code, text, flags, entry, exports=(), imports=()):
    """text: how much of the code comes before the import table. imports: (DLL, how many)."""
    table = struct.pack('<%dI' % len(exports), *exports)
    head = 0x7C
    after = head + len(code) + len(table)
    section = b''
    if imports:
        names = b''; blocks = b''; at = 4 + 8 * len(imports)
        for dll, n in imports:
            blocks += struct.pack('<II', at + len(names), n); names += dll.encode() + b'\0'
        section = blocks + names
        section += b'\0' * (-len(section) % 4)
        section = struct.pack('<I', len(section) + 4) + section
    u = struct.pack('<3I', *uids)
    check = crc(u[1::2]) << 16 | crc(u[::2])
    whole = code + table
    total = sum(struct.unpack('<%dI' % (len(whole) // 4), whole)) & 0xFFFFFFFF
    h = u + struct.pack('<I4s4IQ20I',
        check, b'EPOC', 0x2000, total, 0, 0x00630001, 0, flags, len(whole), 0,
        0x1000, 0x100000, 0x2000, 0, entry, 0x10000000, 0, len(imports),
        head + len(code) if exports else 0, len(exports), text, head, 0, after if imports else 0, 0, 0, 350)
    assert len(h) == head, len(h)
    return h + whole + section

dos = open(sys.argv[1], 'rb').read()
dos += b'\0' * (-len(dos) % 4)
exe, n = assemble('starter.S')
ldd, m = assemble('driver.S')
ldd = ldd[:m['length']] + struct.pack('<I', len(dos)) + ldd[m['length'] + 4:m['image']] + dos
os.makedirs(sys.argv[2], exist_ok=True)
open(os.path.join(sys.argv[2], 'POCKET.EXE'), 'wb').write(e32((0x1000007A, 0, 0), exe, n['imports'], 2, 0, imports=[('EUSER.DLL', 2)]))
open(os.path.join(sys.argv[2], 'POCKET.LDD'), 'wb').write(e32((0x10000079, 0x100000AE, 0), ldd, len(ldd), 3, 0, exports=[m['create']]))
