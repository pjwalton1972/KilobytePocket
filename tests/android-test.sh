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
adb shell input keyevent KEYCODE_DPAD_DOWN KEYCODE_DPAD_DOWN KEYCODE_ENTER; sleep 1
adb shell input keyevent KEYCODE_DPAD_DOWN KEYCODE_DPAD_DOWN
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
# the Jornada, with a stand-in for its ROM
python3 tests/make-test-rom.py testrom.bin && python3 -m zipfile -c testrom.zip testrom.bin
adb push testrom.zip /sdcard/Download/testrom.zip
press() { for k in "$@"; do adb shell input keyevent KEYCODE_$k; done; sleep 1; }
press BACK; press DPAD_DOWN ENTER; shot 10-computers
press DPAD_DOWN ENTER; sleep 5; shot 11-needs-rom
press ENTER; sleep 6; shot 12-jornada
adb shell input swipe $((W / 2)) $((H / 4)) $((W / 2)) $((H / 4)) 300 || true
for y in 20 25 30 35 40 45; do adb shell input tap $((W / 2)) $((H * y / 100)); done
sleep 1; shot 13-touched
press HOME; sleep 4
adb shell ls -l "/sdcard/KilobytePocket/HP\ Jornada\ 720/"
adb shell ls "/sdcard/KilobytePocket/HP\ Jornada\ 720/memory.sav"
adb shell am force-stop $P; adb shell am start -W -n $P/.MainActivity; sleep 5; shot 14-still-green
press BACK; shot 15-jornada-menu
press DPAD_DOWN DPAD_DOWN DPAD_DOWN ENTER; sleep 4    # a blank card
press BACK; press DPAD_DOWN DPAD_DOWN DPAD_DOWN DPAD_DOWN ENTER; sleep 3; shot 15-jornada-card; press BACK
adb shell "find '/sdcard/KilobytePocket/HP Jornada 720' -name '*.img' -size +30M" | grep Blank
adb shell settings put system user_rotation 1
adb shell cmd window user-rotation lock 1 || adb shell wm set-user-rotation lock 1 || true
sleep 4; shot 16-jornada-landscape
adb shell settings put system user_rotation 0
adb shell cmd window user-rotation lock 0 || adb shell wm set-user-rotation lock 0 || true
sleep 3
# the 5mx
python3 tests/make-test-rom.py psionrom.bin psion && python3 -m zipfile -c psionrom.zip psionrom.bin
adb push psionrom.zip /sdcard/Download/psionrom.zip
press BACK; press DPAD_DOWN ENTER; press DPAD_DOWN ENTER; sleep 5; shot 18-psion-needs-rom
press ENTER; sleep 6; shot 19-psion
for y in 25 30 35 40; do adb shell input tap $((W / 2)) $((H * y / 100)); done; sleep 1; shot 20-psion-touched
press HOME; sleep 3; adb shell ls "/sdcard/KilobytePocket/Psion\\ Series\\ 5mx/memory.sav"
adb shell am start -W -n $P/.MainActivity; sleep 3
adb shell settings put system user_rotation 1
adb shell cmd window user-rotation lock 1 || adb shell wm set-user-rotation lock 1 || true
sleep 4; shot 21-psion-landscape
press BACK; shot 22-psion-menu; press BACK
adb shell settings put system user_rotation 0
adb shell cmd window user-rotation lock 0 || adb shell wm set-user-rotation lock 0 || true
sleep 3
# our own system for the 5mx, which needs no ROM: a note, which has to reach the card
press BACK; press DPAD_DOWN ENTER; press DPAD_DOWN ENTER; sleep 8; shot 23-psiren
adb shell input keyevent KEYCODE_ENTER; sleep 2
adb shell input text "Hello"; adb shell input keyevent KEYCODE_ENTER; adb shell input text "from%sAndroid"; sleep 20; shot 24-notes
adb shell input keyevent KEYCODE_ESCAPE; sleep 1; adb shell input keyevent KEYCODE_ESCAPE; sleep 2
press D ENTER; sleep 2; adb shell input text "Dentist"; sleep 3; shot 25-diary
adb shell input keyevent KEYCODE_ENTER; sleep 4; shot 26-diary
adb shell input keyevent KEYCODE_ESCAPE; sleep 2; press C ENTER; sleep 2; press ENTER; sleep 1
adb shell input text "Mum"; adb shell input keyevent KEYCODE_ENTER; sleep 4; shot 27-contacts
adb shell input keyevent KEYCODE_ESCAPE; sleep 2; shot 28-home
press HOME; sleep 3
adb pull "/sdcard/KilobytePocket/Psiren/cards/Psiren card.img" psiren.img
grep -aq "HELLO   TXT" psiren.img
grep -aq "SUMMARY:Dentist" psiren.img
grep -aq "FN:Mum" psiren.img
# as it was when that was called Pocket for the 5mx: what's in its folder is still there afterwards, with the card in
adb shell am force-stop $P
adb shell "cd /sdcard/KilobytePocket && mv 'Psiren/cards/Psiren card.img' 'Psiren/cards/Pocket card.img' && mv Psiren 'Pocket for the 5mx'"
adb shell "su 0 sed -i 's/card in PSIREN/card in POCKET5MX/; s#KilobytePocket/Psiren/cards/Psiren card#KilobytePocket/Pocket for the 5mx/cards/Pocket card#; s/>PSIREN</>POCKET5MX</' /data/data/$P/shared_prefs/settings.xml" && adb shell "su 0 cat /data/data/$P/shared_prefs/settings.xml" || echo "its settings can't be changed here"
adb shell am start -W -n $P/.MainActivity; sleep 8; shot 29-renamed
adb shell ls "/sdcard/KilobytePocket/Psiren/cards/Psiren\\ card.img"
if adb shell ls /sdcard/KilobytePocket | grep "Pocket for"; then exit 1; fi
press BACK; press DPAD_DOWN ENTER; press DPAD_UP DPAD_UP DPAD_UP ENTER; sleep 6; shot 17-back-to-200lx
adb shell pidof $P
if adb logcat -d | grep -E "FATAL EXCEPTION|Fatal signal"; then exit 1; fi
