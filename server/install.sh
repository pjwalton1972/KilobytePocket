#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Puts Kilobyte Pocket's web server on a Debian machine (12 or later), or brings it up to date. As root:
#   wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/install.sh | sh
# and to take it off again:  sh /opt/pocketweb/install.sh remove
set -e
FROM=https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server
TO=/opt/pocketweb
UNIT=/etc/systemd/system/pocketweb.service

main() {
    [ "$(id -u)" = 0 ] || { echo "This needs to be run as root."; exit 1; }
    if [ "$1" = remove ]; then
        systemctl disable --now pocketweb 2>/dev/null || true
        rm -rf "$TO" "$UNIT" /var/lib/private/pocketweb /var/lib/pocketweb
        systemctl daemon-reload
        echo "The web server is gone. Chromium and python3-pil are still here: apt remove them if nothing else needs them."
        exit 0
    fi
    [ -f /etc/debian_version ] || { echo "This is for Debian."; exit 1; }
    echo "Getting Chromium, which can take a few minutes..."
    apt-get update -q
    DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends chromium chromium-sandbox python3 python3-pil fonts-dejavu-core ca-certificates wget

    # The files beside this one, if it has been copied here with them; otherwise the latest.
    new=$(mktemp -d)
    trap 'rm -rf "$new"' EXIT
    here=$(dirname "$0")
    for f in pocketweb.py page.js heavy.txt install.sh; do
        if [ -f "$here/pocketweb.py" ] && [ "$here" != "$TO" ]; then cp "$here/$f" "$new/$f"; else wget -q -O "$new/$f" "$FROM/$f"; fi
    done
    python3 -c 'import sys; compile(open(sys.argv[1]).read(), "pocketweb.py", "exec")' "$new/pocketweb.py"
    mkdir -p "$TO"
    cp "$new"/* "$TO/"
    chmod 755 "$TO"; chmod 644 "$TO"/*

    # It runs as a user of its own, which can write nowhere but its own folder.
    cat > "$UNIT" <<EOF
[Unit]
Description=Kilobyte Pocket's web server, for a Psion Series 5mx
After=network-online.target
Wants=network-online.target

[Service]
ExecStart=/usr/bin/python3 -B $TO/pocketweb.py
DynamicUser=yes
StateDirectory=pocketweb
Environment=HOME=/var/lib/pocketweb
Restart=on-failure
RestartSec=5
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
MemoryMax=2G

[Install]
WantedBy=multi-user.target
EOF
    systemctl daemon-reload
    systemctl enable -q pocketweb
    systemctl restart pocketweb
    sleep 3
    if ! systemctl is-active -q pocketweb; then echo; echo "It didn't start. This says why:  journalctl -u pocketweb -n 20"; exit 1; fi
    # One page, all the way through, as the Psion would.
    echo
    python3 -B "$TO/pocketweb.py" --try "${TRY:-https://example.com/}" || echo "It's running, but couldn't open a page. This may say why:  journalctl -u pocketweb -n 20"
    address=$(ip -4 route get 192.0.2.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')
    echo
    echo "On the Psion, choose Web and give this as the web server's address:  ${address:-this machine\'s address}"
}
main "$@"
