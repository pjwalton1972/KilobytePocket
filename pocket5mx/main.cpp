// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The home screen on a bare Psion Series 5mx: the time, and what there is to use.
#include "alarms.h"
#include "diary.h"
#include "dos.h"
#include "fat.h"
#include "hardware.h"
#include "notes.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/time.h>

extern "C" {
extern char end, __heap_end;
void* __dso_handle = nullptr;
void _init() {}
void _fini() {}
void* _sbrk(int n) { static char* at = &end; char* r = at; if (at + n > &__heap_end) return reinterpret_cast<void*>(-1); at += n; return r; }
int _gettimeofday(timeval* t, void*) { t->tv_sec = time_t(hw::clock()) + 946684800; t->tv_usec = 0; return 0; }
void _exit(int) { for (;;) hw::rest(); }
int _kill(int, int) { return -1; }
int _getpid() { return 1; }
int _write(int, const char*, int n) { return n; }
int _read(int, char*, int) { return 0; }
int _close(int) { return -1; }
int _lseek(int, int, int) { return 0; }
int _fstat(int, void*) { return -1; }
int _isatty(int) { return 1; }
}

namespace {
using namespace ui;
Fat card;
DiaryFile dates(card);
enum { NOTES, DIARY, PC, CLOCK_PAGE, PEN_PAGE, ITEMS };
constexpr int SIDE = 212, ROW = 45, FIRST = 8;
constexpr int FIRST_YEAR = 2026, LAST_YEAR = 2079;
int chosen = 0;
char freeText[48] = "";

bool sector(uint32_t n, uint8_t* p, bool write) {
    if (hw::cardSector(n, p, write)) return true;
    // It may have been out and in again: only go on if it's the same size.
    const uint32_t was = hw::cardSectors();
    return hw::cardStart() && hw::cardSectors() == was && hw::cardSector(n, p, write);
}

void put32(std::string& s, int32_t v) { for (int i = 0; i < 4; i++) s += char(uint32_t(v) >> i * 8); }
int32_t get32(const std::string& s, size_t at) { uint32_t v = 0; for (size_t i = 0; i < 4; i++) v |= uint32_t(uint8_t(s[at + i])) << i * 8; return int32_t(v); }

bool wasThere = false;
void findCard() {
    wasThere = hw::cardThere();
    freeText[0] = 0;
    if (!hw::cardStart()) { card.mount(sector); snprintf(freeText, sizeof freeText, "No card"); return; }
    if (!card.mount(sector)) { snprintf(freeText, sizeof freeText, "This card can't be read"); return; }
    const unsigned long k = card.freeKB();
    if (k >= 10240) snprintf(freeText, sizeof freeText, "%lu MB free on the card", k / 1024);
    else snprintf(freeText, sizeof freeText, "%lu KB free on the card", k);
    dates.load();
    alarms::plan(dates.diary);
    std::string s;
    if (card.read("", "POCKET.PEN", s, 16) && s.size() == 16) pen = {get32(s, 0), get32(s, 4), get32(s, 8), get32(s, 12)};
}

int noteCount() {
    std::vector<Fat::Entry> l;
    card.list("NOTES", l);
    int n = 0;
    for (auto& f : l) n += f.name.size() > 4 && f.name.substr(f.name.size() - 4) == ".TXT";
    return n;
}

void side() {
    static int was = -1;
    const Now t = now();
    char s[48];
    if (was == t.minute && !(hw::screen[4] == 0)) return;
    was = t.minute;
    fill(0, 0, SIDE, H, 0);
    snprintf(s, sizeof s, "%02d:%02d", t.hour, t.minute);
    ui::text((SIDE - width(s, CLOCK)) / 2, 30, s, CLOCK);
    ui::text((SIDE - width(DAYS[t.weekday], BOLD)) / 2, 112, DAYS[t.weekday], BOLD);
    snprintf(s, sizeof s, "%d %s %d", t.day, MONTHS[t.month], t.year);
    ui::text((SIDE - width(s)) / 2, 134, s);
    ui::text((SIDE - width(freeText, SMALL)) / 2, 198, freeText, SMALL);
    const char* power = hw::charging() ? "On the mains" : "On batteries";
    ui::text((SIDE - width(power, SMALL)) / 2, 214, power, SMALL);
    invert(0, 0, SIDE, H);
}

void item(int n) {
    const int y = FIRST + n * ROW, x = SIDE + 24;
    char s[64];
    fill(SIDE + 8, y, W - SIDE - 16, ROW - 1, 0);
    const char* name = ""; const char* about = s;
    std::string next;
    if (n == NOTES) {
        const int k = card.ready() ? noteCount() : 0;
        name = "Notes";
        if (!card.ready()) about = "Needs a card to keep them on";
        else if (!k) about = "Nothing written yet";
        else snprintf(s, sizeof s, "%d note%s, kept as text files on the card", k, k == 1 ? "" : "s");
        frame(x + 4, y + 3, 30, 38, 3); frame(x + 5, y + 4, 28, 36, 3);
        for (int i = 0; i < 5; i++) fill(x + 10, y + 11 + i * 5, i == 4 ? 10 : 18, 2, i ? 2 : 3);
    } else if (n == DIARY) {
        name = "Diary";
        if (card.ready()) next = dates.coming();
        about = !card.ready() ? "Needs a card to keep it on" : next.empty() ? "Nothing coming up" : (next = fitted(next, W - x - 80)).c_str();
        frame(x + 1, y + 6, 36, 33, 3); fill(x + 2, y + 7, 34, 8, 3);
        fill(x + 9, y + 2, 3, 7, 3); fill(x + 26, y + 2, 3, 7, 3);
        for (int j = 0; j < 3; j++) for (int i = 0; i < 4; i++) fill(x + 7 + i * 7, y + 19 + j * 6, 4, 3, i == 2 && j == 1 ? 3 : 2);
    } else if (n == PC) {
        name = "DOS"; about = card.ready() ? "FreeDOS. Menu and Esc bring you back" : "Needs a card with DOS on it";
        frame(x, y + 4, 38, 30, 3); frame(x + 1, y + 5, 36, 28, 3);
        ui::text(x + 7, y + 6, ">_", BOLD);
        fill(x + 10, y + 37, 18, 3, 3);
    } else if (n == CLOCK_PAGE) {
        name = "Set the clock"; about = "The time and the date";
        for (int j = -18; j <= 18; j++) for (int i = -18; i <= 18; i++) if (const int r = i * i + j * j; r <= 324 && r >= 256) fill(x + 19 + i, y + 22 + j, 1, 1, 3);
        fill(x + 18, y + 10, 2, 13, 3); fill(x + 18, y + 21, 10, 2, 3);
    } else {
        name = "Set up the pen"; about = "If it doesn't land where you tap";
        for (int i = 0; i < 26; i++) fill(x + 5 + i, y + 34 - i, 4, 2, 3);
        fill(x + 3, y + 36, 4, 4, 3); fill(x + 2, y + 41, 34, 1, 2);
    }
    ui::text(x + 56, y, name, BOLD);
    ui::text(x + 56, y + 20, about, TEXT, n == chosen ? 3 : 2);
    if (n == chosen) invert(SIDE + 8, y, W - SIDE - 16, ROW - 1);
}

void draw() {
    fill(0, 0, W, H, 0);
    side();
    for (int i = 0; i < ITEMS; i++) item(i);
}

void setUpPen() {
    static const int AT[2][2] = {{40, 40}, {600, 200}};
    int x[2], y[2];
    for (int i = 0; i < 2; i++) {
        fill(0, 0, W, H, 0);
        const char* s = i ? "And this one" : "Tap the middle of the cross";
        ui::text((W - width(s, BOLD)) / 2, 96, s, BOLD);
        ui::text((W - width("Esc leaves it as it was", SMALL)) / 2, 122, "Esc leaves it as it was", SMALL, 2);
        fill(AT[i][0] - 12, AT[i][1], 25, 1, 3); fill(AT[i][0], AT[i][1] - 12, 1, 25, 3);
        if (!rawTap(x[i], y[i])) return;
    }
    const int dx = x[1] - x[0], dy = y[1] - y[0];
    if (abs(dx) < 500 || abs(dy) < 500) { ask("That didn't work", "The two taps were too close together. Try again.", "OK"); return; }
    Pen p;
    p.xs = int32_t(int64_t(AT[1][0] - AT[0][0]) * 65536 / dx); p.ys = int32_t(int64_t(AT[1][1] - AT[0][1]) * 65536 / dy);
    p.x0 = int32_t(x[0] - int64_t(AT[0][0]) * 65536 / p.xs); p.y0 = int32_t(y[0] - int64_t(AT[0][1]) * 65536 / p.ys);
    pen = p;
    std::string s;
    for (int32_t v : {p.x0, p.y0, p.xs, p.ys}) put32(s, v);
    if (card.ready()) card.write("", "POCKET.PEN", s, now().dos);
}

void setTheClock() {
    const Now t = now();
    int v[5] = {t.hour, t.minute, t.day, t.month, t.year}, on = 0;
    if (v[4] < FIRST_YEAR || v[4] > LAST_YEAR) { v[4] = FIRST_YEAR; }
    static const int X[5] = {92, 172, 268, 336, 476}, WIDE[5] = {60, 60, 56, 128, 72};
    auto draw = [&] {
        fill(0, 0, W, H, 0);
        ui::text((W - width("Set the clock", BOLD)) / 2, 34, "Set the clock", BOLD);
        for (int i = 0; i < 5; i++) {
            char s[16];
            snprintf(s, sizeof s, i < 2 ? "%02d" : "%d", v[i]);
            const char* p = i == 3 ? MONTHS[v[3]] : s;
            const int mid = X[i] + WIDE[i] / 2;
            frame(X[i], 96, WIDE[i], 32, 3);
            ui::text(mid - width(p, BOLD) / 2, 101, p, BOLD);
            if (i == on) invert(X[i], 96, WIDE[i], 32);
            for (int k = 0; k < 7; k++) { fill(mid - k, 80 + k, k * 2 + 1, 1, i == on ? 3 : 2); fill(mid - k, 143 - k, k * 2 + 1, 1, i == on ? 3 : 2); }
        }
        ui::text(158, 100, ":", BOLD);
        const char* s = "Left and right to choose, up and down to change. Enter sets it";
        ui::text((W - width(s, SMALL)) / 2, 176, s, SMALL, 2);
        frame((W - 110) / 2, 200, 110, 26, 3);
        ui::text((W - width("Set it")) / 2, 202, "Set it");
    };
    auto change = [&](int by) {
        static const int LOW[5] = {0, 0, 1, 0, FIRST_YEAR}, HIGH[5] = {23, 59, 0, 11, LAST_YEAR};
        const int high = on == 2 ? calendar::daysIn(v[4], v[3]) : HIGH[on];
        v[on] += by;
        if (v[on] > high) v[on] = LOW[on];
        if (v[on] < LOW[on]) v[on] = high;
        v[2] = std::min(v[2], calendar::daysIn(v[4], v[3]));
    };
    for (;;) {
        draw();
        Event e = wait();
        while (e.kind == Event::TICK) e = wait();
        bool set = false;
        if (e.kind == Event::KEY) switch (e.key) {
            case ESC: case GO_HOME: return;
            case LEFT: on = (on + 4) % 5; break;
            case RIGHT: case TAB: on = (on + 1) % 5; break;
            case UP: change(1); break;
            case DOWN: change(-1); break;
            case ENTER: set = true; break;
        } else if (e.kind == Event::PEN) {
            for (int i = 0; i < 5; i++) if (e.x >= X[i] - 6 && e.x < X[i] + WIDE[i] + 6 && e.y >= 70 && e.y < 154) { on = i; if (e.y < 96) change(1); else if (e.y >= 128) change(-1); }
            set = e.y >= 194 && e.x > 240 && e.x < 400;
        }
        if (!set) continue;
        uint32_t days = 0;
        for (int y = 2000; y < v[4]; y++) days += y % 4 ? 365 : 366;
        for (int m = 0; m < v[3]; m++) days += uint32_t(calendar::daysIn(v[4], m));
        alarms::forget();
        hw::setClock((days + uint32_t(v[2]) - 1) * 86400 + uint32_t(v[0]) * 3600 + uint32_t(v[1]) * 60);
        alarms::plan(dates.diary);
        return;
    }
}

void open(int n) {
    for (;;) {
    chosen = n;
    if (n <= PC && !card.ready()) {
        findCard();
        if (!card.ready()) { ask(n == PC ? "DOS needs a card" : n == DIARY ? "The diary needs a card" : "Notes needs a card", "Put a CompactFlash card in and try again.", "OK"); draw(); return; }
    }
    int then = GO_HOME;
    if (n == NOTES) then = notes(card);
    else if (n == DIARY) then = diary(dates);
    else if (n == PC) dos();
    else if (n == CLOCK_PAGE) setTheClock();
    else setUpPen();
    if (then == GO_NOTES || then == GO_DIARY) { n = then == GO_NOTES ? NOTES : DIARY; continue; }
    break;
    }
    findCard();
    settle();
    draw();
}
}

int main() {
    hw::start();
    findCard();
    settle();
    draw();
    // Some versions of EPOC count from somewhere else, and a flat backup battery means starting again.
    if (const int y = now().year; y < FIRST_YEAR || y > LAST_YEAR) { open(CLOCK_PAGE); chosen = 0; draw(); }
    for (;;) {
        const Event e = wait();
        const int was = chosen;
        if (e.kind == Event::TICK) { if (hw::cardThere() != wasThere) { findCard(); draw(); } else side(); }
        else if (e.kind == Event::KEY) switch (e.key) {
            case UP: chosen = (chosen + ITEMS - 1) % ITEMS; break;
            case DOWN: case TAB: chosen = (chosen + 1) % ITEMS; break;
            case ENTER: case ' ': case RIGHT: open(chosen); continue;
            case GO_NOTES: case 'n': case 'N': open(NOTES); continue;
            case GO_DIARY: case 'a': case 'A': open(DIARY); continue;
            case 'd': case 'D': open(PC); continue;
            case 'c': case 'C': open(CLOCK_PAGE); continue;
            case 'p': case 'P': open(PEN_PAGE); continue;
        } else if (e.kind == Event::PEN && e.x >= SIDE && e.y >= FIRST && e.y < FIRST + ITEMS * ROW) { open((e.y - FIRST) / ROW); continue; }
        if (was != chosen) { item(was); item(chosen); }
    }
}
