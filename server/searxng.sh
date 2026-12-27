#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Puts SearXNG (https://github.com/searxng/searxng) on a Debian machine (12 or later), or brings it up to date. It asks many
# search engines at once, for Kilobyte Pocket's web server or Kilobyte Pocket Link. As root:
#   wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/searxng.sh | sh
# To take it off again, download this and run it with remove after it.
# It's for your own network: it has no password, so don't forward its port from the internet.
set -e
TO=/opt/pocket-searxng
UNIT=/etc/systemd/system/pocket-searxng.service
PORT=${PORT:-8888}

address() { ip -4 route get 192.0.2.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p'; }
tell() { [ ! -f /opt/pocketweb/pocketweb.py ] || python3 -B /opt/pocketweb/pocketweb.py --data /var/lib/pocketweb --ask searxng "$@" || echo "The web server needs telling itself, on its settings page. (Is it up to date?)"; }

main() {
    [ "$(id -u)" = 0 ] || { echo "This needs to be run as root."; exit 1; }
    if [ "$1" = remove ]; then
        systemctl disable --now pocket-searxng 2>/dev/null || true
        rm -rf "$TO" "$UNIT"
        systemctl daemon-reload
        tell
        echo "SearXNG is gone."
        exit 0
    fi
    [ -f /etc/debian_version ] || { echo "This is for Debian."; exit 1; }
    where=$(address); where=${where:-127.0.0.1}
    # Only at home: a machine that's on the internet itself keeps it to itself.
    case "$where" in 10.*|192.168.*|172.1[6-9].*|172.2[0-9].*|172.3[01].*) ;; *) where=127.0.0.1;; esac
    echo "Getting SearXNG, which can take a few minutes..."
    apt-get update -q
    DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends git python3 python3-venv ca-certificates wget
    mkdir -p "$TO"
    if [ -d "$TO/src/.git" ]; then git -C "$TO/src" fetch -q --depth 1 origin HEAD && git -C "$TO/src" reset -q --hard FETCH_HEAD; else git clone -q --depth 1 https://github.com/searxng/searxng "$TO/src"; fi
    rm -rf "$TO/new"
    python3 -m venv "$TO/new"
    "$TO/new/bin/pip" install -q --disable-pip-version-check -r "$TO/src/requirements.txt" -r "$TO/src/requirements-server.txt"
    rm -rf "$TO/env"; mv "$TO/new" "$TO/env"
    # What's been changed by hand is kept.
    if [ ! -f "$TO/settings.yml" ]; then
        (umask 077; cat > "$TO/settings.yml" <<EOF
use_default_settings: true
general:
  instance_name: "Search"
search:
  formats: [html, json]     # json is for Pocket
  autocomplete: ""
server:
  secret_key: "$(od -An -tx1 -N32 /dev/urandom | tr -d ' \n')"
  limiter: false
engines:                    # besides those that it has on already
  - name: bing
    disabled: false
  - name: brave
    disabled: false
  - name: qwant
    disabled: false
  - name: yahoo
    disabled: false
EOF
        )
    fi
    cat > "$UNIT" <<EOF
[Unit]
Description=SearXNG, for Kilobyte Pocket
After=network-online.target
Wants=network-online.target

[Service]
LoadCredential=settings.yml:$TO/settings.yml
Environment=SEARXNG_SETTINGS_PATH=%d/settings.yml PYTHONPATH=$TO/src PYTHONDONTWRITEBYTECODE=1 HOME=/tmp
WorkingDirectory=$TO/src
ExecStart=$TO/env/bin/python -m granian --interface wsgi --host $where --port $PORT searx.webapp:app
DynamicUser=yes
Restart=on-failure
RestartSec=5
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
MemoryMax=1G

[Install]
WantedBy=multi-user.target
EOF
    systemctl daemon-reload
    systemctl enable -q pocket-searxng
    systemctl restart pocket-searxng
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
        sleep 1
        if wget -q -O /dev/null "http://$where:$PORT/healthz"; then
            echo
            echo "SearXNG is at            http://$where:$PORT"
            tell "http://$where:$PORT"
            [ "$where" = 127.0.0.1 ] || echo "For Kilobyte Pocket Link: put that address in its Web tab, under Your own, and keys."
            exit 0
        fi
    done
    echo; echo "It didn't start. This says why:  journalctl -u pocket-searxng -n 20"; exit 1
}
main "$@"
