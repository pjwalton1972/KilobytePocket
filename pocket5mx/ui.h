// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Drawing, letters, keys and the pen. Shades are 0 (none) to 3 (black).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

struct Glyph { uint16_t at; uint8_t advance; int8_t left; uint8_t top, width, height; };
struct Font { const uint8_t* bits; const Glyph* glyphs; int up, line; void (*wanted)(const Font&, const Glyph&) = nullptr; };          // wanted: for those drawn when they're needed
extern const Font TEXT, SMALL, BOLD, CLOCK, BIG, HUGE_;

namespace ui {
constexpr int W = 640, H = 240;
void fill(int x, int y, int w, int h, int shade);
void invert(int x, int y, int w, int h);
void frame(int x, int y, int w, int h, int shade);
// y is the top of the line. Returns where the next letter would go. Stops at right.
int text(int x, int y, std::string_view s, const Font& f = TEXT, int shade = 3, int right = W);
extern int above, below;                             // nothing of a letter's drawn outside these: usually the whole screen
int width(std::string_view s, const Font& f = TEXT);
std::string fitted(std::string_view s, int width, const Font& f = TEXT);        // cut short with ... if need be
const Glyph& glyph(uint32_t c, const Font& f);
// The character at i, moving i past it. What isn't UTF-8 is taken a byte at a time.
uint32_t next(std::string_view s, size_t& i);
size_t before(std::string_view s, size_t i);          // where the character before i starts
void icon(int x, int y, const char* const* rows, int n, int shade = 3);        // '#' and '+' (grey)

enum Key : int { NONE = 0, ENTER = 10, TAB = 9, ESC = 27, BACK = 8,
                 UP = 0x110000, DOWN, LEFT, RIGHT, HOME, END, PAGEUP, PAGEDOWN, FORWARD,
                 // What the icons printed round the screen can do: places to go, and then things to do.
                 GO_HOME, GO_NOTES, GO_DIARY, GO_CONTACTS, GO_SUMS, GO_DOS, GO_CLOCK, GO_BUTTONS, GO_WEB, GO_TERM, GO_WORDS, GO_SHEET, GO_MAIL, GO_BASIC, GO_PROGRAMS, GO_LINK, GO_PASCAL, GO_MICRO, GO_STORY,
                 DO_MENU, DO_CLIP, DO_BIGGER, DO_SMALLER, DO_OFF, DO_END };
inline bool isGo(int key) { return key >= GO_HOME && key < DO_MENU; }
struct Event {
    enum Kind { TICK, KEY, PEN, MOVE, UP, DATA } kind;       // TICK: a second has gone by. DATA: watch says so
    int key = 0;                                     // a character, or one of those
    bool shift = false, ctrl = false;
    int x = 0, y = 0;
};
// Waits for something, with the processor stopped. Switches off by itself; first it calls leaving.
extern void (*leaving)();
extern bool (*watch)();                              // called whenever anything happens at all, while waiting
extern void (*felt)(uint32_t, uint32_t);              // called with whatever someone does to it
extern bool sounding;                                // the alarm's sound, while waiting
Event wait();
void poll();                                         // for something long: keys pressed meanwhile are kept for wait
extern bool attentive;                               // on the mains, it stays on: there are things to do by itself
void active();                                       // something's going on, so it isn't being left alone
void looked();                                       // as poll does, for whoever's already seen the tick
void idle(bool alone);                               // for something that never waits, every tick: switches off if it's been asked to, or left alone
extern bool caps;                                    // Caps Lock: Fn and Tab
int typed(int code, bool shift, bool fn, bool ctrl); // what one of the Psion's keys means, by where it is
void settle();                                       // forgets keys that are down

struct Pen { int32_t x0, y0, xs, ys; };              // dots = (panel - x0) * xs / 65536
extern Pen pen;
bool rawTap(int& x, int& y);                         // for setting it up: false if Esc's pressed

struct Now { int year, month, day, hour, minute, second, weekday; uint32_t dos; };
Now now();
extern const char* const DAYS[7];
extern const char* const MONTHS[12];

// The icons: Menu, Cut, Infrared, + and - down the left, and then System to Extras along the bottom. Kept on the card.
constexpr int ICONS = 14;
struct Settings { uint8_t icon[ICONS]; uint8_t size, spelling, basicCaps, asked; };               // which Key, from GO_HOME: or 255 for nothing. size: of Notes' text. spelling: whether Words shows mistakes. basicCaps: BASIC's Caps Lock. asked: about the card's free space
extern Settings settings;
extern bool settingsChanged;
extern const uint8_t USUAL[ICONS];

extern std::string clip;                             // what's been cut or copied, anywhere

struct Item { const char* label; int key; bool ctrl = false; };
// A menu beside the icons: the event to act on, whose key is NONE if there was no choice.
Event menu(const Item* items, int n, bool right = false);       // right: at the other side, if there's something to see here
Event clipMenu();                                    // cut, copy and paste, as Ctrl+X, C and V

// One line that can be typed in.
struct Field {
    std::string text;
    size_t at = 0, most = 300;
    bool secret = false;                             // shown as dots, and not copied
    void set(std::string s) { text = std::move(s); at = text.size(); }
    bool key(const Event& e);                        // false if it wasn't for this
    void put(std::string_view s);
    void draw(int x, int y, int w, bool on, const char* empty = "", int h = 26) const;
};
std::string utf8(uint32_t c);

// A question in a box: which button, or -1 for Esc.
int ask(std::string_view title, std::string_view body, const char* yes, const char* no = nullptr, int start = 1);
}
