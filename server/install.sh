#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# This has moved, with the rest of Psiren, to https://github.com/pjwalton1972/Psiren. It gets the one that's there.
T=$(mktemp) || exit 1
wget -qO "$T" https://raw.githubusercontent.com/pjwalton1972/Psiren/main/server/install.sh || { echo "It couldn't be downloaded. Try again in a while."; rm -f "$T"; exit 1; }
sh "$T" "$@"; r=$?; rm -f "$T"; exit $r
