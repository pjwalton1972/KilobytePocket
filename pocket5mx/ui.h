// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Drawing, letters, keys and the pen. Shades are 0 (none) to 3 (black).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

struct Glyph { uint16_t at; uint8_t advance; int8_t left; uint8_t top, width, height; };
struct Font { const uint8_t* bits; const Glyph* glyphs; int up, line; };
extern const Font TEXT, SMALL, BOLD, CLOCK;

namespace ui {
constexpr int W = 640, H = 240;
void fill(int x, int y, int w, int h, int shade);
void invert(int x, int y, int w, int h);
void frame(int x, int y, int w, int h, int shade);
// y is the top of the line. Returns where the next letter would go. Stops at right.
int text(int x, int y, std::string_view s, const Font& f = TEXT, int shade = 3, int right = W);
int width(std::string_view s, const Font& f = TEXT);
std::string fitted(std::string_view s, int width, const Font& f = TEXT);        // cut short with ... if need be
const Glyph& glyph(uint32_t c, const Font& f);
// The character at i, moving i past it. What isn't UTF-8 is taken a byte at a time.
uint32_t next(std::string_view s, size_t& i);
size_t before(std::string_view s, size_t i);          // where the character before i starts
void icon(int x, int y, const char* const* rows, int n, int shade = 3);        // '#' and '+' (grey)

enum Key : int { NONE = 0, ENTER = 10, TAB = 9, ESC = 27, BACK = 8,
                 UP = 0x110000, DOWN, LEFT, RIGHT, HOME, END, PAGEUP, PAGEDOWN, FORWARD,
                 GO_HOME, GO_NOTES, GO_DIARY };       // System, Jotter or Word, and Agenda, printed under the screen
struct Event {
    enum Kind { TICK, KEY, PEN, MOVE, UP } kind;     // TICK: a second has gone by
    int key = 0;                                     // a character, or one of those
    bool shift = false, ctrl = false;
    int x = 0, y = 0;
};
// Waits for something, with the processor stopped. Switches off by itself; first it calls leaving.
extern void (*leaving)();
extern bool sounding;                                // the alarm's sound, while waiting
Event wait();
void settle();                                       // forgets keys that are down

struct Pen { int32_t x0, y0, xs, ys; };              // dots = (panel - x0) * xs / 65536
extern Pen pen;
bool rawTap(int& x, int& y);                         // for setting it up: false if Esc's pressed

struct Now { int year, month, day, hour, minute, second, weekday; uint32_t dos; };
Now now();
extern const char* const DAYS[7];
extern const char* const MONTHS[12];

// A question in a box: which button, or -1 for Esc.
int ask(std::string_view title, std::string_view body, const char* yes, const char* no = nullptr);
}
