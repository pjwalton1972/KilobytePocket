#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes what people download: package.sh VERSION OUT [mac]. A Mac's has to be made on a Mac, as it has to be signed there.
set -e
V=$1; mkdir -p "$2"; OUT=$(cd "$2" && pwd)
cd "$(dirname "$0")/.."
go_() { CGO_ENABLED=0 GOOS=$1 GOARCH=$2 go build -trimpath -ldflags "-s -w -X main.version=$V $4" -o "$3" .; }
T=$(mktemp -d)
if [ "$3" = mac ]; then
    A="$T/Kilobyte Pocket Link.app/Contents"; mkdir -p "$A/MacOS" "$A/Resources"
    go_ darwin arm64 "$T/arm"; go_ darwin amd64 "$T/intel"
    lipo -create -output "$A/MacOS/pocketlink" "$T/arm" "$T/intel"
    cp packaging/icon.icns "$A/Resources/"; cp ../LICENSE third_party/README.md "$A/Resources/"
    cat > "$A/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Kilobyte Pocket Link</string>
<key>CFBundleIdentifier</key><string>uk.kilobyte.pocket.link</string>
<key>CFBundleExecutable</key><string>pocketlink</string>
<key>CFBundleIconFile</key><string>icon</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>$V</string>
<key>CFBundleVersion</key><string>$V</string>
<key>LSMinimumSystemVersion</key><string>12.0</string>
<key>NSHumanReadableCopyright</key><string>Copyright 2026 Pete Walton. GPL-3.0</string>
<key>NSLocalNetworkUsageDescription</key><string>So that a Psion with a WiFi modem can connect.</string>
<key>NSDownloadsFolderUsageDescription</key><string>Files from the Psion go there.</string>
</dict></plist>
P
    codesign --force --deep -s - "$T/Kilobyte Pocket Link.app"
    codesign --verify --deep --strict "$T/Kilobyte Pocket Link.app"
    ditto -c -k --keepParent "$T/Kilobyte Pocket Link.app" "$OUT/Kilobyte-Pocket-Link-Mac.zip"
else
    go_ windows amd64 "$OUT/Kilobyte-Pocket-Link-Windows.exe" "-H windowsgui"
    go_ windows arm64 "$OUT/Kilobyte-Pocket-Link-Windows-ARM.exe" "-H windowsgui"
    for p in amd64:amd64:PC arm64:arm64:ARM64 arm:armhf:ARM32; do
        go=${p%%:*}; rest=${p#*:}; deb=${rest%:*}; name=${rest#*:}
        D="$T/$deb"; mkdir -p "$D/DEBIAN" "$D/usr/bin" "$D/usr/share/applications" "$D/usr/share/icons/hicolor/scalable/apps" "$D/usr/share/doc/pocketlink"
        go_ linux "$go" "$D/usr/bin/pocketlink"
        cp page/icon.svg "$D/usr/share/icons/hicolor/scalable/apps/pocketlink.svg"
        cp ../LICENSE "$D/usr/share/doc/pocketlink/copyright"; cp third_party/README.md "$D/usr/share/doc/pocketlink/"
        printf '[Desktop Entry]\nType=Application\nName=Kilobyte Pocket Link\nComment=Files to and from a Psion Series 5mx\nExec=pocketlink\nIcon=pocketlink\nCategories=Utility;\n' > "$D/usr/share/applications/pocketlink.desktop"
        printf 'Package: pocketlink\nVersion: %s\nArchitecture: %s\nMaintainer: Pete Walton <pjwalton1972@users.noreply.github.com>\nSection: utils\nPriority: optional\nRecommends: chromium | chromium-browser | google-chrome-stable\nHomepage: https://github.com/pjwalton1972/KilobytePocket\nDescription: Looks after a Psion Series 5mx that runs Kilobyte Pocket\n Moves files to and from its card, by its serial cable or by WiFi.\n' "$V" "$deb" > "$D/DEBIAN/control"
        chmod -R go-w "$D"
        dpkg-deb --root-owner-group -b "$D" "$OUT/Kilobyte-Pocket-Link-Linux-$name.deb" >/dev/null
    done
fi
rm -rf "$T"
ls -l "$OUT"
