// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The home screen on a bare Psion Series 5mx: the time, and what there is to use.
#include "alarms.h"
#include "../core/extras.h"
#include "bbc.h"
#include "buttons.h"
#include "contacts.h"
#include "diary.h"
#include "dos.h"
#include "fat.h"
#include "hardware.h"
#include "mail.h"
#include "notes.h"
#include "random.h"
#include "sheet.h"
#include "sums.h"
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
Fat card;
DiaryFile dates(card);
enum { NOTES, DIARY, PEOPLE, MAIL, WORDS, SHEET, WEB, TERM, SUMS, BASIC, PC, ITEMS, SET_UP = ITEMS, ALL, CLOCK_PAGE = ALL, PEN_PAGE, SERVER_PAGE, BUTTONS, PLACES };
const char* const NAMES[ALL] = {"Notes", "Diary", "Contacts", "Email", "Words", "Sheet", "Web", "Terminal", "Calculator", "BBC BASIC", "DOS", "Set up"};
constexpr int GOES[PLACES] = {GO_NOTES, GO_DIARY, GO_CONTACTS, GO_MAIL, GO_WORDS, GO_SHEET, GO_WEB, GO_TERM, GO_SUMS, GO_BASIC, GO_DOS, -1, GO_CLOCK, -1, -1, GO_BUTTONS};
constexpr int SIDE = 184, COLUMNS = 3, ROW = 59, FIRST = 2, ACROSS = (W - SIDE - 6) / COLUMNS;
constexpr int FIRST_YEAR = 2026, LAST_YEAR = 2079;
int chosen = 0;
char freeText[48] = "";

bool sector(uint32_t n, uint8_t* p, bool write) {
    poll();
    if (hw::cardSector(n, p, write)) return true;
    // It may have been out and in again: only go on if it's the same size.
    const uint32_t was = hw::cardSectors();
    return hw::cardStart() && hw::cardSectors() == was && hw::cardSector(n, p, write);
}

void put32(std::string& s, int32_t v) { for (int i = 0; i < 4; i++) s += char(uint32_t(v) >> i * 8); }
int32_t get32(const std::string& s, size_t at) { uint32_t v = 0; for (size_t i = 0; i < 4; i++) v |= uint32_t(uint8_t(s[at + i])) << i * 8; return int32_t(v); }

constexpr char MARK[4] = {'K', 'P', 'S', '7'};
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
    if (!settingsChanged && card.read("", "POCKET.SET", s, 64) && (s.size() == sizeof MARK + ICONS + 1 || s.size() == sizeof MARK + ICONS + 2) && !memcmp(s.data(), MARK, 3)) {
        const bool older = s[3] == '1';              // from before there was the web, which had nothing on Infrared
        for (int i = 0; i < ICONS; i++) { uint8_t v = uint8_t(s[sizeof MARK + size_t(i)]); if (older && v != 255 && v >= GO_WEB - GO_HOME) v++; if (older && v == 255 && i == 2) v = GO_WEB - GO_HOME; if (s[3] < '3' && v != 255 && v >= GO_TERM - GO_HOME) v++; if (s[3] < '4' && v != 255 && v >= GO_WORDS - GO_HOME) v += 2; if (s[3] < '4' && i == 6 && v == GO_NOTES - GO_HOME) v = GO_WORDS - GO_HOME; if (s[3] < '5' && i == 7 && v == 255) v = GO_SHEET - GO_HOME; if (s[3] < '6' && v != 255 && v >= GO_MAIL - GO_HOME) v++; if (s[3] < '6' && i == 10 && v == 255) v = GO_MAIL - GO_HOME; if (s[3] < '7' && v != 255 && v >= GO_BASIC - GO_HOME) v++; settings.icon[i] = v < DO_END - GO_HOME ? v : 255; }
        settings.size = std::min<uint8_t>(uint8_t(s[sizeof MARK + ICONS]), 3);
        settings.spelling = s.size() < sizeof MARK + ICONS + 2 || s.back();
    }
    if (card.read("", "POCKET.PEN", s, 16) && s.size() == 16) pen = {get32(s, 0), get32(s, 4), get32(s, 8), get32(s, 12)};
}

void keepSettings() {
    if (!settingsChanged || !card.ready()) return;
    std::string s(MARK, sizeof MARK);
    for (uint8_t i : settings.icon) s += char(i);
    s += char(settings.size); s += char(settings.spelling);
    if (card.write("", "POCKET.SET", s, now().dos)) settingsChanged = false;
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
    static bool onIt = false;
    if (was == t.minute && onIt == (chosen == SET_UP) && !(hw::screen[4] == 0)) return;
    was = t.minute; onIt = chosen == SET_UP;
    fill(0, 0, SIDE, H, 0);
    snprintf(s, sizeof s, "%02d:%02d", t.hour, t.minute);
    ui::text((SIDE - width(s, CLOCK)) / 2, 30, s, CLOCK);
    ui::text((SIDE - width(DAYS[t.weekday], BOLD)) / 2, 112, DAYS[t.weekday], BOLD);
    snprintf(s, sizeof s, "%d %s %d", t.day, MONTHS[t.month], t.year);
    ui::text((SIDE - width(s)) / 2, 134, s);
    ui::text((SIDE - width(freeText, SMALL)) / 2, 198, freeText, SMALL);
    const char* power = hw::charging() ? "On the mains" : "On batteries";
    ui::text((SIDE - width(power, SMALL)) / 2, 214, power, SMALL);
    const bool on = chosen == SET_UP;
    const int bw = width(NAMES[SET_UP], SMALL) + 24;
    frame((SIDE - bw) / 2, 164, bw, 22, 3);
    ui::text((SIDE - width(NAMES[SET_UP], SMALL)) / 2, 165, NAMES[SET_UP], SMALL);
    if (on) invert((SIDE - bw) / 2 + 1, 165, bw - 2, 20);
    invert(0, 0, SIDE, H);
}

void item(int n) {
    if (n >= ITEMS) { side(); return; }
    const int left = SIDE + 4 + n % COLUMNS * ACROSS, top = FIRST + n / COLUMNS * ROW, y = top + 1, x = left + 7, w = ACROSS - 2, h = ROW - 1;       // y: the pictures were drawn for taller ones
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
            about = card.ready() ? "FreeDOS" : "Needs a card";
            frame(x, y + 9, 38, 30, 3); frame(x + 1, y + 10, 36, 28, 3);
            ui::text(x + 7, y + 11, ">_", BOLD);
            fill(x + 10, y + 42, 18, 3, 3);
            break;
        case BASIC:
            about = card.ready() ? "Acorn's own, for ARM" : "Needs a card";
            frame(x + 1, y + 8, 36, 37, 3); frame(x + 2, y + 9, 34, 35, 3);
            ui::text(x + 9, y + 7, "10", SMALL); ui::text(x + 9, y + 24, "20", SMALL);
            fill(x + 26, y + 16, 7, 2, 2); fill(x + 26, y + 33, 5, 2, 2);
            break;
        case TERM:
            about = card.ready() ? "SSH, telnet, serial" : "Needs a card";
            fill(x, y + 8, 38, 27, 3); fill(x + 3, y + 11, 32, 21, 0);        // a screen with something in it, and a keyboard
            for (int k = 0; k < 4; k++) { fill(x + 7 + k, y + 15 + k, 2, 1, 3); fill(x + 7 + k, y + 21 - k, 2, 1, 3); }
            fill(x + 14, y + 22, 9, 2, 3); fill(x + 7, y + 27, 14, 1, 2);
            fill(x + 3, y + 38, 32, 7, 3); for (int k = 0; k < 7; k++) fill(x + 6 + k * 4, y + 40, 2, 3, 0);
            break;
        case WEB:
            about = card.ready() ? "With a WiFi modem" : "Needs a card";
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
    ui::text(x + 45, y + (two ? 1 : 9), NAMES[n], BOLD);
    ui::text(x + 45, y + (two ? 20 : 29), two ? about.substr(0, cut) : fitted(about, room, SMALL), SMALL, n == chosen ? 3 : 2);
    if (two) ui::text(x + 45, y + 36, fitted(about.substr(cut + 1), room, SMALL), SMALL, n == chosen ? 3 : 2);
    if (n == chosen) invert(left, top, w, h);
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

// A card from before there was a serial port hasn't got what goes with it.
void extras() {
    std::vector<Fat::Entry> there;
    if (!card.list("", there)) return;
    auto add = [&](const char* name, const char* p, size_t n) {
        if (std::none_of(there.begin(), there.end(), [&](const Fat::Entry& f) { return f.name == name; })) card.write("", name, std::string(p, n), now().dos);
    };
    add("TERM.COM", reinterpret_cast<const char*>(TERM_COM), sizeof TERM_COM);
    add("NET.BAT", NET_BAT, sizeof NET_BAT - 1);
    add("MTCP.CFG", MTCP_CFG, sizeof MTCP_CFG - 1);
}

void open(int n) {
    for (;;) {
        if (n < ALL) chosen = n;
        if ((n == NOTES || n == MAIL || n == WORDS || n == SHEET || n == DIARY || n == PEOPLE || n == PC || n == WEB || n == TERM || n == BASIC || n == SERVER_PAGE) && !card.ready()) {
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
            case PC: extras(); dos(); findCard(); break;
            case BUTTONS: then = buttons(); break;
            case WEB: then = web(card); break;
            case TERM: then = terminal(card); break;
            case BASIC: then = bbc(card); break;
            case SET_UP: {
                static const Item I[] = {{"What the printed buttons do", BUTTONS + 1}, {"Clock", CLOCK_PAGE + 1}, {"Pen, if taps miss", PEN_PAGE + 1}, {"Web server", SERVER_PAGE + 1}};
                const int k = menu(I, 4).key;
                if (isGo(k)) then = k; else if (k) { n = k - 1; continue; }
                break;
            }
            case CLOCK_PAGE: setTheClock(); break;
            case PEN_PAGE: setUpPen(); break;
            default: then = web(card, true);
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
    for (;;) {
        const Event e = wait();
        const int was = chosen;
        if (e.kind == Event::TICK) { if (hw::cardThere() != wasThere) { findCard(); draw(); } else side(); }
        else if (e.kind == Event::KEY) {
            int k = e.key;
            if (k == DO_MENU) {
                static const Item I[] = {{"Notes", GO_NOTES}, {"Words", GO_WORDS}, {"Sheet", GO_SHEET}, {"Diary", GO_DIARY}, {"Contacts", GO_CONTACTS}, {"Email", GO_MAIL}, {"Calculator", GO_SUMS}, {"Web", GO_WEB}, {"Terminal", GO_TERM}, {"BBC BASIC", GO_BASIC}, {"DOS", GO_DOS}, {"Set up\u2026", SETTING}, {"Switch off", DO_OFF}};
                k = menu(I, 13).key;
                if (k == SETTING) { open(SET_UP); continue; }
            }
            if (const int n = int(std::find(GOES, GOES + PLACES, k) - GOES); k && n < PLACES) { open(n); continue; }
            switch (k) {
                case UP: if (chosen < ITEMS && chosen >= COLUMNS) chosen -= COLUMNS; break;
                case DOWN: if (chosen < ITEMS) chosen = std::min(chosen + COLUMNS, ITEMS - 1); break;
                case LEFT: chosen = (chosen + ALL - 1) % ALL; break;
                case RIGHT: case TAB: chosen = (chosen + 1) % ALL; break;
                case ENTER: case ' ': open(chosen); continue;
                default: for (int i = 1; i <= ALL; i++) if (const int n = (chosen + i) % ALL; k < 128 && (NAMES[n][0] | 32) == (k | 32)) { chosen = n; break; }
            }
        } else if (e.kind == Event::PEN && e.x < SIDE && e.y >= 158 && e.y < 194) { open(SET_UP); continue; }
        else if (e.kind == Event::PEN && e.x >= SIDE + 4 && e.x < SIDE + 4 + COLUMNS * ACROSS && e.y >= FIRST && e.y < FIRST + 4 * ROW) { if (const int n = (e.y - FIRST) / ROW * COLUMNS + (e.x - SIDE - 4) / ACROSS; n < ITEMS) open(n); continue; }
        if (was != chosen) { item(was); item(chosen); }
    }
}
