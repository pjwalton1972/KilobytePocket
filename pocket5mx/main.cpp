// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The home screen on a bare Psion Series 5mx: the time, and what there is to use.
#include "alarms.h"
#include "../core/extras.h"
#include "bbc.h"
#include "buttons.h"
#include "contacts.h"
#include "diary.h"
#include "disks.h"
#include "dos.h"
#include "drives5mx.h"
#include "fat.h"
#include "hardware.h"
#include "linked.h"
#include "mail.h"
#include "micro.h"
#include "notes.h"
#include "pascal.h"
#include "programs.h"
#include "random.h"
#include "share.h"
#include "sheet.h"
#include "sums.h"
#include "tales.h"
#include "term.h"
#include "ui.h"
#include "web.h"
#include "words.h"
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
Fat card, pocketPart;                            // the part for files, and Pocket's own if it has one
Fat& own() { return pocketPart.ready() ? pocketPart : card; }
DiaryFile dates(card);
enum { NOTES, DIARY, PEOPLE, MAIL, WORDS, SHEET, WEB, TERM, SUMS, BASIC, PASCAL, PC, MINE, MICRO, STORY, ITEMS, SET_UP = ITEMS, LINK, ALL, CLOCK_PAGE = ALL, PEN_PAGE, SERVER_PAGE, BUTTONS, SPACE_PAGE, PLACES };
const char* const NAMES[ALL] = {"Notes", "Diary", "Contacts", "Email", "Words", "Sheet", "Web", "Terminal", "Calculator", "BBC BASIC", "Pascal", "DOS", "Programs", "RetroBeeb Mini", "Adventures", "Set up", "Link"};
constexpr int GOES[PLACES] = {GO_NOTES, GO_DIARY, GO_CONTACTS, GO_MAIL, GO_WORDS, GO_SHEET, GO_WEB, GO_TERM, GO_SUMS, GO_BASIC, GO_PASCAL, GO_DOS, GO_PROGRAMS, GO_MICRO, GO_STORY, -1, GO_LINK, GO_CLOCK, -1, -1, GO_BUTTONS, -1};
constexpr int SIDE = 184, COLUMNS = 3, ROWS = 3, PAGE = COLUMNS * ROWS, ROW = 70, FIRST = 2, STRIP = FIRST + ROWS * ROW + 1, ACROSS = (W - SIDE - 6) / COLUMNS;
constexpr int FIRST_YEAR = 2026, LAST_YEAR = 2079;
int chosen = 0, page = 0;                            // of the home screen's two: everyday things, and then programming and programs
char freeText[48] = "";
std::string itsDos;                                  // what DOS starts from, if it isn't FreeDOS

bool sector(uint32_t n, uint8_t* p, bool write) {
    poll();
    if (hw::cardSector(n, p, write)) return true;
    // It may have been out and in again: only go on if it's the same size.
    const uint32_t was = hw::cardSectors();
    return hw::cardStart() && hw::cardSectors() == was && hw::cardSector(n, p, write);
}

void put32(std::string& s, int32_t v) { for (int i = 0; i < 4; i++) s += char(uint32_t(v) >> i * 8); }
int32_t get32(const std::string& s, size_t at) { uint32_t v = 0; for (size_t i = 0; i < 4; i++) v |= uint32_t(uint8_t(s[at + i])) << i * 8; return int32_t(v); }

constexpr char MARK[4] = {'K', 'P', 'S', 'C'};
bool wasThere = false;
void findCard() {
    wasThere = hw::cardThere();
    freeText[0] = 0;
    if (!hw::cardStart()) { disks::find(pocketPart, card, sector); snprintf(freeText, sizeof freeText, "No card"); return; }
    disks::find(pocketPart, card, sector);
    if (!card.ready()) { snprintf(freeText, sizeof freeText, "This card can't be read"); return; }
    const unsigned long k = card.freeKB();
    if (k >= 10240) snprintf(freeText, sizeof freeText, "%lu MB free on the card", k / 1024);
    else snprintf(freeText, sizeof freeText, "%lu KB free on the card", k);
    Linked::own = card.ready() ? &own() : nullptr;
    Linked::files = &card;
    dates.load();
    alarms::plan(dates.diary);
    Drives d;
    d.load(own());
    itsDos = d.hard.substr(0, d.hard.rfind('.'));
    std::string s;
    if (!settingsChanged && own().read("", "POCKET.SET", s, 64) && s.size() > sizeof MARK + ICONS && s.size() <= sizeof MARK + ICONS + 4 && !memcmp(s.data(), MARK, 3)) {
        const bool older = s[3] == '1';              // from before there was the web, which had nothing on Infrared
        for (int i = 0; i < ICONS; i++) { uint8_t v = uint8_t(s[sizeof MARK + size_t(i)]); if (older && v != 255 && v >= GO_WEB - GO_HOME) v++; if (older && v == 255 && i == 2) v = GO_WEB - GO_HOME; if (s[3] < '3' && v != 255 && v >= GO_TERM - GO_HOME) v++; if (s[3] < '4' && v != 255 && v >= GO_WORDS - GO_HOME) v += 2; if (s[3] < '4' && i == 6 && v == GO_NOTES - GO_HOME) v = GO_WORDS - GO_HOME; if (s[3] < '5' && i == 7 && v == 255) v = GO_SHEET - GO_HOME; if (s[3] < '6' && v != 255 && v >= GO_MAIL - GO_HOME) v++; if (s[3] < '6' && i == 10 && v == 255) v = GO_MAIL - GO_HOME; if (s[3] < '7' && v != 255 && v >= GO_BASIC - GO_HOME) v++; if (s[3] < '8' && v != 255 && v >= GO_PROGRAMS - GO_HOME) v++; if (s[3] < '9' && v != 255 && v >= GO_LINK - GO_HOME) v++; if (s[3] < 'A' && v != 255 && v >= GO_PASCAL - GO_HOME) v++; if (s[3] < 'B' && v != 255 && v >= GO_MICRO - GO_HOME) v++; if (s[3] < 'C' && v != 255 && v >= GO_STORY - GO_HOME) v++; settings.icon[i] = v < DO_END - GO_HOME ? v : 255; }
        settings.size = std::min<uint8_t>(uint8_t(s[sizeof MARK + ICONS]), 3);
        auto more = [&](size_t n, uint8_t usual) { return s.size() > sizeof MARK + ICONS + n ? uint8_t(s[sizeof MARK + ICONS + n]) : usual; };
        settings.spelling = more(1, 1); settings.basicCaps = more(2, 0); settings.asked = more(3, 0);
    }
    if (own().read("", "POCKET.PEN", s, 16) && s.size() == 16) pen = {get32(s, 0), get32(s, 4), get32(s, 8), get32(s, 12)};
}

void keepSettings() {
    if (!settingsChanged || !card.ready()) return;
    std::string s(MARK, sizeof MARK);
    for (uint8_t i : settings.icon) s += char(i);
    s += char(settings.size); s += char(settings.spelling); s += char(settings.basicCaps); s += char(settings.asked);
    if (own().write("", "POCKET.SET", s, now().dos)) settingsChanged = false;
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
    static int onIt = 0;
    if (was == t.minute && onIt == std::max(chosen, int(ITEMS) - 1) && !(hw::screen[4] == 0)) return;
    was = t.minute; onIt = std::max(chosen, int(ITEMS) - 1);
    fill(0, 0, SIDE, H, 0);
    snprintf(s, sizeof s, "%02d:%02d", t.hour, t.minute);
    ui::text((SIDE - width(s, CLOCK)) / 2, 30, s, CLOCK);
    ui::text((SIDE - width(DAYS[t.weekday], BOLD)) / 2, 112, DAYS[t.weekday], BOLD);
    snprintf(s, sizeof s, "%d %s %d", t.day, MONTHS[t.month], t.year);
    ui::text((SIDE - width(s)) / 2, 134, s);
    ui::text((SIDE - width(freeText, SMALL)) / 2, 198, freeText, SMALL);
    const char* power = hw::charging() ? "On the mains" : "On batteries";
    ui::text((SIDE - width(power, SMALL)) / 2, 214, power, SMALL);
    for (int i = 0; i < 2; i++) {
        const int x = 14 + i * 82;
        frame(x, 164, 74, 22, 3);
        ui::text(x + (74 - width(NAMES[SET_UP + i], SMALL)) / 2, 165, NAMES[SET_UP + i], SMALL);
        if (chosen == SET_UP + i) invert(x + 1, 165, 72, 20);
    }
    invert(0, 0, SIDE, H);
}

void item(int n) {
    if (n >= ITEMS) { side(); return; }
    if (n / PAGE != page) return;
    const int left = SIDE + 4 + n % COLUMNS * ACROSS, top = FIRST + n % PAGE / COLUMNS * ROW, y = top + 7, x = left + 7, w = ACROSS - 2, h = ROW - 1;       // y: the pictures were drawn for taller ones
    fill(left, top, w, h, 0);
    std::string about;
    switch (n) {
        case NOTES: {
            const int k = card.ready() ? noteCount() : 0;
            about = !card.ready() ? "Needs a card" : !k ? "Nothing written yet" : std::to_string(k) + (k == 1 ? " note" : " notes");
            frame(x + 4, y + 8, 30, 38, 3); frame(x + 5, y + 9, 28, 36, 3);
            for (int i = 0; i < 5; i++) fill(x + 10, y + 16 + i * 5, i == 4 ? 10 : 18, 2, i ? 2 : 3);
            break;
        }
        case DIARY:
            if (card.ready()) about = dates.coming();
            about = !card.ready() ? "Needs a card" : about.empty() ? "Nothing coming up" : about;
            frame(x + 1, y + 11, 36, 33, 3); fill(x + 2, y + 12, 34, 8, 3);
            fill(x + 9, y + 7, 3, 7, 3); fill(x + 26, y + 7, 3, 7, 3);
            for (int j = 0; j < 3; j++) for (int i = 0; i < 4; i++) fill(x + 7 + i * 7, y + 24 + j * 6, 4, 3, i == 2 && j == 1 ? 3 : 2);
            break;
        case PEOPLE:
            about = card.ready() ? "Names and numbers" : "Needs a card";
            frame(x + 1, y + 11, 36, 32, 3); frame(x + 2, y + 12, 34, 30, 3);
            for (int j = -5; j <= 5; j++) for (int i = -5; i <= 5; i++) if (i * i + j * j <= 25) fill(x + 13 + i, y + 21 + j, 1, 1, 3);
            for (int j = 0; j < 8; j++) fill(x + 13 - 3 - j / 2, y + 29 + j, 7 + j / 2 * 2, 1, 3);
            for (int j = 0; j < 4; j++) fill(x + 24, y + 19 + j * 5, 9, 2, 2);
            break;
        case SUMS:
            about = "Sums and percentages";
            frame(x + 5, y + 7, 28, 40, 3); frame(x + 6, y + 8, 26, 38, 3);
            fill(x + 10, y + 12, 18, 8, 3);
            for (int j = 0; j < 4; j++) for (int i = 0; i < 3; i++) fill(x + 10 + i * 7, y + 24 + j * 5, 4, 3, i == 2 ? 3 : 2);
            break;
        case WORDS:
            about = card.ready() ? "A word processor" : "Needs a card";
            frame(x + 4, y + 8, 30, 38, 3); frame(x + 5, y + 9, 28, 36, 3);
            ui::text(x + 9, y + 9, "W", BOLD);
            for (int i = 0; i < 3; i++) fill(x + 10, y + 30 + i * 5, i == 2 ? 10 : 18, 2, i ? 2 : 3);
            break;
        case SHEET:
            about = card.ready() ? "A spreadsheet" : "Needs a card";
            frame(x + 1, y + 9, 36, 36, 3); fill(x + 2, y + 10, 34, 7, 3); fill(x + 2, y + 17, 7, 27, 2);
            for (int k = 0; k < 3; k++) { fill(x + 2, y + 23 + k * 7, 34, 1, 3); fill(x + 9 + k * 9, y + 17, 1, 27, 3); }
            break;
        case MAIL:
            about = card.ready() ? mailSummary(card) : "Needs a card";
            frame(x, y + 11, 38, 28, 3); frame(x + 1, y + 12, 36, 26, 3);
            for (int k = 0; k < 17; k++) { fill(x + 2 + k, y + 13 + k * 14 / 17, 2, 2, 3); fill(x + 34 - k, y + 13 + k * 14 / 17, 2, 2, 3); }
            break;
        case PC:
            about = !card.ready() ? "Needs a card" : itsDos.empty() ? "FreeDOS" : itsDos;
            frame(x, y + 9, 38, 30, 3); frame(x + 1, y + 10, 36, 28, 3);
            ui::text(x + 7, y + 11, ">_", BOLD);
            fill(x + 10, y + 42, 18, 3, 3);
            break;
        case MINE: {
            const size_t k = card.ready() ? shortcuts(own()).size() : 0;
            about = !card.ready() ? "Needs a card" : !k ? "Yours, a tap away" : std::to_string(k) + (k == 1 ? " shortcut" : " shortcuts");
            for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) { frame(x + 1 + i * 19, y + 9 + j * 19, 17, 17, 3); frame(x + 2 + i * 19, y + 10 + j * 19, 15, 15, 3); fill(x + 6 + i * 19, y + 14 + j * 19, 7, 7, i == j ? 3 : 2); }
            break;
        }
        case BASIC: case PASCAL:
            about = !card.ready() ? "Needs a card" : n == BASIC ? "Acorn's own, for ARM" : "Made into ARM code";
            frame(x + 1, y + 8, 36, 37, 3); frame(x + 2, y + 9, 34, 35, 3);
            if (n == BASIC) { ui::text(x + 9, y + 7, "10", SMALL); ui::text(x + 9, y + 24, "20", SMALL); fill(x + 26, y + 16, 7, 2, 2); fill(x + 26, y + 33, 5, 2, 2); }
            else ui::text(x + 1 + (36 - width("{ }", BOLD)) / 2, y + 14, "{ }", BOLD);
            break;
        case MICRO:                                  // one from the front: its keys, with the ten for functions along the top
            about = card.ready() ? "A Model B, and discs" : "Needs a card";
            frame(x, y + 10, 38, 33, 3); frame(x + 1, y + 11, 36, 31, 3);
            fill(x + 5, y + 15, 28, 4, 2);
            fill(x + 4, y + 22, 30, 4, 3);
            for (int j = 0; j < 3; j++) for (int i = 0; i < 7; i++) fill(x + 4 + i * 4 + j, y + 28 + j * 4, 3, 3, 3);
            break;
        case STORY:                                  // which way to go
            about = card.ready() ? "Games made of words" : "Needs a card";
            for (int k = 0; k < 17; k++) { const int half = k / 4; fill(x + 19 - half, y + 9 + k, half * 2 + 1, 1, 3); fill(x + 19 - half, y + 45 - k, half * 2 + 1, 1, 2); fill(x + 1 + k, y + 27 - half, 1, half * 2 + 1, 2); fill(x + 37 - k, y + 27 - half, 1, half * 2 + 1, 2); }
            break;
        case TERM:
            about = card.ready() ? "SSH, telnet, serial" : "Needs a card";
            fill(x, y + 8, 38, 27, 3); fill(x + 3, y + 11, 32, 21, 0);        // a screen with something in it, and a keyboard
            for (int k = 0; k < 4; k++) { fill(x + 7 + k, y + 15 + k, 2, 1, 3); fill(x + 7 + k, y + 21 - k, 2, 1, 3); }
            fill(x + 14, y + 22, 9, 2, 3); fill(x + 7, y + 27, 14, 1, 2);
            fill(x + 3, y + 38, 32, 7, 3); for (int k = 0; k < 7; k++) fill(x + 6 + k * 4, y + 40, 2, 3, 0);
            break;
        case WEB:
            about = card.ready() ? "By cable or WiFi" : "Needs a card";
            for (int j = -18; j <= 18; j++) for (int i = -18; i <= 18; i++) {
                const int r = i * i + j * j, wide = i * i * 5 + j * j;
                if (r > 324) continue;
                if (r >= 272 || (wide <= 324 && wide >= 224)) fill(x + 19 + i, y + 27 + j, 1, 1, 3);
                else if (!i || !j || j == 9 || j == -9) fill(x + 19 + i, y + 27 + j, 1, 1, 2);
            }
            break;
        default: break;
    }
    // What it's about can take two lines.
    const int room = w - 54;
    size_t cut = about.size();
    while (cut && width(about.substr(0, cut), SMALL) > room) cut = about.rfind(' ', cut - 1) == std::string::npos ? 0 : about.rfind(' ', cut - 1);
    const bool two = cut && cut < about.size();
    const bool wide = width(NAMES[n], BOLD) > 102;       // that's all there's room for
    ui::text(x + 45, y + (two ? 1 : 9) + (wide ? 3 : 0), NAMES[n], wide ? SMALL : BOLD);
    ui::text(x + 45, y + (two ? 20 : 29), two ? about.substr(0, cut) : fitted(about, room, SMALL), SMALL, n == chosen ? 3 : 2);
    if (two) ui::text(x + 45, y + 36, fitted(about.substr(cut + 1), room, SMALL), SMALL, n == chosen ? 3 : 2);
    if (n == chosen) invert(left, top, w, h);
}

void draw() {
    fill(0, 0, W, H, 0);
    if (chosen < ITEMS) page = chosen / PAGE;
    side();
    for (int i = 0; i < ITEMS; i++) item(i);
    // Which page this is, and an arrow to the other.
    fill(SIDE + 8, STRIP, W - SIDE - 16, 1, 2);
    for (int i = 0; i < 2; i++) { const int x = SIDE + (W - SIDE) / 2 - 11 + i * 14; frame(x, STRIP + 9, 8, 8, 3); if (i == page) fill(x, STRIP + 9, 8, 8, 3); }
    const char* to = page ? "Everyday" : "More";
    const int x = page ? SIDE + 14 : W - 22;
    for (int k = 0; k < 7; k++) fill(page ? x + k : x + 6 - k, STRIP + 13 - k, 1, k * 2 + 1, 3);
    ui::text(page ? x + 14 : x - 8 - width(to, SMALL), STRIP + 3, to, SMALL);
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
    if (card.ready()) own().write("", "POCKET.PEN", s, now().dos);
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

// A card from before there was a serial port hasn't got what goes with it.
void extras() {
    std::vector<Fat::Entry> there;
    if (!card.list("", there)) return;
    auto lacks = [&](const char* name) { return std::none_of(there.begin(), there.end(), [&](const Fat::Entry& f) { return f.name == name; }); };
    auto add = [&](const char* name, const char* p, size_t n) { if (lacks(name)) card.write("", name, std::string(p, n), now().dos); };
    if (lacks(DISKS)) card.makeFolder(DISKS, now().dos);
    if (std::string s; pocketPart.ready() && lacks("COMMAND.COM")) for (const char* n : {"COMMAND.COM", "CONFIG.SYS", "AUTOEXEC.BAT"}) if (pocketPart.read("", n, s)) add(n, s.data(), s.size());
    add("TERM.COM", reinterpret_cast<const char*>(TERM_COM), sizeof TERM_COM);
    add("NET.BAT", NET_BAT, sizeof NET_BAT - 1);
    add("MTCP.CFG", MTCP_CFG, sizeof MTCP_CFG - 1);
}

// A card that's just been written has Pocket in a small part at the start, and nothing in the rest of it.
void useSpace(bool asked) {
    const Fat::Part p = !card.ready() || pocketPart.ready() ? Fat::Part{} : disks::spare(sector, hw::cardSectors());
    std::string s;
    if (!p.count || !card.read("", "POCKET.EXE", s, 1)) { if (asked) ask("There's no space to add", "All of the card is in use, or it isn't one that Pocket was put on.", "OK"); return; }
    if (!asked && settings.asked) return;
    const uint32_t mb = p.count >> 11;
    const std::string size = mb < 1024 ? std::to_string(mb) + " MB" : std::to_string(mb / 1024) + "." + std::to_string(mb % 1024 * 10 / 1024) + " GB";
    settings.asked = 1; settingsChanged = true;
    uint32_t most = disks::MOST;
    if (p.count > disks::SIXTEEN) {
        const int k = ask("There's " + size + " free on this card", "Get it ready for your files? Pocket, FreeDOS and Windows can use all of it. MS-DOS can only see it if it's 2 GB or less.", "All of it", "Only 2 GB", 0);
        if (k < 0) return;
        if (k == 1) most = disks::SIXTEEN;
    } else if (ask("There's " + size + " free on this card", "Get it ready for your files? What you have already moves there, and Pocket keeps a small part to itself.", "Yes", "Not now", 0) != 0) return;
    fill(0, 0, W, H, 0);
    for (int i = 0; i < 2; i++) { const char* t = i ? "It may take a few minutes. Leave the card in." : "Getting the card ready\u2026"; ui::text((W - width(t, i ? SMALL : BOLD)) / 2, 96 + i * 30, t, i ? SMALL : BOLD); }
    keepSettings();
    if (!disks::divide(card, pocketPart, sector, hw::cardSectors(), most, now().dos)) ask("That didn't work", "The card is as it was, with everything still on it.", "OK");
    findCard();
}

int basic(const char* run) {                             // its Caps Lock is its own
    const bool was = caps;
    caps = settings.basicCaps;
    const int then = bbc(card, run);
    if (caps != bool(settings.basicCaps)) { settings.basicCaps = caps; settingsChanged = true; }
    caps = was;
    return then;
}

void open(int n) {
    for (;;) {
        if (n < ALL) chosen = n;
        if ((n == NOTES || n == MAIL || n == WORDS || n == SHEET || n == DIARY || n == PEOPLE || n == PC || n == MINE || n == LINK || n == WEB || n == TERM || n == BASIC || n == PASCAL || n == MICRO || n == STORY || n == SERVER_PAGE || n == SPACE_PAGE) && !card.ready()) {
            findCard();
            if (!card.ready()) { ask(std::string(n >= ALL ? "This" : NAMES[n]) + (n == PEOPLE || n == NOTES ? " need a card" : " needs a card"), "Put a CompactFlash card in and try again.", "OK"); draw(); return; }
        }
        int then = GO_HOME;
        switch (n) {
            case NOTES: then = notes(card); break;
            case DIARY: then = diary(dates); break;
            case WORDS: then = words(card); break;
            case SHEET: then = sheet(card); break;
            case MAIL: then = mail(card); break;
            case PEOPLE: then = contacts(card); break;
            case SUMS: then = sums(); break;
            case PC: extras(); dos(own(), card); findCard(); break;
            case MINE:
                for (Shortcut s; then = 0, chooseProgram(own(), card, s, then);) {
                    if (s.kind == Shortcut::BASIC) then = basic(s.path.c_str()); else if (s.kind == Shortcut::PASCAL) then = pascalHere(card, s.path.c_str()); else if (s.kind == Shortcut::MICRO) then = micro(card, s.path.c_str()); else if (s.kind == Shortcut::STORY) then = tales(card, s.path.c_str()); else { extras(); dos(own(), card, s.path.c_str()); findCard(); then = 0; if (!card.ready()) break; }
                    settle();
                    if (then && then != GO_HOME) break;
                }
                if (!then) then = GO_HOME;
                break;
            case BUTTONS: then = buttons(); break;
            case WEB: then = web(card); break;
            case TERM: then = terminal(card); break;
            case BASIC: then = basic(nullptr); break;
            case PASCAL: then = pascalHere(card); break;
            case MICRO: then = micro(card); break;
            case STORY: then = tales(card); break;
            case SET_UP: {
                static const Item I[] = {{"What the printed buttons do", BUTTONS + 1}, {"Clock", CLOCK_PAGE + 1}, {"Pen, if taps miss", PEN_PAGE + 1}, {"Connections", SERVER_PAGE + 1}, {"The card's free space", SPACE_PAGE + 1}};
                const int k = menu(I, 5).key;
                if (isGo(k)) then = k; else if (k) { n = k - 1; continue; }
                break;
            }
            case CLOCK_PAGE: setTheClock(); break;
            case PEN_PAGE: setUpPen(); break;
            case LINK: diaryChanged = [] { dates.load(); alarms::plan(dates.diary); }; then = share(own(), card); break;
            case SPACE_PAGE: useSpace(true); break;
            default: then = connections(Linked::ALL); if (!then) then = GO_HOME;
        }
        keepSettings();
        settle();
        n = int(std::find(GOES, GOES + PLACES, then) - GOES);
        if (n == PLACES) break;
    }
    findCard();
    settle();
    draw();
}
}

constexpr int SETTING = 0x140000;
int main() {
    hw::start();
    felt = [](uint32_t a, uint32_t b) { rnd::stir(a, b, true); };
    rnd::stir(hw::clock(), hw::ticks(), false);
    memcpy(settings.icon, USUAL, sizeof USUAL);
    settings.size = 1; settings.spelling = 1;
    findCard();
    settle();
    draw();
    // Some versions of EPOC count from somewhere else, and a flat backup battery means starting again.
    if (const int y = now().year; y < FIRST_YEAR || y > LAST_YEAR) { open(CLOCK_PAGE); chosen = 0; draw(); }
    useSpace(false);
    settle(); draw();
    for (;;) {
        const Event e = wait();
        const int was = chosen;
        if (e.kind == Event::TICK) { if (hw::cardThere() != wasThere) { findCard(); draw(); } else side(); }
        else if (e.kind == Event::KEY) {
            int k = e.key;
            if (k == DO_MENU) {
                static const Item I[] = {{"Set up\u2026", SETTING}, {"Switch off", DO_OFF}};         // everything else is there to see
                k = menu(I, 2).key;
                if (k == SETTING) { open(SET_UP); continue; }
            }
            if (const int n = int(std::find(GOES, GOES + PLACES, k) - GOES); k && n < PLACES) { open(n); continue; }
            switch (k) {
                case UP: if (chosen < ITEMS && chosen >= COLUMNS) chosen -= COLUMNS; break;
                case DOWN: if (chosen < ITEMS) chosen = std::min(chosen + COLUMNS, ITEMS - 1); break;
                case LEFT: chosen = (chosen + ALL - 1) % ALL; break;
                case RIGHT: case TAB: chosen = (chosen + 1) % ALL; break;
                case PAGEUP: chosen = 0; break;
                case PAGEDOWN: chosen = PAGE; break;
                case ENTER: case ' ': open(chosen); continue;
                default: for (int i = 1; i <= ALL; i++) if (const int n = (chosen + i) % ALL; k < 128 && (NAMES[n][0] | 32) == (k | 32)) { chosen = n; break; }
            }
        } else if (e.kind == Event::PEN && e.x < SIDE && e.y >= 158 && e.y < 194) { open(e.x < SIDE / 2 ? SET_UP : LINK); continue; }
        else if (e.kind == Event::PEN && e.x >= SIDE && e.y >= STRIP) chosen = page ? 0 : PAGE;
        else if (e.kind == Event::PEN && e.x >= SIDE + 4 && e.x < SIDE + 4 + COLUMNS * ACROSS && e.y >= FIRST) { if (const int n = page * PAGE + (e.y - FIRST) / ROW * COLUMNS + (e.x - SIDE - 4) / ACROSS; n < ITEMS) open(n); continue; }
        if (chosen < ITEMS && chosen / PAGE != page) draw(); else if (was != chosen) { item(was); item(chosen); }
    }
}
