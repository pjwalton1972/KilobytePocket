#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Runs the APK in an Android emulator, with pictures of what happens in shots/.
set -ex
P=uk.kilobyte.pocket
mkdir -p shots
trap 'adb logcat -d > shots/logcat.txt || true' EXIT
shot() { adb exec-out screencap -p > "shots/$1.png"; }
adb shell settings put secure immersive_mode_confirmations confirmed
adb shell settings put system accelerometer_rotation 0
adb install -r "$1"
adb shell am start -W -n $P/.MainActivity
sleep 4; shot 1-welcome
adb shell appops set $P MANAGE_EXTERNAL_STORAGE allow
adb shell am force-stop $P
adb shell am start -W -n $P/.MainActivity
sleep 6; shot 2-prompt
# type a command with a keyboard's keys, and save a file
adb shell input text "ver"; adb shell input keyevent KEYCODE_ENTER; sleep 2
adb shell "input text 'ver>saved.txt'"; adb shell input keyevent KEYCODE_ENTER; sleep 7
shot 3-typed
adb pull "/sdcard/KilobytePocket/HP 200LX/internal drive.img" drive.img
grep -aq "SAVED   TXT" drive.img
adb shell settings put system accelerometer_rotation 0
adb shell settings put system user_rotation 1
adb shell cmd window user-rotation lock 1 || adb shell wm set-user-rotation lock 1 || true
sleep 4; shot 4-landscape
adb shell settings put system user_rotation 0
adb shell cmd window user-rotation lock 0 || adb shell wm set-user-rotation lock 0 || true
sleep 3
adb shell input keyevent KEYCODE_BACK; sleep 1; shot 5-menu
adb shell input keyevent KEYCODE_BACK; sleep 1
# a zip becomes a card in A:
python3 -c "
import zipfile
with zipfile.ZipFile('hello.zip', 'w') as z: z.writestr('hello/HELLO.TXT', 'Hello from the card\r\n')"
adb push hello.zip /sdcard/KilobytePocket/hello.zip
adb shell input keyevent KEYCODE_BACK; sleep 1
adb shell input keyevent KEYCODE_DPAD_DOWN; adb shell input keyevent KEYCODE_ENTER; sleep 1
adb shell input keyevent KEYCODE_DPAD_DOWN
shot 6-browser
adb shell input keyevent KEYCODE_ENTER; sleep 4
adb shell input text "type"; adb shell input keyevent KEYCODE_SPACE; adb shell input text "a:hello.txt"; adb shell input keyevent KEYCODE_ENTER; sleep 4
shot 7-card
# touch: Shift then the Filer key gives "!", then R. Zoom follows the cursor
read W H < <(adb shell wm size | tail -1 | sed 's/.*: //; s/x/ /; s/\r//')
# a second display, as on a dual-screen handheld: the keyboard moves to it
adb shell settings put global overlay_display_devices 1240x1080/320
sleep 3
adb shell am force-stop $P; adb shell am start -W -n $P/.MainActivity
sleep 6; shot 8-two-screens
adb shell settings delete global overlay_display_devices; sleep 2
adb shell am force-stop $P; adb shell am start -W -n $P/.MainActivity; sleep 5
shift_x=$((W / 28)); shift_y=$((H - W * 76 / 100 / 14)); app_y=$((H - W * 76 / 100 * 76 / 100))
adb shell input tap $shift_x $shift_y; adb shell input tap $((W * 3 / 28)) $app_y
adb shell input tap $((W * 7 / 28)) $((H - W * 76 / 100 * 59 / 100)); sleep 1
adb shell input tap $((W * 5 / 28)) $shift_y; adb shell input tap $((W * 9 / 28)) $shift_y; sleep 2
shot 9-touch-and-zoom
adb shell pidof $P
if adb logcat -d | grep -E "FATAL EXCEPTION|Fatal signal"; then exit 1; fi
