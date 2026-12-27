#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Link's diary and contacts, with a real calendar server (Radicale: pip install radicale) and the Psion's own code: organiser.sh BUILD
B=$(cd "$1" && pwd); cd "$(dirname "$0")/../link" || exit 1
D=$(mktemp -d); trap 'kill $P; rm -rf "$D"' EXIT
echo pete:secret > "$D/users"
python3 -m radicale --server-hosts 127.0.0.1:5232 --auth-type htpasswd --auth-htpasswd-filename "$D/users" --auth-htpasswd-encryption plain --storage-filesystem-folder "$D/all" > "$D/log" 2>&1 & P=$!
sleep 3
POCKET_PSION=$B/organiser POCKET_DAV=http://127.0.0.1:5232/ go test -count 1 ./organiser "$2" || { tail -20 "$D/log"; exit 1; }
