// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "buttons.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220, ROW = 27, HALF = W / 2;
const char* const NAMES[ICONS] = {"Menu", "Scissors", "Infrared", "Magnify +", "Magnify \u2013", "System", "Word", "Sheet", "Contacts", "Agenda", "Email", "Calc", "Jotter", "Extras"};
const Item DOES[] = {{"Nothing", 255}, {"Home", GO_HOME}, {"Notes", GO_NOTES}, {"Words", GO_WORDS}, {"Sheet", GO_SHEET}, {"Email", GO_MAIL}, {"Diary", GO_DIARY}, {"Contacts", GO_CONTACTS}, {"Calculator", GO_SUMS}, {"DOS", GO_DOS}, {"Web", GO_WEB}, {"Terminal", GO_TERM}, {"BBC BASIC", GO_BASIC}, {"Pascal", GO_PASCAL}, {"RetroBeeb Mini", GO_MICRO}, {"Adventures", GO_STORY}, {"My programs", GO_PROGRAMS}, {"Link", GO_LINK}, {"Set the clock", GO_CLOCK}, {"These buttons", GO_BUTTONS},
                     {"Menu", DO_MENU}, {"Cut, copy, paste", DO_CLIP}, {"Bigger text", DO_BIGGER}, {"Smaller text", DO_SMALLER}, {"Switch off", DO_OFF}};
constexpr int KINDS = int(sizeof DOES / sizeof *DOES);

int kindOf(int i) { for (int k = 1; k < KINDS; k++) if (settings.icon[i] == uint8_t(DOES[k].key - GO_HOME)) return k; return 0; }
}

int buttons() {
    int on = 0;
    auto place = [](int i, int& x, int& y) { x = i / 7 * HALF; y = TOP + 3 + i % 7 * ROW; };
    auto row = [&](int i) {
        int x, y;
        place(i, x, y);
        fill(x + 4, y, HALF - 8, ROW - 1, 0);
        ui::text(x + 14, y + 1, NAMES[i], BOLD);
        ui::text(x + 130, y + 1, DOES[kindOf(i)].label, TEXT, kindOf(i) || i == on ? 3 : 2);
        if (i == on) {
            for (int k = 0; k < 6; k++) { fill(x + 112 + k, y + 13 - k, 1, k * 2 + 1, 3); fill(x + HALF - 18 - k, y + 13 - k, 1, k * 2 + 1, 3); }
            invert(x + 4, y, HALF - 8, ROW - 1);
        }
    };
    std::string head;
    auto header = [&] {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        if (head == c) return;
        head = c;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "What the printed buttons do", BOLD);
        ui::text(W - 14 - width(head), 0, head);
        invert(0, 0, W, TOP - 1);
    };
    fill(0, 0, W, H, 0);
    header();
    fill(HALF, TOP, 1, FOOT - TOP, 2);
    fill(0, FOOT, W, 1, 2);
    ui::text(10, FOOT + 1, "Put them all back", SMALL);
    const char* f = "Left and right change what it does    B puts them all back    Esc home";
    ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
    for (int i = 0; i < ICONS; i++) row(i);
    auto turn = [&](int by) {
        const int k = (kindOf(on) + by + KINDS) % KINDS;
        settings.icon[on] = k ? uint8_t(DOES[k].key - GO_HOME) : 255;
        settingsChanged = true;
        row(on);
    };
    auto back = [&] {
        if (std::equal(USUAL, USUAL + ICONS, settings.icon)) return;
        memcpy(settings.icon, USUAL, ICONS);
        settingsChanged = true;
        for (int i = 0; i < ICONS; i++) row(i);
    };
    for (;;) {
        const Event e = wait();
        const int was = on;
        if (e.kind == Event::TICK) header();
        else if (e.kind == Event::PEN) {
            if (e.y >= FOOT) { if (e.x < 140) back(); continue; }
            const int i = (e.x >= HALF ? 7 : 0) + std::clamp((e.y - TOP - 3) / ROW, 0, 6), x = e.x % HALF;
            if (e.y < TOP) continue;
            if (i == on) turn(x < 220 ? -1 : 1);
            on = i;
        } else if (e.kind == Event::KEY) {
            if (e.key == ESC) return GO_HOME;
            if (isGo(e.key) && e.key != GO_BUTTONS) return e.key;
            switch (e.key) {
                case UP: on = (on + ICONS - 1) % ICONS; break;
                case DOWN: on = (on + 1) % ICONS; break;
                case TAB: on = (on + 7) % ICONS; break;
                case LEFT: turn(-1); break;
                case RIGHT: case ENTER: case ' ': turn(1); break;
                case 'b': case 'B': back(); break;
            }
        }
        if (was != on) { row(was); row(on); }
    }
}
