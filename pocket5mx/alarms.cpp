// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "alarms.h"
#include "calendar.h"
#include "hardware.h"
#include "ui.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace alarms {
bool attending = false;
namespace {
using namespace ui;
constexpr uint32_t SNOOZE = 5 * 60, RINGS = 60, TRIES = 6, LATE = 60 * 60;
const calendar::Diary* diary = nullptr;
int64_t seen = -1;                                   // up to which minute they've been dealt with
int64_t planned = -1;                                // the next, in minutes
std::vector<int> which, on;
uint32_t snoozed = 0;                                // when to ring again, in seconds, or 0
std::vector<std::string> telling;                    // what it's about

void look() { planned = diary ? diary->nextAlarm(seen, which, on) : -1; }
uint32_t next() {
    uint32_t t = planned >= 0 && planned < 0xFFFFFFFF / 60 ? uint32_t(planned * 60) : 0;
    if (snoozed && (!t || snoozed < t)) t = snoozed;
    return t;
}

// Takes note of everything that's due, and says how late the last of them is.
uint32_t gather() {
    const uint32_t t = hw::clock();
    const int today = int(t / 86400);
    uint32_t late = 0;
    if (snoozed && snoozed <= t) { late = t - snoozed; snoozed = 0; } else if (!snoozed && !attending) telling.clear();
    while (planned >= 0 && planned * 60 <= t) {
        late = uint32_t(t - planned * 60);
        for (size_t i = 0; i < which.size(); i++) {
            const calendar::Entry& e = diary->entries[size_t(which[i])];
            const calendar::Date d = calendar::dateOf(on[i]);
            std::string s = on[i] == today ? "" : on[i] == today + 1 ? "Tomorrow " : std::to_string(d.day) + " " + MONTHS[d.month] + " ";
            if (e.from >= 0) s += calendar::showTime(e.from) + " ";
            if (telling.size() < 40) telling.push_back(s + e.text);
        }
        seen = planned;
        look();
    }
    return late;
}
}

void plan(const calendar::Diary& d) {
    diary = &d;
    const int64_t now = hw::clock() / 60;
    if (seen < 0 || seen > now) seen = now;
    look();
}
void forget() { seen = planned = -1; snoozed = 0; telling.clear(); }
bool due() { const uint32_t t = next(); return !attending && t && hw::clock() >= t; }

void attend() {
    static uint8_t kept[hw::LINE * hw::HEIGHT];
    memcpy(kept, hw::screen, sizeof kept);
    uint32_t late = gather();
    if (telling.empty()) return;
    attending = true;
    settle();
    constexpr int w = 460, h = 168, x = (W - w) / 2, y = (H - h) / 2, by = y + h - 36;
    static const char* const BELL[] = {"......##......", ".....####.....", "...########...", "..##########..", "..##########..", "..##########..", ".############.", ".############.", "##############", "##############", "..............", ".....####.....", "......##......"};
    bool missed = late > LATE;
    uint32_t began = hw::clock(), touched = began;
    auto draw = [&] {
        fill(x + 4, y + 4, w, h, 2); fill(x, y, w, h, 0); frame(x, y, w, h, 3); frame(x + 1, y + 1, w - 2, h - 2, 3);
        icon(x + 18, y + 15, BELL, 13);
        ui::text(x + 42, y + 10, missed ? "While you were away" : "It's time", BOLD);
        const Now n = now();
        const std::string t = calendar::showTime(n.hour * 60 + n.minute);
        ui::text(x + w - 18 - width(t, BOLD), y + 10, t, BOLD);
        const int all = int(telling.size()), fits = all > 4 ? 3 : 4;
        for (int i = 0; i < std::min(all, fits); i++) ui::text(x + 18, y + 38 + i * 22, fitted(telling[size_t(i)], w - 36));
        if (all > 4) ui::text(x + 18, y + 104, "and " + std::to_string(all - 3) + " more", TEXT, 2);
        auto button = [&](int bx, int bw, const char* s) { frame(bx, by, bw, 26, 3); ui::text(bx + (bw - width(s)) / 2, by + 1, s); };
        button(x + w - 138, 120, "Enter: stop");
        if (!missed) button(x + w - 368, 220, "Space: again in 5 minutes");
    };
    draw();
    int answer = 0;
    while (!answer) {
        const uint32_t t = hw::clock(), since = t - began;
        const bool loud = !missed && since < TRIES * SNOOZE && since % SNOOZE < RINGS;
        sounding = loud;
        if (!loud && t - touched > 30 && !hw::charging()) {
            // Nobody's there: off till the next try, or whatever's next.
            uint32_t until = next();
            const uint32_t again = missed || since / SNOOZE + 1 >= TRIES ? 0 : began + (since / SNOOZE + 1) * SNOOZE;
            if (again && (!until || again < until)) until = again;
            if (!hw::off(until)) touched = hw::clock();        // someone's here
            settle();
            draw();
            continue;
        }
        const Event e = wait();
        if (e.kind == Event::TICK) {
            const uint32_t n = next();
            if (n && hw::clock() >= n) { late = gather(); if (late <= LATE) { missed = false; began = hw::clock(); } draw(); }
            else if (hw::clock() % 60 == 0) draw();
            continue;
        }
        touched = hw::clock();
        if (touched - began < 1) continue;           // they were in the middle of typing
        if (e.kind == Event::KEY) { if (e.key == ENTER || e.key == ESC) answer = 1; else if (!missed && (e.key == ' ' || (e.key | 32) == 's')) answer = 2; }
        else if (e.kind == Event::PEN && e.y >= by - 4 && e.y < by + 30) { if (e.x >= x + w - 138) answer = 1; else if (!missed && e.x >= x + w - 368) answer = 2; }
    }
    sounding = false;
    hw::beep(0);
    if (answer == 2) snoozed = hw::clock() + SNOOZE; else telling.clear();
    memcpy(hw::screen, kept, sizeof kept);
    attending = false;
    settle();
}

void off() {
    hw::off(next());
    if (due()) attend();
}
}
