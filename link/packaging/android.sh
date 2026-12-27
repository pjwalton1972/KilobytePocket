#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes the program that goes inside the Android app: android.sh VERSION NDK [TEST]. With no NDK there's only the one for 64-bit ARM.
set -e
V=$1; N=$2
cd "$(dirname "$0")/.."
make_() {
    mkdir -p "android/src/main/jniLibs/$1"
    GOOS=android GOARCH=$2 go build -trimpath -ldflags "-s -w -X main.version=$V" -o "android/src/main/jniLibs/$1/libpocketlink.so" .
}
if [ -z "$N" ]; then CGO_ENABLED=0 make_ arm64-v8a arm64; exit; fi
B="$N/toolchains/llvm/prebuilt/linux-x86_64/bin"
export CGO_ENABLED=1                         # which has it look names up in the way that the phone does
CC="$B/aarch64-linux-android28-clang" make_ arm64-v8a arm64
CC="$B/armv7a-linux-androideabi28-clang" GOARM=7 make_ armeabi-v7a arm
CC="$B/x86_64-linux-android28-clang" make_ x86_64 amd64
[ -z "$3" ] || CC="$B/x86_64-linux-android28-clang" GOOS=android GOARCH=amd64 go test -c -o "$3" ./phone          # to try in an emulator
