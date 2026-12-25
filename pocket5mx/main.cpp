// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The home screen on a bare Psion Series 5mx: the time, and what there is to use.
#include "dos.h"
#include "fat.h"
#include "hardware.h"
#include "notes.h"
#include "ui.h"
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
constexpr int SIDE = 212, ROW = 64, FIRST = 22;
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
    fill(SIDE + 8, y, W - SIDE - 16, ROW - 6, 0);
    const char* name = ""; const char* about = s;
    if (n == 0) {
        const int k = card.ready() ? noteCount() : 0;
        name = "Notes";
        if (!card.ready()) about = "Needs a card to keep them on";
        else if (!k) about = "Nothing written yet";
        else snprintf(s, sizeof s, "%d note%s, kept as text files on the card", k, k == 1 ? "" : "s");
        frame(x + 4, y + 9, 30, 38, 3); frame(x + 5, y + 10, 28, 36, 3);
        for (int i = 0; i < 5; i++) fill(x + 10, y + 17 + i * 5, i == 4 ? 10 : 18, 2, i ? 2 : 3);
    } else if (n == 1) {
        name = "DOS"; about = card.ready() ? "FreeDOS. Menu and Esc bring you back" : "Needs a card with DOS on it";
        frame(x, y + 11, 38, 30, 3); frame(x + 1, y + 12, 36, 28, 3);
        ui::text(x + 7, y + 13, ">_", BOLD);
        fill(x + 10, y + 43, 18, 3, 3);
    } else {
        name = "Set up the pen"; about = "If it doesn't land where you tap";
        for (int i = 0; i < 26; i++) fill(x + 5 + i, y + 41 - i, 4, 2, 3);
        fill(x + 3, y + 43, 4, 4, 3); fill(x + 2, y + 47, 34, 1, 2);
    }
    ui::text(x + 56, y + 6, name, BOLD);
    ui::text(x + 56, y + 27, about, TEXT, n == chosen ? 3 : 2);
    if (n == chosen) invert(SIDE + 8, y, W - SIDE - 16, ROW - 6);
}

void draw() {
    fill(0, 0, W, H, 0);
    side();
    for (int i = 0; i < 3; i++) item(i);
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

void open(int n) {
    chosen = n;
    if (n < 2 && !card.ready()) {
        findCard();
        if (!card.ready()) { ask(n ? "DOS needs a card" : "Notes needs a card", "Put a CompactFlash card in and try again.", "OK"); draw(); return; }
    }
    if (n == 0) notes(card);
    else if (n == 1) dos();
    else setUpPen();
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
    for (;;) {
        const Event e = wait();
        const int was = chosen;
        if (e.kind == Event::TICK) { if (hw::cardThere() != wasThere) { findCard(); draw(); } else side(); }
        else if (e.kind == Event::KEY) switch (e.key) {
            case UP: chosen = (chosen + 2) % 3; break;
            case DOWN: case TAB: chosen = (chosen + 1) % 3; break;
            case ENTER: case ' ': case RIGHT: open(chosen); continue;
            case GO_NOTES: case 'n': case 'N': open(0); continue;
            case 'd': case 'D': open(1); continue;
            case 'p': case 'P': open(2); continue;
        } else if (e.kind == Event::PEN && e.x >= SIDE && e.y >= FIRST && e.y < FIRST + 3 * ROW) { open((e.y - FIRST) / ROW); continue; }
        if (was != chosen) { item(was); item(chosen); }
    }
}
