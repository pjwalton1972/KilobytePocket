#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Logs in to a real OpenSSH server of our own, here, with a key: ssh.sh PROGRAM. Skipped where there isn't one.
S=$(command -v sshd || ls /usr/sbin/sshd 2>/dev/null) && command -v ssh-keygen >/dev/null || { echo "no OpenSSH here"; exit 77; }
D=$(mktemp -d); trap 'kill $(cat $D/pid) 2>/dev/null; rm -rf $D' EXIT
ssh-keygen -q -t ed25519 -N '' -f $D/host
$1 key > $D/keys; chmod 600 $D/keys; chmod 700 $D
cat > $D/conf <<EOF
Port ${PORT:-7022}
ListenAddress 127.0.0.1
HostKey $D/host
PidFile $D/pid
AuthorizedKeysFile $D/keys
StrictModes no
UsePAM no
PasswordAuthentication no
KbdInteractiveAuthentication no
RekeyLimit 300K
EOF
mkdir -p /run/sshd 2>/dev/null
$S -f $D/conf -E $D/log; sleep 1
SHELL=/bin/sh $1 ${PORT:-7022} "$(id -un)" -k; R=$?
[ $R = 0 ] || tail -20 $D/log
exit $R
