#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Puts Kilobyte Pocket's web server on a Debian machine (12 or later), or brings it up to date. As root:
#   wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/install.sh | sh
# Then, also as root:
#   sh /opt/pocketweb/install.sh pair        gives a code, to pair another Psion with it
#   sh /opt/pocketweb/install.sh password    makes a new password for its settings page
#   sh /opt/pocketweb/install.sh remove      takes it off again
set -e
FROM=https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server
TO=/opt/pocketweb
UNIT=/etc/systemd/system/pocketweb.service

ask() { python3 -B "$TO/pocketweb.py" --data /var/lib/pocketweb --ask "$@"; }
address() { ip -4 route get 192.0.2.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p'; }

main() {
    [ "$(id -u)" = 0 ] || { echo "This needs to be run as root."; exit 1; }
    if [ "$1" = remove ]; then
        systemctl disable --now pocketweb 2>/dev/null || true
        rm -rf "$TO" "$UNIT" /var/lib/private/pocketweb /var/lib/pocketweb
        systemctl daemon-reload
        echo "The web server is gone. Chromium, python3-pil and python3-cryptography are still here: apt remove them if nothing else needs them."
        exit 0
    fi
    case "$1" in
        pair) shift; echo "The code, for the next 15 minutes:  $(ask pair "$@")"; exit 0;;
        password) echo "The settings page's new password:  $(ask password)"; exit 0;;
        "") ;;
        *) echo "It's pair, password or remove, or nothing to install it."; exit 1;;
    esac
    [ -f /etc/debian_version ] || { echo "This is for Debian."; exit 1; }
    echo "Getting Chromium, which can take a few minutes..."
    apt-get update -q
    DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends chromium chromium-sandbox python3 python3-pil python3-cryptography fonts-dejavu-core ca-certificates wget

    # The files beside this one, if it has been copied here with them; otherwise the latest.
    new=$(mktemp -d)
    trap 'rm -rf "$new"' EXIT
    here=$(dirname "$0")
    for f in pocketweb.py secure.py fence.py settings.py mail.py search.py page.js heavy.txt install.sh searxng.sh; do
        if [ -f "$here/pocketweb.py" ] && [ "$here" != "$TO" ]; then cp "$here/$f" "$new/$f"; else wget -q -O "$new/$f" "$FROM/$f"; fi
    done
    for f in "$new"/*.py; do python3 -c 'import sys; compile(open(sys.argv[1]).read(), sys.argv[1], "exec")' "$f"; done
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
StateDirectoryMode=0700
UMask=0077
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
    echo
    ask try "${TRY:-https://example.com/}" || echo "It's running, but couldn't open a page. This may say why:  journalctl -u pocketweb -n 20"
    where=$(address); where=${where:-this-machine}
    echo
    echo "Its settings are at      http://$where:7756   (from your own network only)"
    # How many Psions are paired with it, and whether the page has a password.
    set -- $(ask state)
    [ "$2" = 1 ] || echo "The password is          $(ask password)   (which you can change there)"
    if [ "$1" = 0 ]; then
        echo
        echo "To pair your Psion:      on it, choose Connections in the set-up menu, and Add another. Then put"
        echo "  its address            $where"
        echo "  pairing code           $(ask pair)   (for 15 minutes, once. The settings page gives more)"
    fi
}
main "$@"
