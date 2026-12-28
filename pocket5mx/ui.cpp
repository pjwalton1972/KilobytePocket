// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ui.h"
#include "alarms.h"
#include "calendar.h"
#include "hardware.h"
#include "font.inc"
#include <algorithm>
#include <cstring>

namespace ui {

// ------------------------------------------------------------ drawing

void fill(int x, int y, int w, int h, int shade) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    w = std::min(w, W - x); h = std::min(h, H - y);
    if (w <= 0 || h <= 0) return;
    const uint8_t v = uint8_t(shade * 0x55);
    const int a = x / 4, b = (x + w) / 4;
    const uint8_t first = uint8_t(0xFF << (x & 3) * 2), last = uint8_t((1 << ((x + w) & 3) * 2) - 1);
    for (uint8_t* p = hw::screen + y * hw::LINE; h--; p += hw::LINE) {
        if (a == b) { const uint8_t m = first & last; p[a] = uint8_t((p[a] & ~m) | (v & m)); continue; }
        p[a] = uint8_t((p[a] & ~first) | (v & first));
        memset(p + a + 1, v, size_t(b - a - 1));
        if (last) p[b] = uint8_t((p[b] & ~last) | (v & last));
    }
}

void invert(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    w = std::min(w, W - x); h = std::min(h, H - y);
    if (w <= 0) return;
    for (; h-- > 0; y++) {
        uint8_t* p = hw::screen + y * hw::LINE;
        for (int i = x; i < x + w;) {
            if (!(i & 3) && i + 4 <= x + w) { p[i / 4] ^= 0xFF; i += 4; }
            else { p[i / 4] ^= uint8_t(3 << (i & 3) * 2); i++; }
        }
    }
}

void frame(int x, int y, int w, int h, int shade) {
    fill(x, y, w, 1, shade); fill(x, y + h - 1, w, 1, shade);
    fill(x, y, 1, h, shade); fill(x + w - 1, y, 1, h, shade);
}

void icon(int x, int y, const char* const* rows, int n, int shade) {
    for (int j = 0; j < n; j++) for (int i = 0; rows[j][i]; i++) if (rows[j][i] != ' ' && rows[j][i] != '.') fill(x + i, y + j, 1, 1, rows[j][i] == '#' ? shade : 1);
}

uint32_t next(std::string_view s, size_t& i) {
    const uint8_t a = uint8_t(s[i++]);
    if (a < 0x80) return a;
    const int more = a >= 0xF0 ? 3 : a >= 0xE0 ? 2 : a >= 0xC2 ? 1 : 0;
    if (!more || a > 0xF4 || i + size_t(more) > s.size()) return 0xFFFD;
    uint32_t c = a & (0x3F >> more);
    for (int k = 0; k < more; k++) { const uint8_t b = uint8_t(s[i + size_t(k)]); if ((b & 0xC0) != 0x80) return 0xFFFD; c = c << 6 | (b & 0x3F); }
    i += size_t(more);
    return c;
}

size_t before(std::string_view s, size_t i) {
    if (!i) return 0;
size_t k = i - 1;
    while (k && i - k < 4 && (uint8_t(s[k]) & 0xC0) == 0x80) k--;
    size_t j = k;
    next(s, j);
    if (j == i) return k;                            // it's one whole character
    return i - 1;
}

const Glyph& glyph(uint32_t c, const Font& f) {
    if (&f == &CLOCK) return f.glyphs[c - '0'];
    if (c >= 32 && c < 127) return f.glyphs[c - 32];
    if (c >= 160 && c < 256) return f.glyphs[c - 160 + 95];
    if (c >= 0xE000 && c < 0xE003) return f.glyphs[c == 0xE000 ? '#' - 32 : c == 0xE001 ? 0xA4 - 160 + 95 : 0xA6 - 160 + 95];       // a document's page number, how many there are, and the date
    static const uint16_t EXTRA[] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC};
    int i = 0;
    while (i < 9 && EXTRA[i] != c) i++;
    return f.glyphs[95 + 96 + i];
}

int above = 0, below = H;
int text(int x, int y, std::string_view s, const Font& f, int shade, int right) {
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next(s, i), f);
        if (x + g.advance > right) break;
        if (f.wanted) f.wanted(f, g);
        const int gx = x + g.left;
        const uint8_t* b = f.bits + g.at;
        const int bytes = (g.width + 3) / 4, by = (gx & 3) * 2;
        int from = y + g.top, to = from + g.height;
        if (from < above) { b += (above - from) * bytes; from = above; }
        if (to > below) to = below;
        if (gx >= 0 && gx + g.width <= W) {
            uint8_t* o = hw::screen + from * hw::LINE + gx / 4;
            for (int j = from; j < to; j++, o += hw::LINE) {
                uint32_t carry = 0;
                for (int k = 0; k < bytes; k++) {
                    uint32_t v = *b++;
                    if (shade == 2) v = (v & 0xAA) | (v & ~(v >> 1) & 0x55);
                    v = v << by | carry;
                    o[k] = uint8_t(o[k] | v);
                    carry = v >> 8;
                }
                if (carry) o[bytes] = uint8_t(o[bytes] | carry);
            }
        }
        x += g.advance;
    }
    return x;
}

int width(std::string_view s, const Font& f) {
    int w = 0;
    for (size_t i = 0; i < s.size();) w += glyph(next(s, i), f).advance;
    return w;
}

std::string fitted(std::string_view s, int most, const Font& f) {
    if (width(s, f) <= most) return std::string(s);
    static constexpr std::string_view DOTS = "\u2026";
    most -= width(DOTS, f);
    size_t i = 0;
    for (int w = 0; i < s.size();) { size_t j = i; w += glyph(next(s, j), f).advance; if (w > most) break; i = j; }
    while (i && s[i - 1] == ' ') i--;
    return std::string(s.substr(0, i)) + std::string(DOTS);
}

// ------------------------------------------------------------ time

const char* const DAYS[7] = {"Saturday", "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday"};     // from 1 January 2000
const char* const MONTHS[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

Now now() {
    const uint32_t t = hw::clock();
    uint32_t days = t / 86400, s = t % 86400;
    Now n;
    n.weekday = int(days % 7);
    n.hour = int(s / 3600); n.minute = int(s / 60 % 60); n.second = int(s % 60);
    n.year = 2000;
    for (uint32_t y; days >= (y = n.year % 4 ? 365 : 366); n.year++) days -= y;
    n.month = 0;
    for (uint32_t m; n.month < 11 && days >= (m = uint32_t(calendar::daysIn(n.year, n.month))); n.month++) days -= m;
    n.day = int(days) + 1;
    n.dos = uint32_t(n.year - 1980) << 25 | uint32_t(n.month + 1) << 21 | uint32_t(n.day) << 16 | uint32_t(n.hour) << 11 | uint32_t(n.minute) << 5 | uint32_t(n.second / 2);
    return n;
}

// ------------------------------------------------------------ keys and the pen

void (*leaving)() = nullptr;
bool (*watch)() = nullptr;
void (*felt)(uint32_t, uint32_t) = nullptr;
bool sounding = false, attentive = false;
Pen pen = {306, 3768, 11498, -4956};                  // a guess, until it's set up
namespace {
constexpr int OFF_AFTER = 3 * 60 * 64;
uint8_t held[8];
bool stale[64];                                      // down since before anyone was interested
int again = 0, againWait = 0, quiet = 0;
uint32_t second = 0;
bool penWas = false, onIcon = false;
int penX = 0, penY = 0;
Event waiting[32];
int queued = 0;

void push(const Event& e) { if (queued < 32) waiting[queued++] = e; }

// There's no light for it, so it says so for a moment, over whatever's there.
void changeCaps() {
    constexpr int WIDE = 160, TALL = 34, X = (W - WIDE) / 2, Y = (H - TALL) / 2;
    static uint8_t under[TALL * size_t(hw::LINE)];
    caps = !caps;
    memcpy(under, hw::screen + Y * hw::LINE, sizeof under);
    const char* s = caps ? "Caps Lock on" : "Caps Lock off";
    fill(X, Y, WIDE, TALL, 0); frame(X, Y, WIDE, TALL, 3); frame(X + 1, Y + 1, WIDE - 2, TALL - 2, 3);
    text(X + (WIDE - width(s, BOLD)) / 2, Y + 6, s, BOLD);
    for (const uint32_t t = hw::ticks(); hw::ticks() - t < hw::TIMER / 2;) hw::rest();
    memcpy(hw::screen + Y * hw::LINE, under, sizeof under);
}

int meaning(int code, bool shift, bool fn, bool ctrl) {
    static const char32_t PLAIN[64] = {
        '6', '5', '4', '3', '2', '1', 0, 0,   '\'', BACK, '0', '9', '8', '7', 0, 0,
        'y', 't', 'r', 'e', 'w', 'q', ESC, 0,   ENTER, 'l', 'p', 'o', 'i', 'u', 0, 0,
        'g', 'f', 'd', 's', 'a', TAB, 0, 0,   DOWN, '.', 'm', 'k', 'j', 'h', 0, 0,
        'n', 'b', 'v', 'c', 'x', 'z', 0, 0,   RIGHT, LEFT, ',', UP, ' ', 0, 0, 0};
    static const char32_t SHIFT[16] = {'^', '%', '$', 0xA3, '"', '!', 0, 0, '~', FORWARD, ')', '(', '*', '&', 0, 0};
    static const char32_t FN[32] = {'>', '<', '@', '\\', '#', '_', 0, 0, ':', FORWARD, '}', '{', ']', '[', 0, 0,
        0xD7, 0, 0, 0x20AC, 0, 0, 0, 0, 0, ';', '=', '-', '+', 0xF7, 0, 0};
    const int at = (code >> 4) * 8 + (code & 7);
    if (fn) {
        switch (code) { case 0x73: return PAGEUP; case 0x50: return PAGEDOWN; case 0x71: return HOME; case 0x70: return END; }
        // The two that aren't printed anywhere, which Linux and DOS can't do without: with Shift as well.
        if (shift && at < 32 && (FN[at] == '\\' || FN[at] == ':')) return FN[at] == ':' ? '`' : '|';
        return at < 32 ? int(FN[at]) : 0;
    }
    if (shift && at < 16) return int(SHIFT[at]);
    if (shift && code == 0x51) return '?';
    if (shift && code == 0x72) return '/';
    const char32_t c = PLAIN[at];
    return int(shift != (caps && !ctrl) && c >= 'a' && c <= 'z' ? c - 32 : c);
}

void pressed(int code) {
    Event e{Event::KEY};
    const bool fn = held[5] & 0x40;
    e.shift = held[7] & 0x40 || held[6] & 0x40;
    e.ctrl = held[4] & 0x40;
    if (fn && code == 0x26) { quiet = OFF_AFTER * 2; return; }
    if (fn && code == 0x45) { changeCaps(); again = 0; return; }
    e.key = meaning(code, e.shift, fn, e.ctrl);
    if (e.key) push(e);
}

void act(int what) { if (what == DO_OFF) quiet = OFF_AFTER * 2; else push({Event::KEY, what}); }

void look() {
    uint8_t k[8];
    hw::keys(k);
    for (int c = 0; c < 8; c++) {
        const uint8_t changed = k[c] ^ held[c];
        held[c] = k[c];
        if (!changed) continue;
        quiet = 0;
        if (felt) felt(uint32_t(c) << 16 | uint32_t(changed) << 8 | k[c], hw::ticks());
        if (c == 3 && (k[c] & changed & 0x40)) push({Event::KEY, DO_MENU});
        for (int b = 0; b < (c == 2 ? 7 : 6); b++) if (changed >> b & 1) {          // the seventh of the others is Ctrl and so on
            const int code = c << 4 | b;
            if (!(k[c] >> b & 1)) { stale[c * 8 + b] = false; if (again == (code | 0x100)) again = 0; continue; }
            again = code | 0x100; againWait = 26;
            pressed(code);
        }
    }
    if (again && !--againWait) { againWait = 3; const int code = again & 0xFF; if (!stale[(code >> 4) * 8 + (code & 7)]) pressed(code); }
    const bool down = hw::penDown();
    int x, y;
    if (down && hw::pen(x, y)) {
        quiet = 0;
        if (felt) felt(uint32_t(x) << 16 | uint32_t(y), hw::ticks());
        const int px = int(int64_t(x - pen.x0) * pen.xs >> 16), py = int(int64_t(y - pen.y0) * pen.ys >> 16);
        if (!penWas && py > H + 4) {
            const uint8_t what = settings.icon[5 + std::clamp((px + 46) / 77, 0, 8)];
            if (what != 255) act(GO_HOME + what);
            onIcon = true;
        }
        else if (!penWas && px < -4) {
            const uint8_t what = settings.icon[py < 48 ? 0 : py < 97 ? 1 : py < 147 ? 2 : py < 194 ? 3 : 4];
            if (what != 255) act(GO_HOME + what);
            onIcon = true;
        }
        if (onIcon) { penWas = true; return; }
        if (!penWas || px != penX || py != penY) push({penWas ? Event::MOVE : Event::PEN, 0, false, false, penX = px, penY = py});
        penWas = true;
    } else if (penWas && !down) { penWas = false; if (onIcon) { onIcon = false; return; } push({Event::UP, 0, false, false, penX, penY}); }
}
}

void poll() { if (hw::tick()) look(); }
int typed(int code, bool shift, bool fn, bool ctrl) { return meaning(code, shift, fn, ctrl); }
void active() { if (quiet < OFF_AFTER) quiet = 0; }

void looked() { look(); }
void idle(bool alone) {
    if (alone) quiet++;
    if (quiet <= OFF_AFTER * 2 && (quiet <= OFF_AFTER || hw::charging())) return;
    alarms::off();
    settle();
}

void settle() {
    hw::keys(held);
    for (int i = 0; i < 64; i++) stale[i] = held[i / 8] >> (i & 7) & 1;
    again = 0; queued = 0; quiet = 0;
    penWas = onIcon = hw::penDown();              // and a pen that's down, until it's up again
}

Event wait() {
    for (;;) {
        if (queued) { const Event e = waiting[0]; memmove(waiting, waiting + 1, sizeof(Event) * size_t(--queued)); return e; }
        if (watch && !alarms::attending && watch()) return {Event::DATA};
        if (const uint32_t s = hw::clock(); s != second) { second = s; if (alarms::due()) alarms::attend(); return {Event::TICK}; }
        if (hw::tick()) {
            static int beat = 0;
            static bool on = false;
            beat = sounding ? (beat + 1) & 63 : 0;
            if (const bool now = sounding && beat < 32 && beat % 11 < 6; now != on) { on = now; hw::beep(on ? 2000 : 0); }
            look();
            if (alarms::attending) { if (queued) continue; hw::rest(); continue; }        // it sees to that itself
            if (attentive && quiet > OFF_AFTER && quiet < OFF_AFTER * 2 && hw::charging()) quiet = OFF_AFTER;      // (being told to go off makes it more than that)
            if (++quiet > OFF_AFTER && (quiet > OFF_AFTER * 2 || !hw::charging())) {
                if (leaving) leaving();
                alarms::off();
                settle();
            }
            if (queued) continue;
        }
        hw::rest();
    }
}

bool rawTap(int& x, int& y) {
    uint8_t k[8];
    int64_t sx = 0, sy = 0; int n = 0;
    for (;;) {
        hw::rest(); hw::tick();
        hw::keys(k);
        if (k[2] & 0x40) { settle(); return false; }
        if (hw::penDown() && hw::pen(x, y)) { sx += x; sy += y; n++; }
        else if (n) { if (n > 2) { x = int(sx / n); y = int(sy / n); settle(); return true; } n = 0; sx = sy = 0; }
    }
}

Settings settings = {};
bool caps = false;
bool settingsChanged = false;
#define USE(k) uint8_t((k) - GO_HOME)
const uint8_t USUAL[ICONS] = {USE(DO_MENU), USE(DO_CLIP), USE(GO_WEB), USE(DO_BIGGER), USE(DO_SMALLER),
                              USE(GO_HOME), USE(GO_WORDS), USE(GO_SHEET), USE(GO_CONTACTS), USE(GO_DIARY), USE(GO_MAIL), USE(GO_SUMS), USE(GO_NOTES), USE(GO_BUTTONS)};
#undef USE
std::string clip;

std::string utf8(uint32_t c) {
    if (c < 0x80) return {char(c)};
    if (c < 0x800) return {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
    if (c < 0x10000) return {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
    return {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
}

void Field::put(std::string_view s) {
    std::string t;
    for (char c : s) t += c == '\n' || c == '\t' || c == '\r' ? ' ' : c;         // it's only one line
    if (text.size() + t.size() > most) return;
    text.insert(at, t);
    at += t.size();
}

bool Field::key(const Event& e) {
    if (e.ctrl) switch (e.key | 32) {
        case 'c': if (!secret) clip = text; return true;
        case 'x': if (!secret) { clip = text; set(""); } return true;
        case 'v': put(clip); return true;
        default: return false;
    }
    switch (e.key) {
        case LEFT: if (!at) return false; at = before(text, at); return true;
        case RIGHT: if (at >= text.size()) return false; next(text, at); return true;
        case HOME: at = 0; return true;
        case END: at = text.size(); return true;
        case BACK: if (at) { const size_t b = before(text, at); text.erase(b, at - b); at = b; } return true;
        case FORWARD: if (at < text.size()) { size_t b = at; next(text, b); text.erase(at, b - at); } return true;
    }
    if (e.key < ' ' || e.key >= UP) return false;
    put(utf8(uint32_t(e.key)));
    return true;
}

void Field::draw(int x, int y, int w, bool on, const char* empty, int h) const {
    fill(x, y, w, h, 0);
    frame(x, y, w, h, on ? 3 : 2);
    if (on) frame(x + 1, y + 1, w - 2, h - 2, 3);
    size_t from = 0;                                 // along far enough to see the cursor
    std::string dots;
    size_t at = this->at;
    if (secret) { size_t n = 0; for (size_t i = 0; i < text.size(); next(text, i)) { dots += "\u2022"; n += i < at; } at = n * 3; }
    const std::string_view v = secret ? std::string_view(dots) : std::string_view(text);
    if (on) while (from < at && width(v.substr(from, at - from)) > w - 20) next(v, from);
    ui::text(x + 7, y + (h - 24) / 2, v.substr(from), TEXT, 3, x + w - 5);
    if (on) fill(x + 6 + width(v.substr(from, at - from)), y + (h - 18) / 2, 2, 18, 3);
    else if (text.empty()) ui::text(x + 7, y + (h - 24) / 2, empty, TEXT, 2);
}

Event menu(const Item* items, int n, bool right) {
    static uint8_t kept[hw::LINE * hw::HEIGHT];
    memcpy(kept, hw::screen, sizeof kept);
    int w = 120, on = 0;
    for (int i = 0; i < n; i++) w = std::max(w, width(items[i].label) + 36);
    const int each = std::min(22, (H - 16) / n), h = n * each + 6, x = right ? W - w - 14 : 6, y = 6;
    auto draw = [&] {
        fill(x + 4, y + 4, w, h, 2); fill(x, y, w, h, 0); frame(x, y, w, h, 3); frame(x + 1, y + 1, w - 2, h - 2, 3);
        for (int i = 0; i < n; i++) ui::text(x + 14, y + 3 + i * each + (each - 24) / 2, items[i].label);
        invert(x + 3, y + 3 + on * each, w - 6, each);
    };
    auto done = [&](int i) {
        memcpy(hw::screen, kept, sizeof kept);
        Event e{Event::KEY};
        if (i >= 0) { e.key = items[i].key; e.ctrl = items[i].ctrl; }
        if (e.key == DO_OFF) { act(DO_OFF); e.key = NONE; }
        return e;
    };
    draw();
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::KEY) {
            if (e.key == ESC || e.key == DO_MENU || e.key == DO_CLIP) return done(-1);
            if (e.key == ENTER || e.key == ' ') return done(on);
            if (e.key == UP) on = (on + n - 1) % n; else if (e.key == DOWN || e.key == TAB) on = (on + 1) % n;
            else if (isGo(e.key)) { memcpy(hw::screen, kept, sizeof kept); return e; }
            else for (int k = 1; k <= n; k++) if ((items[(on + k) % n].label[0] | 32) == (e.key | 32)) { on = (on + k) % n; break; }
            draw();
        } else if (e.kind == Event::PEN || e.kind == Event::MOVE) {
            const int i = e.y < y + 3 ? -1 : (e.y - y - 3) / each;
            if (e.x < x || e.x >= x + w || i < 0 || i >= n) { if (e.kind == Event::PEN) return done(-1); continue; }
            if (i != on) { on = i; draw(); }
        } else if (e.kind == Event::UP && e.x >= x && e.x < x + w && e.y >= y + 3 && (e.y - y - 3) / each < n) return done((e.y - y - 3) / each);
    }
}

Event clipMenu() {
    static const Item I[] = {{"Cut", 'x', true}, {"Copy", 'c', true}, {"Paste", 'v', true}};
    return menu(I, 3);
}

int ask(std::string_view title, std::string_view body, const char* yes, const char* no, int start) {
    const int bw = std::max({110, width(yes) + 24, no ? width(no) + 24 : 0}), most = W - 100;
    std::vector<std::string_view> lines;
    for (std::string_view left = body; ;) {          // as many lines as it needs
        size_t cut = left.size();
        while (width(left.substr(0, cut)) > most) { const size_t s = left.rfind(' ', cut - 1); if (s == std::string_view::npos || !s) break; cut = s; }
        lines.push_back(left.substr(0, cut));
        if (cut >= left.size()) break;
        left.remove_prefix(cut + 1);
    }
    int wide = 0;
    for (auto l : lines) wide = std::max(wide, width(l));
    const int w = std::max({300, bw * 2 + 50, width(title, BOLD) + 40, wide + 40}), h = 90 + int(lines.size()) * 22, x = (W - w) / 2, y = (H - h) / 2;
    fill(x + 4, y + 4, w, h, 2);
    fill(x, y, w, h, 0); frame(x, y, w, h, 3); frame(x + 1, y + 1, w - 2, h - 2, 3);
    text(x + 18, y + 12, title, BOLD);
    for (size_t i = 0; i < lines.size(); i++) text(x + 18, y + 38 + int(i) * 22, lines[i]);
    const int by = y + h - 36, x1 = x + w - 18 - bw, x0 = no ? x1 - bw - 10 : x1;
    int on = no ? start : 0;
    auto button = [&](int i) {
        const int bx = i || !no ? x1 : x0; const char* s = i ? no : yes;
        fill(bx, by, bw, 24, 0); frame(bx, by, bw, 24, 3);
        text(bx + (bw - width(s)) / 2, by + 1, s);
        if (i == on) invert(bx + 2, by + 2, bw - 4, 20);
    };
    auto draw = [&] { button(0); if (no) button(1); };
    draw();
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::KEY) {
            if (e.key == ESC) return -1;
            if (e.key == ENTER || e.key == ' ') return on;
            if (no && (e.key == LEFT || e.key == RIGHT || e.key == TAB)) { on = !on; draw(); }
            for (int i = 0; i < (no ? 2 : 1); i++) if ((e.key | 32) == ((i ? no : yes)[0] | 32)) return i;
        } else if (e.kind == Event::PEN && e.y >= by - 4 && e.y < by + 28) {
            if (no && e.x >= x0 && e.x < x0 + bw) return 0;
            if (e.x >= x1 && e.x < x1 + bw) return no ? 1 : 0;
        }
    }
}
}
