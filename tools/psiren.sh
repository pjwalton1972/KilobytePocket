#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Brings the latest Psiren here from its own releases (https://github.com/pjwalton1972/Psiren): the system, FreeDOS for its card, and
# the games that go on that. psiren.sh [ZIP], if it's here already.
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if [ -n "$1" ]; then cp "$1" "$T/z.zip"; else curl -fsSL -o "$T/z.zip" https://github.com/pjwalton1972/Psiren/releases/download/latest/Psiren-for-emulators.zip; fi
python3 -I - "$T/z.zip" "$T/n" <<'PY'
import sys, zipfile, zlib
z = zipfile.ZipFile(sys.argv[1])
d = z.read('psiren.img')
assert d[4:12] == b'KBPOCKET' and zlib.crc32(d[16:]) == int.from_bytes(d[12:16], 'little'), "That isn't Psiren"
z.extractall(sys.argv[2])
print('Psiren of', d[d.index(b'KBBUILT ') + 8:][:16].decode())
PY
cp "$T/n/psiren.img" "$T/n/freedos.img" assets/
rm -rf assets/stories; cp -R "$T/n/stories" assets/
git status --short assets
