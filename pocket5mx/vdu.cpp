// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "vdu.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>
#include "../core/font8x8.inc"

// The Psion has 640 by 240. A BBC's 256 lines go in that with every sixteenth put together with the one above it, which is the
// bottom of every other row of letters, where there's hardly ever anything. The 480 lines of a PC's screen are halved.
const Vdu::Mode Vdu::MODES[] = {
    {640, 256, 80, 32, 0, 1, 2, 8, SQUEEZED}, {320, 256, 40, 32, 1, 2, 2, 8, SQUEEZED}, {160, 256, 20, 32, 2, 3, 2, 8, SQUEEZED}, {640, 225, 80, 25, 0, 1, 2, 9, GAPS},
    {320, 256, 40, 32, 0, 2, 2, 8, SQUEEZED}, {160, 256, 20, 32, 1, 3, 2, 8, SQUEEZED}, {320, 225, 40, 25, 0, 2, 2, 9, GAPS}, {320, 225, 40, 25, 2, 2, 2, 9, TELETEXT},
    {640, 256, 80, 32, 1, 1, 2, 8, SQUEEZED}, {320, 256, 40, 32, 2, 2, 2, 8, SQUEEZED}, {160, 256, 20, 32, 3, 3, 2, 8, SQUEEZED}, {640, 225, 80, 25, 1, 1, 2, 9, GAPS},
    {640, 256, 80, 32, 2, 1, 2, 8, SQUEEZED}, {320, 256, 40, 32, 3, 2, 2, 8, SQUEEZED}, {640, 225, 80, 25, 2, 1, 2, 9, GAPS}, {640, 256, 80, 32, 3, 1, 2, 8, SQUEEZED},
    // The Psion's own shape, with 2, 4, 16 and 256 colours: 960 units high. Then the same with bigger letters.
    {640, 240, 80, 26, 0, 1, 2, 9, FULL}, {640, 240, 80, 26, 1, 1, 2, 9, FULL}, {640, 240, 80, 26, 2, 1, 2, 9, FULL}, {640, 240, 80, 26, 3, 1, 2, 9, FULL},
    {320, 240, 40, 26, 0, 2, 2, 9, FULL}, {320, 240, 40, 26, 1, 2, 2, 9, FULL}, {320, 240, 40, 26, 2, 2, 2, 9, FULL}, {320, 240, 40, 26, 3, 2, 2, 9, FULL},
};

int Vdu::kindOf(int n) {
    n &= 127;
    if (n < 16) return n;
    if (n >= 18 && n <= 21) return n == 18 ? 0 : n == 19 ? 8 : n == 20 ? 12 : 15;      // twice as many lines, on a better monitor
    if (n >= 25 && n <= 28) return 16 + n - 25;
    if (n >= 29 && n <= 31) return 16 + n - 29;
    if (n == 32) return 19;
    if (n >= 48 && n <= 51) return 20 + n - 48;      // 320 by 240 dots: RISC OS has some of those
    if (n < 64) return 18;
    return -1;
}

Vdu::Vdu() { usualFont(); }

bool Vdu::mode(int n) {
    const int k = kindOf(n);
    if (k < 0) return false;
    const Mode& w = MODES[k];
    if (!memory[0]) { memory[0].reset(new (std::nothrow) uint8_t[size_t(WIDEST * TALLEST)]); if (!memory[0]) return false; }
    m = w;
    number = n & 127;
    fresh();
    return true;
}

bool Vdu::select(int width, int, int depth) { return mode((width >= 0 && width <= 480 ? 48 : 25) + std::clamp(depth, 0, 3)); }

void Vdu::fresh() {
    drawing = showing = 0;
    for (int b = 0; b < 2; b++) if (memory[b]) { memset(memory[b].get(), 0, size_t(m.w * m.h)); for (int y = 0; y < m.h; y++) line[b][y] = memory[b].get() + y * m.w; }
    usualColours();
    greys();
    fore = m.depth == 3 ? 63 : m.depth == 2 ? 7 : uint8_t(most());
    behind = 0; foreTint = 3; behindTint = 0;
    gFore = fore; gBehind = 0; gForeTint = 3; gBehindTint = 0; gForeHow = gBehindHow = 0;
    vdu5 = false; cursorShape = cursorOn = true; paged = false; since = 0;
    queued = need = 0;
    ox = oy = 0;
    windows();
    dots[0] = 0xAA; dotLength = 8;
    memset(letters, ' ', sizeof letters); memset(wide, 0, sizeof wide);
    wasCursor = false; wasCursorRow = -1;
    std::fill(touched, touched + TALLEST, true);
    dirty = margins = true;
}

void Vdu::windows() {
    left = 0; right = m.cols - 1; top = 0; bottom = m.rows - 1;
    gl = 0; gr = m.w - 1; gb = 0; gt = m.h - 1;
    cx = left; cy = top;
    for (int i = 0; i < 3; i++) px[i] = py[i] = ex[i] = ey[i] = 0;
    gx = gy = 0;
}

void Vdu::bank(int n) {
    n = std::clamp(n - 1, 0, 1);
    if (n && !memory[1]) {
        memory[1].reset(new (std::nothrow) uint8_t[size_t(WIDEST * TALLEST)]);
        if (!memory[1]) return;                      // it'll flicker, but it'll work
        memset(memory[1].get(), 0, size_t(m.w * m.h));
        for (int y = 0; y < m.h; y++) line[1][y] = memory[1].get() + y * m.w;
    }
    drawing = n;
}
void Vdu::showBank(int n) {
    n = std::clamp(n - 1, 0, 1);
    if (n && !memory[1]) n = 0;
    if (n == showing) return;
    showing = n;
    std::fill(touched, touched + TALLEST, true);
    dirty = true;
}

// ------------------------------------------------------------ colours

namespace {
constexpr uint32_t EIGHT[8] = {0, 0x0000FF, 0x00FF00, 0x00FFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF};
int brightness(uint32_t c) { return int((c & 255) * 77 + (c >> 8 & 255) * 151 + (c >> 16 & 255) * 28) >> 8; }
}

void Vdu::usualColours() {
    memset(colours, 0, sizeof colours);
    if (m.depth == 0) colours[1] = 0xFFFFFF;
    else if (m.depth == 1) { colours[1] = EIGHT[1]; colours[2] = EIGHT[3]; colours[3] = 0xFFFFFF; }
    else if (m.depth == 2) for (int i = 0; i < 16; i++) colours[i] = EIGHT[i & 7];
    else for (int i = 0; i < 256; i++) {
        const uint32_t t = uint32_t(i) >> 6, r = (uint32_t(i & 3) << 2 | t) * 17, g = (uint32_t(i >> 2 & 3) << 2 | t) * 17, b = (uint32_t(i >> 4 & 3) << 2 | t) * 17;
        colours[i] = r | g << 8 | b << 16;
    }
}

void Vdu::palette(int logical, uint32_t rgb) {
    logical &= most();
    rgb &= 0xFFFFFF;
    if (colours[logical] == rgb) return;
    colours[logical] = rgb;
    greys();
}

int Vdu::nearest(uint32_t rgb) const {
    int best = 0;
    int32_t found = INT32_MAX;
    for (int i = 0; i <= most(); i++) {
        const int r = int(colours[i] & 255) - int(rgb & 255), g = int(colours[i] >> 8 & 255) - int(rgb >> 8 & 255), b = int(colours[i] >> 16 & 255) - int(rgb >> 16 & 255);
        const int32_t d = r * r * 2 + g * g * 4 + b * b;
        if (d < found) { found = d; best = i; }
    }
    return best;
}

// How each colour's shown. With up to four of them, each different one gets a grey of its own. With more, what's drawn is made of dots of
// two greys, and letters are in the nearest one, but never in black's.
void Vdu::greys() {
    uint8_t to[256][4];                              // by row and then place: 0 is black and 3 white
    if (m.depth < 2) {
        const int n = most() + 1;
        int l[4], sorted[4], k = 0;
        for (int i = 0; i < n; i++) sorted[i] = l[i] = brightness(colours[i]);
        std::sort(sorted, sorted + n);
        k = int(std::unique(sorted, sorted + n) - sorted);
        for (int i = 0; i < 256; i++) {
            const int rank = int(std::find(sorted, sorted + k, l[i & (n - 1)]) - sorted);
            memset(to[i], k == 1 ? (sorted[0] + 42) / 85 : k == 4 ? rank : k == 3 ? (rank == 0 ? 0 : rank == 1 ? (sorted[1] < 170 ? 1 : 2) : 3) : rank * 3, 4);
        }
    } else for (int i = 0; i < 256; i++) {
        const int v = brightness(colours[m.depth == 2 ? i & 15 : i]);
        if (m.depth == 2 && i & 128) { memset(to[i], v < 10 ? 0 : v < 80 ? 1 : v < 200 ? 2 : 3, 4); continue; }
        const int twelfth = (v * 12 + 127) / 255, base = twelfth / 4, more = twelfth % 4;
        static const uint8_t ORDER[4] = {0, 2, 3, 1};
        for (int k = 0; k < 4; k++) to[i][k] = uint8_t(std::min(3, base + (ORDER[k] < more)));
    }
    for (int row = 0; row < 2; row++) for (int k = 0; k < 4; k++) for (int i = 0; i < 256; i++) {
        const uint8_t v = to[i][row * 2 + (k & 1)];
        shades[row][k][i] = uint8_t((isLight ? v : 3 - v) << k * 2);
    }
    std::fill(touched, touched + TALLEST, true);
    dirty = margins = true;
}

uint8_t Vdu::textInk(bool b) const {
    const uint8_t c = b ? behind : fore;
    return m.depth == 3 ? uint8_t((c & 63) | (b ? behindTint : foreTint) << 6) : m.depth == 2 ? uint8_t(c | 128) : c;
}
uint8_t Vdu::graphicsInk(bool b) const { const uint8_t c = b ? gBehind : gFore; return m.depth == 3 ? uint8_t((c & 63) | (b ? gBehindTint : gForeTint) << 6) : c; }

void Vdu::setColour(int c, int action, bool text, bool b) {
    if (m.depth == 3) {
        if (text) { (b ? behind : fore) = uint8_t(c & 63); (b ? behindTint : foreTint) = uint8_t(c >> 6 & 3); }
        else { (b ? gBehind : gFore) = uint8_t(c & 63); (b ? gBehindTint : gForeTint) = uint8_t(c >> 6 & 3); }
    } else if (text) (b ? behind : fore) = uint8_t(c & most()); else (b ? gBehind : gFore) = uint8_t(c & most());
    if (!text) (b ? gBehindHow : gForeHow) = uint8_t(action & 7);
}

// ------------------------------------------------------------ onto the Psion's screen

void Vdu::show(uint8_t* out, bool everything) {
    const bool cursor = cursorOn && cursorShape && !vdu5 && !flashOff && showing == drawing;
    const int row = cy * m.spacing, col = std::min(cx, m.cols - 1) * 8;
    if (cursor != wasCursor || (cursor && (row != wasCursorRow || col != wasCursorX))) {
        for (int y = 0; y < m.spacing; y++) {
            if (wasCursor && wasCursorRow + y < m.h) touched[wasCursorRow + y] = true;
            if (cursor && row + y < m.h) touched[row + y] = true;
        }
        dirty = true;
        wasCursor = cursor; wasCursorRow = row; wasCursorX = col;
    }
    if (m.kind == TELETEXT) for (int r = 0; r < 25; r++) if (touched[r * 9] || everything) { teletext(r); for (int y = 0; y < 9; y++) touched[r * 9 + y] = true; }
    if (!dirty && !everything) return;
    dirty = false;
    constexpr int LINE = 160, HIGH = 240;
    const int down = (HIGH - m.h) / 2;
    if ((everything || margins) && m.h < HIGH) memset(out, isLight ? 0 : 0xFF, LINE * HIGH);
    margins = false;
    const int wide_ = WIDEST / m.w;                  // how many of the Psion's dots one of these is
    for (int y = 0; y < m.h; y++) {
        if (!touched[y] && !everything) continue;
        touched[y] = false;
        int to = y + down;
        bool both = false;
        if (m.kind == SQUEEZED) { to = y - (y >> 4); both = (y & 15) == 15; if (both) to--; }
        const uint8_t* p = line[showing][y];
        uint8_t* o = out + to * LINE;
        uint8_t made[LINE];
        const auto& s = shades[to & 1];
        if (wide_ == 1) for (int i = 0; i < LINE; i++, p += 4) made[i] = uint8_t(s[0][p[0]] | s[1][p[1]] | s[2][p[2]] | s[3][p[3]]);
        else if (wide_ == 2) for (int i = 0; i < LINE; i++, p += 2) made[i] = uint8_t(s[0][p[0]] | s[1][p[0]] | s[2][p[1]] | s[3][p[1]]);
        else for (int i = 0; i < LINE; i++, p++) made[i] = uint8_t(s[0][*p] | s[1][*p] | s[2][*p] | s[3][*p]);
        if (cursor && !both && y >= row && y < row + m.spacing) {
            const int bytes = 2 * wide_, x = col * wide_ / 4;
            for (int i = x; i < x + bytes && i < LINE; i++) made[i] ^= 0xFF;
        }
        if (both) {
            // The one that's left out: wherever it isn't like the paper, it's put on the one above.
            const uint8_t blank = uint8_t(isLight ? 0 : 0xFF);
            {
                const uint8_t* q = line[showing][y - 1];
                const auto& t = shades[to & 1];
                for (int i = 0; i < LINE; i++) {
                    uint8_t v;
                    if (wide_ == 1) v = uint8_t(t[0][q[0]] | t[1][q[1]] | t[2][q[2]] | t[3][q[3]]), q += 4;
                    else if (wide_ == 2) v = uint8_t(t[0][q[0]] | t[1][q[0]] | t[2][q[1]] | t[3][q[1]]), q += 2;
                    else v = uint8_t(t[0][*q] | t[1][*q] | t[2][*q] | t[3][*q]), q++;
                    const uint8_t more = uint8_t(made[i] ^ blank), had = uint8_t(v ^ blank);
                    // The darker of the two, a dot at a time.
                    uint8_t r = 0;
                    if (!more) r = had;
                    else for (int k = 0; k < 8; k += 2) r |= uint8_t(std::max(more >> k & 3, had >> k & 3) << k);
                    made[i] = uint8_t(r ^ blank);
                }
                if (cursor && y >= row && y < row + m.spacing) { const int bytes = 2 * wide_, x = col * wide_ / 4; for (int i = x; i < x + bytes && i < LINE; i++) made[i] ^= 0xFF; }
            }
        } else if (m.kind == SQUEEZED && (y & 15) == 14) touched[y + 1] = true;                // it's got the next one in it
        memcpy(o, made, LINE);
    }
}

// ------------------------------------------------------------ letters

void Vdu::usualFont() {
    memset(font, 0, sizeof font);
    memcpy(font[32], FONT8 + 32 * 8, 95 * 8);
    memset(font[127], 0xFF, 8);
    // The rest of Latin 1, where the PC had them.
    static const uint8_t HAS[][2] = {{0xA1, 0xAD}, {0xA2, 0x9B}, {0xA3, 0x9C}, {0xA5, 0x9D}, {0xAA, 0xA6}, {0xAB, 0xAE}, {0xAC, 0xAA}, {0xB0, 0xF8}, {0xB1, 0xF1}, {0xB2, 0xFD}, {0xB5, 0xE6}, {0xB7, 0xFA},
        {0xBA, 0xA7}, {0xBB, 0xAF}, {0xBC, 0xAC}, {0xBD, 0xAB}, {0xBF, 0xA8}, {0xC4, 0x8E}, {0xC5, 0x8F}, {0xC6, 0x92}, {0xC7, 0x80}, {0xC9, 0x90}, {0xD1, 0xA5}, {0xD6, 0x99}, {0xDC, 0x9A}, {0xDF, 0xE1},
        {0xE0, 0x85}, {0xE1, 0xA0}, {0xE2, 0x83}, {0xE4, 0x84}, {0xE5, 0x86}, {0xE6, 0x91}, {0xE7, 0x87}, {0xE8, 0x8A}, {0xE9, 0x82}, {0xEA, 0x88}, {0xEB, 0x89}, {0xEC, 0x8D}, {0xED, 0xA1}, {0xEE, 0x8C},
        {0xEF, 0x8B}, {0xF1, 0xA4}, {0xF2, 0x95}, {0xF3, 0xA2}, {0xF4, 0x93}, {0xF6, 0x94}, {0xF7, 0xF6}, {0xF9, 0x97}, {0xFA, 0xA3}, {0xFB, 0x96}, {0xFC, 0x81}, {0xFF, 0x98}};
    for (auto& h : HAS) memcpy(font[h[0]], FONT8 + h[1] * 8, 8);
    static const uint8_t MORE[][9] = {{0xA9, 0x3C, 0x42, 0x99, 0xA1, 0xA1, 0x99, 0x42, 0x3C}, {0xD7, 0, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0, 0}, {0xD8, 0x3A, 0x66, 0x6E, 0x7E, 0x76, 0x66, 0xBC, 0}, {0xF8, 0, 0, 0x3D, 0x66, 0x7E, 0x66, 0xBC, 0},
        {0x80, 0x1C, 0x32, 0x78, 0x30, 0x78, 0x32, 0x1C, 0}, {0x90, 0x0C, 0x18, 0x18, 0, 0, 0, 0, 0}, {0x91, 0x0C, 0x0C, 0x18, 0, 0, 0, 0, 0}, {0x94, 0x33, 0x66, 0x66, 0, 0, 0, 0, 0}, {0x95, 0x66, 0x66, 0xCC, 0, 0, 0, 0, 0},
        {0x8F, 0, 0, 0x18, 0x3C, 0x3C, 0x18, 0, 0}, {0x97, 0, 0, 0, 0x7E, 0, 0, 0, 0}};
    for (auto& h : MORE) memcpy(font[h[0]], h + 1, 8);
}

void Vdu::cell(int col, int r, const uint8_t* bits, uint8_t f, uint8_t b) {
    int y = r * m.spacing;
    for (int j = 0; j < m.spacing; j++, y++) {
        uint8_t* o = at(y) + col * 8;
        const unsigned v = j < 8 ? bits[j] : 0;
        const uint32_t F = f * 0x01010101u, B = b * 0x01010101u;
        // Four dots at once: which of them are the letter's.
        static const uint32_t FOUR[16] = {0, 0xFF000000, 0xFF0000, 0xFFFF0000, 0xFF00, 0xFF00FF00, 0xFFFF00, 0xFFFFFF00, 0xFF, 0xFF0000FF, 0xFF00FF, 0xFFFF00FF, 0xFFFF, 0xFF00FFFF, 0xFFFFFF, 0xFFFFFFFF};
        const uint32_t p[2] = {(F & FOUR[v >> 4]) | (B & ~FOUR[v >> 4]), (F & FOUR[v & 15]) | (B & ~FOUR[v & 15])};
        memcpy(o, p, 8);
        touch(y);
    }
}

void Vdu::put(uint8_t c) {
    if (vdu5) { graphicsLetter(c); return; }
    if (cx > right) { cx = left; newLine(); }        // the last column was filled, and now there's more
    if (m.kind == TELETEXT) { if (c == 0x60) c = 0x23; else if (c == 0x23) c = 0x5F; else if (c == 0x5F) c = 0x60; else if (c == 0xA3) c = 0x23; letters[cy][cx] = c; touch(cy * 9); for (int r = cy + 1; r < 25; r++) { if (!wide[r - 1]) break; touch(r * 9); } }
    else cell(cx, cy, font[c], textInk(false), textInk(true));
    cx++;
}

void Vdu::newLine() {
    since++;
    if (cy < bottom) { cy++; return; }
    if (paged && since >= rowsOfText() * 3 / 4 && waitForShift) { if (waitForShift()) since = 0; }
    scroll(left, top, right, bottom, 0, 1, true);
}

// Moves a box of letters up or down by one, or along. gap: what's left behind is cleared.
void Vdu::scroll(int l, int t, int r, int b, int dx, int dy, bool gap) {
    if (m.kind == TELETEXT) {
        if (dy > 0) for (int y = t; y < b; y++) memcpy(letters[y] + l, letters[y + 1] + l, size_t(r - l + 1));
        if (dy < 0) for (int y = b; y > t; y--) memcpy(letters[y] + l, letters[y - 1] + l, size_t(r - l + 1));
        if (dy) memset(letters[dy > 0 ? b : t] + l, ' ', size_t(r - l + 1));
        for (int y = t; y <= b; y++) { if (dx > 0) { memmove(letters[y] + l + 1, letters[y] + l, size_t(r - l)); letters[y][l] = ' '; } else if (dx < 0) { memmove(letters[y] + l, letters[y] + l + 1, size_t(r - l)); letters[y][r] = ' '; } }
        for (int y = 0; y < 225; y++) touch(y);
        return;
    }
    const int s = m.spacing, y0 = t * s, y1 = (b + 1) * s;
    if (dy) {
        if (!l && r == m.cols - 1) {
            uint8_t** a = line[drawing];
            if (dy > 0) std::rotate(a + y0, a + y0 + s, a + y1); else std::rotate(a + y0, a + y1 - s, a + y1);
        } else if (dy > 0) for (int y = y0; y < y1 - s; y++) memcpy(at(y) + l * 8, at(y + s) + l * 8, size_t((r - l + 1) * 8));
        else for (int y = y1 - 1; y >= y0 + s; y--) memcpy(at(y) + l * 8, at(y - s) + l * 8, size_t((r - l + 1) * 8));
        if (gap) clearText(l, dy > 0 ? b : t, r, dy > 0 ? b : t);
    }
    if (dx) {
        const size_t n = size_t((r - l) * 8);
        for (int y = y0; y < y1; y++) { if (dx > 0) memmove(at(y) + l * 8 + 8, at(y) + l * 8, n); else memmove(at(y) + l * 8, at(y) + l * 8 + 8, n); }
        if (gap) clearText(dx > 0 ? l : r, t, dx > 0 ? l : r, b);
    }
    for (int y = y0; y < y1; y++) touch(y);
}

void Vdu::clearText(int l, int t, int r, int b) {
    if (m.kind == TELETEXT) { for (int y = t; y <= b; y++) { memset(letters[y] + l, ' ', size_t(r - l + 1)); touch(y * 9); } for (int y = 0; y < 25; y++) if (wide[y]) for (int k = 0; k < 9; k++) touch(y * 9 + k); return; }
    const uint8_t c = m.depth == 2 ? uint8_t(textInk(true) & 15) : textInk(true);
    for (int y = t * m.spacing; y < (b + 1) * m.spacing; y++) { memset(at(y) + l * 8, c, size_t((r - l + 1) * 8)); touch(y); }
}

uint8_t Vdu::charAt() const {
    const int c = std::min(cx, right);
    if (m.kind == TELETEXT) return letters[cy][c];
    uint8_t bits[8];
    const uint8_t b = uint8_t(textInk(true) & (m.depth == 2 ? 15 : 255)), k = uint8_t(m.depth == 2 ? 15 : 255);
    for (int j = 0; j < 8; j++) { const uint8_t* p = at(cy * m.spacing + j) + c * 8; bits[j] = 0; for (int i = 0; i < 8; i++) bits[j] = uint8_t(bits[j] << 1 | ((p[i] & k) != b)); }
    for (int i = 32; i < 256; i++) if (i != 127 && !memcmp(bits, font[i], 8)) return uint8_t(i);
    return 0;
}

std::string Vdu::words() {
    std::string all;
    const int x = cx, y = cy, r = right;
    right = m.cols - 1;
    for (cy = 0; cy < m.rows; cy++) {
        std::string l;
        for (cx = 0; cx < m.cols; cx++) { const uint8_t c = charAt(); if (c < 128) l += c < 32 ? ' ' : char(c); else { l += char(0xC0 | c >> 6); l += char(0x80 | (c & 63)); } }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        all += l + "\n";
    }
    while (all.size() > 1 && all[all.size() - 2] == '\n') all.pop_back();
    cx = x; cy = y; right = r;
    return all;
}

// One row of mode 7: the colours and so on are among the letters.
void Vdu::teletext(int r) {
    const uint8_t* t = letters[r];
    int f = 7, b = 0;
    bool pictures = false, apart = false, hold = false, tall = false, hidden = false;
    uint8_t held = 0; bool heldApart = false;
    bool any = false;
    for (int x = 0; x < 40; x++) any |= (t[x] & 0x7F) == 13 && t[x] & 0x80;
    const bool lower = any && r > 0 && wide[r - 1];
    wide[r] = any && !lower;
    for (int x = 0; x < 40; x++) {
        const uint8_t c = t[x];
        uint8_t shown = c;
        bool block = pictures && (c & 0x20) && c >= 32 && !(c >= 128 && c < 160), split = apart;
        int after = -1; bool pics = pictures;
        if (c >= 128 && c < 160) {
            const int k = c & 31;
            if (k == 9) {} else if (k == 12) tall = false; else if (k == 28) b = 0; else if (k == 29) b = f; else if (k == 25) apart = false; else if (k == 26) apart = true; else if (k == 30) hold = true; else if (k == 24) hidden = true;
            if (k >= 1 && k <= 7) { after = k; pics = false; } else if (k >= 17 && k <= 23) { after = k - 16; pics = true; }
            shown = hold && pictures ? held : 32; block = hold && pictures && held; split = heldApart;
            if (k == 13) tall = true;
            if (k == 31) hold = false;
        } else if (block) { held = c; heldApart = apart; }
        uint8_t bits[9] = {};
        const uint8_t g = uint8_t(shown & 0x7F);
        if (hidden || shown == 32 || (!tall && lower)) {}
        else if (block) {
            const uint8_t two = uint8_t((g & 1 ? 0xF0 : 0) | (g & 2 ? 0x0F : 0)), four = uint8_t((g & 4 ? 0xF0 : 0) | (g & 8 ? 0x0F : 0)), six = uint8_t((g & 16 ? 0xF0 : 0) | (g & 64 ? 0x0F : 0));
            const uint8_t rows[3] = {two, four, six};
            for (int j = 0; j < 9; j++) bits[j] = split ? (j % 3 == 2 ? 0 : uint8_t(rows[j / 3] & 0x77)) : rows[j / 3];
            if (tall) { uint8_t w[9]; memcpy(w, bits, 9); for (int j = 0; j < 9; j++) bits[j] = w[(j + (lower ? 9 : 0)) / 2]; }
        } else {
            static const uint8_t OTHERS[] = {0x23, 0xA3, 0x5B, 0, 0x5C, 0xBD, 0x5D, 0, 0x5E, 0, 0x5F, 0x23, 0x60, 0x97, 0x7B, 0xBC, 0x7C, 0, 0x7D, 0, 0x7E, 0xF7};
            uint8_t w[8]; memcpy(w, font[g], 8);
            for (size_t k = 0; k < sizeof OTHERS; k += 2) if (OTHERS[k] == g) {
                static const uint8_t ARROWS[][8] = {{0, 0x10, 0x20, 0x7E, 0x20, 0x10, 0, 0}, {0, 0x08, 0x04, 0x7E, 0x04, 0x08, 0, 0}, {0x10, 0x38, 0x54, 0x10, 0x10, 0x10, 0, 0}, {0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0, 0}, {0x60, 0x20, 0x60, 0x2A, 0x6E, 2, 0, 0}};
                if (OTHERS[k + 1]) memcpy(w, font[OTHERS[k + 1]], 8);
                else memcpy(w, ARROWS[g == 0x5B ? 0 : g == 0x5D ? 1 : g == 0x5E ? 2 : g == 0x7C ? 3 : 4], 8);
            }
            for (int j = 0; j < 9; j++) { const int k = tall ? (j + (lower ? 9 : 0)) / 2 : j; bits[j] = k < 8 ? w[k] : 0; }
        }
        cell(x, r, bits, uint8_t(f | 128), uint8_t(b | 128));
        if (m.spacing == 9) { uint8_t* o = at(r * 9 + 8) + x * 8; for (int i = 0; i < 8; i++) o[i] = uint8_t((bits[8] >> (7 - i) & 1 ? f : b) | 128); }
        if (after >= 0) { f = after; if (pics != pictures) held = 0; pictures = pics; hidden = false; }
    }
}

// ------------------------------------------------------------ the codes

void Vdu::back() {
    if (vdu5) { gx -= 8; if (gx < gl) { gx = gr - 7; gy += m.spacing; if (gy > gt) gy = gb + m.spacing - 1; } return; }
    if (cx > left) cx--;
    else { cx = right; if (cy > top) cy--; else scroll(left, top, right, bottom, 0, -1, true); }
}
void Vdu::onwards() {
    if (vdu5) { gx += 8; if (gx > gr) { gx = gl; gy -= m.spacing; if (gy < gb) gy = gt; } return; }
    if (cx >= right) { cx = left; newLine(); } else cx++;
}
void Vdu::moveCursor(int by) {
    if (cx > right) { cx = left; newLine(); }
    int n = (cy - top) * columns() + cx - left + by;
    n = std::clamp(n, 0, rowsOfText() * columns() - 1);
    cx = left + n % columns(); cy = top + n / columns();
}

void Vdu::write(uint8_t c) {
    if (printed) printed(c);
    if (need) {
        queue[queued++] = c;
        if (queued == need) { const int n = need; need = 0; queued = 0; (void)n; run(); }
        return;
    }
    static const uint8_t NEEDS[32] = {0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 5, 0, 0, 1, 9, 8, 5, 0, 0, 4, 4, 0, 2};
    if (c < 32) {
        code = c;
        if (NEEDS[c]) { need = NEEDS[c]; queued = 0; return; }
        run();
        return;
    }
    if (off) return;
    if (c == 127) {
        code = 127;
        run();
        return;
    }
    put(c);
}

void Vdu::run() {
    const uint8_t* q = queue;
    if (off && code != 6 && code != 1) return;
    auto word = [&](int i) { return int(int16_t(q[i] | q[i + 1] << 8)); };
    switch (code) {
        case 4: vdu5 = false; break;
        case 5: if (m.kind != TELETEXT) vdu5 = true; break;
        case 6: off = false; break;
        case 7: if (bell) bell(); break;
        case 8: if (cx > right && !vdu5) cx = right; else back(); break;
        case 9: onwards(); break;
        case 10: if (vdu5) { gy -= m.spacing; if (gy < gb) gy = gt; } else { if (cx > right) cx = right; newLine(); } break;
        case 11: if (vdu5) { gy += m.spacing; if (gy > gt) gy = gb + m.spacing - 1; } else if (cy > top) cy--; else scroll(left, top, right, bottom, 0, -1, true); break;
        case 12: if (vdu5) { clearGraphics(); gx = gl; gy = gt; } else { clearText(left, top, right, bottom); cx = left; cy = top; since = 0; } break;
        case 13: if (vdu5) gx = gl; else cx = left; break;
        case 14: paged = true; since = 0; break;
        case 15: paged = false; break;
        case 16: clearGraphics(); break;
        case 17: { const uint8_t c = q[0]; if (m.depth == 3) (c & 128 ? behind : fore) = c & 63; else (c & 128 ? behind : fore) = uint8_t(c & most()); break; }
        case 18: { const uint8_t c = q[1]; (c & 128 ? gBehind : gFore) = uint8_t(m.depth == 3 ? c & 63 : c & most()); (c & 128 ? gBehindHow : gForeHow) = uint8_t(q[0] >= 16 ? 0 : q[0] & 7); break; }
        case 19: {
            const uint32_t rgb = uint32_t(q[2]) | uint32_t(q[3]) << 8 | uint32_t(q[4]) << 16;
            if (q[1] < 16) { if (m.depth < 3) palette(q[0], EIGHT[q[1] & 7]); }
            else if (q[1] == 16 || q[1] == 17) palette(q[0], rgb);
            break;
        }
        case 20:
            usualColours(); greys();
            fore = gFore = m.depth == 3 ? 63 : m.depth == 2 ? 7 : uint8_t(most()); behind = gBehind = 0; foreTint = gForeTint = 3; behindTint = gBehindTint = 0; gForeHow = gBehindHow = 0;
            break;
        case 21: off = true; break;
        case 22: mode(q[0]); break;
        case 23: define(q); break;
        case 24: {
            const int l = (word(0) + ox) >> m.xeig, b = (word(2) + oy) >> m.yeig, r = (word(4) + ox) >> m.xeig, t = (word(6) + oy) >> m.yeig;
            if (l <= r && b <= t && l >= 0 && b >= 0 && r < m.w && t < m.h) { gl = l; gb = b; gr = r; gt = t; }
            break;
        }
        case 25: plot(q[0], word(1), word(3)); break;
        case 26: windows(); ox = oy = 0; break;
        case 28: textWindow(q[0], q[1], q[2], q[3]); break;
        case 29: ox = word(0); oy = word(2); break;
        case 30: if (vdu5) { gx = gl; gy = gt; } else { cx = left; cy = top; } break;
        case 31: if (vdu5) { gx = gl + q[0] * 8; gy = gt - q[1] * m.spacing; } else if (q[0] < columns() && q[1] < rowsOfText()) { cx = left + q[0]; cy = top + q[1]; } break;
        case 127:
            if (vdu5) { back(); const uint8_t c = graphicsInk(true); ink = c; how = 0; for (int y = 0; y < 8; y++) across(gx, gx + 7, gy - y); }
            else { if (cx > right) cx = right; else back(); if (m.kind == TELETEXT) { letters[cy][cx] = ' '; touch(cy * 9); } else clearText(cx, cy, cx, cy); }
            break;
    }
}

void Vdu::textWindow(int l, int b, int r, int t) {
    if (l > r || t > b || r >= m.cols || b >= m.rows) return;
    left = l; right = r; top = t; bottom = b;
    if (cx < left || cx > right || cy < top || cy > bottom) { cx = left; cy = top; }
}

void Vdu::define(const uint8_t* q) {
    if (q[0] >= 32) { memcpy(font[q[0]], q + 1, 8); return; }
    switch (q[0]) {
        case 0: if (q[1] == 10) cursorShape = (q[2] & 0x60) != 0x20; break;
        case 1: cursorOn = q[1] != 0; break;
        case 6: memcpy(dots, q + 1, 8); break;
        case 7: {                                    // moves the window's contents, or the screen's
            const int d = q[2];
            const int l = q[1] ? 0 : left, t = q[1] ? 0 : top, r = q[1] ? m.cols - 1 : right, b = q[1] ? m.rows - 1 : bottom;
            if (d == 0) scroll(l, t, r, b, 1, 0, true); else if (d == 1) scroll(l, t, r, b, -1, 0, true); else if (d == 2 || d == 6) scroll(l, t, r, b, 0, -1, true); else if (d == 3 || d == 7) scroll(l, t, r, b, 0, 1, true);
            break;
        }
        case 8: {                                    // clears part of the window
            auto place = [&](int base, int x, int y, bool ending) {
                int col = base & 1 && base != 2 ? cx : left, r = base == 1 ? cy : top;
                if (base == 0) { col = left; r = top; } else if (base == 1) { col = cx; r = cy; } else { col = left; r = bottom; }
                (void)ending;
                return (r - top + int8_t(y)) * columns() + col - left + int8_t(x);
            };
            const int from = std::max(0, place(q[1], q[3], q[4], false)), to = std::min(columns() * rowsOfText(), place(q[2], q[5], q[6], true));
            for (int i = from; i < to; i++) { const int col = left + i % columns(), r = top + i / columns(); clearText(col, r, col, r); }
            break;
        }
        case 9: case 10: break;                      // how it flashes
        case 11: break;
        case 17: {
            const uint8_t t = uint8_t(q[2] >> 6);
            if (q[1] == 0) foreTint = t; else if (q[1] == 1) behindTint = t; else if (q[1] == 2) gForeTint = t; else if (q[1] == 3) gBehindTint = t;
            else if (q[1] == 5) std::swap(fore, behind), std::swap(foreTint, behindTint);
            break;
        }
        case 25: case 26: case 27: break;
        default: break;
    }
}

uint32_t Vdu::variable(int n) const {
    switch (n) {
        case 0: return (m.kind == TELETEXT ? 2u : 0u) | (m.kind == GAPS ? 5u : 0u);
        case 1: return uint32_t(m.cols - 1);
        case 2: return uint32_t(m.rows - 1);
        case 3: return m.depth == 3 ? 63 : uint32_t(most());
        case 4: return m.xeig;
        case 5: return m.yeig;
        case 6: return uint32_t(m.w << m.depth) / 8;
        case 7: return uint32_t(m.w << m.depth) / 8 * uint32_t(m.h);
        case 9: case 10: return m.depth;
        case 11: return uint32_t(m.w - 1);
        case 12: return uint32_t(m.h - 1);
        case 128: return uint32_t(gl);
        case 129: return uint32_t(gb);
        case 130: return uint32_t(gr);
        case 131: return uint32_t(gt);
        case 132: return uint32_t(left);
        case 133: return uint32_t(bottom);
        case 134: return uint32_t(right);
        case 135: return uint32_t(top);
        case 136: return uint32_t(ox);
        case 137: return uint32_t(oy);
        case 138: return uint32_t(ex[0]);
        case 139: return uint32_t(ey[0]);
        case 140: return uint32_t(px[2]);
        case 141: return uint32_t(py[2]);
        case 142: return uint32_t(px[1]);
        case 143: return uint32_t(py[1]);
        case 144: return uint32_t(px[0]);
        case 145: return uint32_t(py[0]);
        case 150: return uint32_t(m.w << m.depth) / 8 * uint32_t(m.h);
        case 151: return gForeHow;
        case 152: return gBehindHow;
        case 153: return gFore;
        case 154: return gBehind;
        case 155: return fore;
        case 156: return behind;
        case 157: return uint32_t(gForeTint) << 6;
        case 158: return uint32_t(gBehindTint) << 6;
        case 159: return uint32_t(foreTint) << 6;
        case 160: return uint32_t(behindTint) << 6;
        case 161: return 63;
        case 162: case 163: case 166: return 8;
        case 164: case 165: return 8;
        case 167: return m.spacing;
        case 256: return uint32_t(columns());
        case 257: return uint32_t(rowsOfText());
        default: return 0;
    }
}

// ------------------------------------------------------------ drawing: in dots, from the bottom left

void Vdu::dot(int x, int y) {
    if (x < gl || x > gr || y < gb || y > gt) return;
    uint8_t& p = at(m.h - 1 - y)[x];
    const uint8_t was = m.depth == 2 ? p & 15 : p, all = uint8_t(most());
    switch (how) {
        case 0: p = uint8_t(ink); break;
        case 1: p = was | uint8_t(ink); break;
        case 2: p = was & uint8_t(ink); break;
        case 3: p = was ^ uint8_t(ink); break;
        case 4: p = was ^ all; break;
        case 5: return;
        case 6: p = uint8_t(was & ~ink & all); break;
        case 7: p = uint8_t((was | (~ink & all))); break;
    }
    touch(m.h - 1 - y);
}

void Vdu::across(int x0, int x1, int y) {
    if (x0 > x1) std::swap(x0, x1);
    if (y < gb || y > gt || x1 < gl || x0 > gr) return;
    x0 = std::max(x0, gl); x1 = std::min(x1, gr);
    if (!how) { memset(at(m.h - 1 - y) + x0, ink, size_t(x1 - x0 + 1)); touch(m.h - 1 - y); return; }
    for (int x = x0; x <= x1; x++) dot(x, y);
}

// style: 1 leaves out the last dot, 2 is dotted, 4 leaves out the first.
void Vdu::lineTo(int x0, int y0, int x1, int y1, int style) {
    if ((x0 < gl && x1 < gl) || (x0 > gr && x1 > gr) || (y0 < gb && y1 < gb) || (y0 > gt && y1 > gt)) return;
    if (y0 == y1 && !(style & 7)) { across(x0, x1, y0); return; }
    const int64_t dx = std::abs(int64_t(x1) - x0), dy = std::abs(int64_t(y1) - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int64_t e = dx - dy, n = std::max(dx, dy);
    int x = x0, y = y0;
    // One that starts a long way off: as much of that as can be is passed over.
    if (n > 5000) {
        const int64_t ax = x < gl ? gl - x : x > gr ? x - gr : 0, ay = y < gb ? gb - y : y > gt ? y - gt : 0;
        int64_t skip = dx >= dy ? (sx > 0 ? (x < gl ? ax : 0) : (x > gr ? ax : 0)) : (sy > 0 ? (y < gb ? ay : 0) : (y > gt ? ay : 0));
        skip = std::max<int64_t>(0, std::min(skip, n) - 1);
        if (skip) { if (dx >= dy) { x += int(sx * skip); y += int(sy * (dy * skip / n)); } else { y += int(sy * skip); x += int(sx * (dx * skip / n)); } n -= skip; }
    }
    for (int64_t i = 0; i <= n; i++) {
        bool on = !(style & 4 && i == 0) && !(style & 1 && i == n);
        if (style & 2) { on = on && dots[dotAt >> 3 & 7] >> (7 - (dotAt & 7)) & 1; dotAt = (dotAt + 1) % dotLength; }
        if (on) dot(x, y);
        else if ((x > gr && sx > 0) || (x < gl && sx < 0 && dx)) { if (!(style & 2)) break; }
        const int64_t e2 = 2 * e;
        if (e2 > -dy) { e -= dy; x += sx; }
        if (e2 < dx) { e += dx; y += sy; }
        if ((sx > 0 && x > gr && dx) || (sx < 0 && x < gl && dx) || (sy > 0 && y > gt && dy) || (sy < 0 && y < gb && dy)) break;
    }
}

void Vdu::triangle(int x0, int y0, int x1, int y1, int x2, int y2) {
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
    if (y1 > y2) { std::swap(x1, x2); std::swap(y1, y2); }
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
    if (y2 < gb || y0 > gt) return;
    if (y0 == y2) { across(std::min({x0, x1, x2}), std::max({x0, x1, x2}), y0); return; }
    auto where = [](int xa, int ya, int xb, int yb, int y) { const int64_t n = 2 * int64_t(xb - xa) * (y - ya) + (yb - ya), d = 2 * int64_t(yb - ya); return xa + int(n >= 0 ? n / d : -((-n + d - 1) / d)); };
    for (int y = std::max(y0, gb); y <= std::min(y2, gt); y++) {
        const int a = where(x0, y0, x2, y2, y);
        const int b = y < y1 || y1 == y2 ? (y0 == y1 ? x1 : where(x0, y0, x1, y1, y)) : where(x1, y1, x2, y2, y);
        if (y == y1) { across(std::min({a, b, x1}), std::max({a, b, x1}), y); continue; }
        across(a, b, y);
    }
}

void Vdu::parallelogram(int x0, int y0, int x1, int y1, int x2, int y2) {
    // Each row only once, or drawing by exclusive or would undo itself along the join.
    const int64_t X3 = int64_t(x0) + x2 - x1, Y3 = int64_t(y0) + y2 - y1;
    const int x[4] = {x0, x1, x2, int(X3)}, y[4] = {y0, y1, y2, int(Y3)};
    const int lo = std::max(gb, *std::min_element(y, y + 4)), hi = std::min(gt, *std::max_element(y, y + 4));
    for (int r = lo; r <= hi; r++) {
        int64_t a = INT32_MAX, b = INT32_MIN;
        for (int i = 0; i < 4; i++) {
            const int j = (i + 1) & 3, ya = y[i], yb = y[j];
            if (r < std::min(ya, yb) || r > std::max(ya, yb)) continue;
            if (ya == yb) { a = std::min<int64_t>({a, x[i], x[j]}); b = std::max<int64_t>({b, x[i], x[j]}); continue; }
            const int64_t at_ = x[i] + int64_t(x[j] - x[i]) * (r - ya) / (yb - ya);
            a = std::min(a, at_); b = std::max(b, at_);
        }
        if (a <= b) across(int(std::clamp<int64_t>(a, -100000, 100000)), int(std::clamp<int64_t>(b, -100000, 100000)), r);
    }
}

namespace {
uint32_t root(uint64_t v) { uint64_t r = 0, b = uint64_t(1) << 62; while (b > v) b >>= 2; while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return uint32_t(r); }
}

// a: half its width, in 256ths of a dot. b: half its height. shear: how far along the top of it is.
void Vdu::ellipse(int x, int y, int64_t a, int b, int shear, bool filled) {
    b = std::abs(b); a = std::llabs(a);
    if (b > 100000 || a > (int64_t(100000) << 8)) return;
    int wasL = 0, wasR = 0;
    bool first = true;
    auto half = [&](int j) { return b ? int64_t(uint64_t(a) * root((uint64_t(b) * b - uint64_t(j) * j) << 16) / uint32_t(b) >> 8) : a; };
    for (int j = b; j >= -b; j--) {
        const int64_t w = half(std::abs(j)), c = (int64_t(x) << 8) + (b ? int64_t(shear) * 256 * j / b : 0);
        const int l = int((c - w + 128) >> 8), r = int((c + w + 128) >> 8);
        if (filled) { across(l, r, y + j); continue; }
        // The outline: each side goes as far as the last row's.
        if (first) across(l, r, y + j);
        else if (j == -b) { across(l, r, y + j); if (wasL < l - 1) across(wasL + 1, l - 1, y + j); if (wasR > r + 1) across(r + 1, wasR - 1, y + j); }
        else {
            const int l1 = l < wasL ? std::max(l, wasL - 1) : l, r1 = r > wasR ? std::min(r, wasR + 1) : r;
            int la = l, lb = l1 , ra = r1, rb = r;
            // Going in again, what's above it is drawn over the gap instead.
            if (l > wasL + 1) { la = wasL + 1; lb = l; }
            if (r < wasR - 1) { ra = r; rb = wasR - 1; }
            if (lb >= ra) across(la, rb, y + j); else { across(la, lb, y + j); across(ra, rb, y + j); }
        }
        wasL = l; wasR = r; first = false;
    }
}

// 0: an arc, 1: a segment, 2: a sector. From the start, anticlockwise to the line from the middle through the last place.
void Vdu::arc(int kind, const int* X, const int* Y) {
    const int64_t cx_ = X[2], cy_ = Y[2], sx = X[1] - cx_, sy = Y[1] - cy_, tx = X[0] - cx_, ty = Y[0] - cy_;
    // Everything's measured in units of the shorter side of a dot, as they aren't square.
    const int k = m.xeig > m.yeig ? 0 : 1, q = std::abs(m.xeig - m.yeig);
    const int64_t mx = k ? 1 : int64_t(1) << q, my = k ? int64_t(1) << q : 1;
    const int64_t r2 = sx * sx * mx * mx + sy * sy * my * my;
    if (r2 > int64_t(4000000000)) return;
    const int64_t r = root(uint64_t(r2) * 4 + 1) / 2 + 0;
    const int up = int(r / my) + 1, wide_ = int(r / mx) + 1;
    const int64_t SX = sx * mx, SY = sy * my, TX = tx * mx, TY = ty * my;
    const int64_t turn = SX * TY - SY * TX;
    auto within = [&](int64_t x, int64_t y) {        // is it on the way from the start to the end?
        const int64_t a = SX * y - SY * x, b = x * TY - y * TX;
        return turn > 0 || (turn == 0 && SX * TX + SY * TY < 0) ? a >= 0 && b >= 0 : !(a < 0 && b < 0) || (turn == 0 && a == 0);
    };
    // The end's on the circle, however far off the place that was given is.
    const int64_t tl = root(uint64_t(TX * TX + TY * TY));
    const int64_t EX = tl ? TX * r / tl : SX, EY = tl ? TY * r / tl : SY;
    if (kind == 0) {
        // Round the edge, a dot at a time: whichever of a row's ends belong to it.
        const int lo = int(std::max<int64_t>(-up, gb - cy_ - 1)), hi = int(std::min<int64_t>(up, gt - cy_ + 1));
        if (lo > hi) return;
        std::vector<int> edge(size_t(hi - lo + 1) * 2, INT32_MAX);
        for (int j = lo; j <= hi; j++) { const int64_t Y_ = j * my, h = r * r + r - Y_ * Y_; if (h < 0) continue; const int w = int(root(uint64_t(h)) / uint32_t(mx)); edge[size_t(j - lo) * 2] = -w; edge[size_t(j - lo) * 2 + 1] = w; }
        for (int j = std::max(lo, int(gb - cy_)); j <= std::min(hi, int(gt - cy_)); j++) for (int s = 0; s < 2; s++) {
            const int x = edge[size_t(j - lo) * 2 + size_t(s)];
            if (x == INT32_MAX) continue;
            auto other = [&](int d) { const int n = j + d; if (n < lo || n > hi || edge[size_t(n - lo) * 2] == INT32_MAX) return s ? -1 : 1; return edge[size_t(n - lo) * 2 + size_t(s)]; };
            const int o = j >= 0 ? other(1) : other(-1);     // the row further out: this one goes in as far as that
            int a = x, b = s ? std::min(x, o + 1) : std::max(x, o - 1);
            if ((j >= 0 && (j + 1 > hi || edge[size_t(j + 1 - lo) * 2] == INT32_MAX)) || (j <= 0 && (j - 1 < lo || edge[size_t(j - 1 - lo) * 2] == INT32_MAX))) b = s ? 1 : 0;
            if (a > b) std::swap(a, b);
            if (!s && b > 0) b = 0;
            for (int i = int(std::max<int64_t>(a, gl - cx_)); i <= std::min<int64_t>(b, gr - cx_); i++) if (within(i * mx, j * my)) dot(int(cx_) + i, int(cy_) + j);
        }
        return;
    }
    const int64_t CX = EX - SX, CY = EY - SY;        // the chord
    for (int j = int(std::max<int64_t>(-up, gb - cy_)); j <= std::min<int64_t>(up, gt - cy_); j++) {
        const int64_t Y_ = j * my, h = r * r + r - Y_ * Y_;
        if (h < 0) continue;
        const int w = std::min(wide_, int(root(uint64_t(h)) / uint32_t(mx)));
        int from = INT32_MAX;
        for (int i = int(std::max<int64_t>(-w, gl - cx_)), z = int(std::min<int64_t>(w + 1, gr - cx_ + 1)); i <= z; i++) {
            const int64_t X_ = i * mx;
            const bool in = i <= w && (kind == 2 ? within(X_, Y_) : CX * (Y_ - SY) - CY * (X_ - SX) <= 0);
            if (in && from == INT32_MAX) from = i;
            if (in && i == z) { across(int(cx_) + from, int(cx_) + i, int(cy_) + j); break; }
            if (!in && from != INT32_MAX) { across(int(cx_) + from, int(cx_) + i - 1, int(cy_) + j); from = INT32_MAX; }
        }
    }
}

void Vdu::flood(int x, int y, bool untilFore) {
    const int stop = untilFore ? graphicsInk(false) : graphicsInk(true);
    // Until the foreground's met; or as long as it's the background.
    auto open = [&](int a, int b) { if (a < gl || a > gr || b < gb || b > gt) return false; const int v = raw(a, b); return untilFore ? v != stop : v == stop; };
    if (!open(x, y)) return;
    // If what it leaves could be filled again it would never end.
    if (untilFore ? ink != stop || how : (ink == stop || how)) return;
    std::vector<std::pair<short, short>> todo{{short(x), short(y)}};
    while (!todo.empty()) {
        auto [a, b] = todo.back();
        todo.pop_back();
        if (!open(a, b)) continue;
        int l = a, r = a;
        while (open(l - 1, b)) l--;
        while (open(r + 1, b)) r++;
        across(l, r, b);
        for (int d : {-1, 1}) { bool was = false; for (int i = l; i <= r; i++) { const bool now = open(i, b + d); if (now && !was) todo.push_back({short(i), short(b + d)}); was = now; } }
    }
}

void Vdu::copy(int x0, int y0, int x1, int y1, int x, int y, bool move) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    x0 = std::max(x0, -2000); y0 = std::max(y0, -2000); x1 = std::min(x1, 4000); y1 = std::min(y1, 4000);
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0) return;
    std::vector<uint8_t> keep;
    const int l = std::max(x0, gl), r = std::min(x1, gr), b = std::max(y0, gb), t = std::min(y1, gt);
    if (l > r || b > t) return;
    const size_t each = size_t(r - l + 1);
    keep.reserve(each * size_t(t - b + 1));
    for (int j = b; j <= t; j++) { const uint8_t* p = at(m.h - 1 - j) + l; keep.insert(keep.end(), p, p + each); }
    if (move) { ink = graphicsInk(true); how = 0; for (int j = b; j <= t; j++) across(l, r, j); }
    size_t k = 0;
    for (int j = b; j <= t; j++, k += each) {
        const int to = y + j - y0;
        if (to < gb || to > gt) continue;
        const int from = x + l - x0, a = std::max(from, gl), z = std::min(from + int(each) - 1, gr);
        if (a <= z) { memcpy(at(m.h - 1 - to) + a, &keep[k + size_t(a - from)], size_t(z - a + 1)); touch(m.h - 1 - to); }
    }
}

void Vdu::clearGraphics() { if (m.kind == TELETEXT) return; ink = graphicsInk(true); how = gBehindHow; for (int y = gb; y <= gt; y++) across(gl, gr, y); }

void Vdu::graphicsLetter(uint8_t c) {
    ink = graphicsInk(false); how = gForeHow;
    for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) if (font[c][j] >> (7 - i) & 1) dot(gx + i, gy - j);
    onwards();
}

void Vdu::plot(int k, int x, int y) {
    x = std::clamp(x, -0x40000000, 0x3FFFFFFF); y = std::clamp(y, -0x40000000, 0x3FFFFFFF);
    if (!(k & 4) || (k >= 184 && k < 192 && !(k & 4))) { x = int(std::clamp<int64_t>(int64_t(x) + ex[0], -0x40000000, 0x3FFFFFFF)); y = int(std::clamp<int64_t>(int64_t(y) + ey[0], -0x40000000, 0x3FFFFFFF)); }
    for (int i = 2; i; i--) { px[i] = px[i - 1]; py[i] = py[i - 1]; ex[i] = ex[i - 1]; ey[i] = ey[i - 1]; }
    ex[0] = x; ey[0] = y;
    // Far beyond the screen there's nothing to be told apart.
    auto near_ = [](int64_t v) { return int(std::clamp<int64_t>(v, -60000, 60000)); };
    px[0] = near_((int64_t(x) + ox) >> m.xeig); py[0] = near_((int64_t(y) + oy) >> m.yeig);
    gx = px[0]; gy = py[0];
    const int what = k & 3, sort = k >> 3;
    if (m.kind == TELETEXT) return;
    if (what == 0 && !(k >= 184 && k < 192)) return;
    if (what == 2) { ink = most(); how = 4; } else { const bool b = what == 3; ink = graphicsInk(b); how = b ? gBehindHow : gForeHow; }
    const int X = px[0], Y = py[0], X1 = px[1], Y1 = py[1], X2 = px[2], Y2 = py[2];
    switch (sort) {
        case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7:
            if (sort == 2 || sort == 3) dotAt = 0;
            lineTo(X1, Y1, X, Y, (sort & 1 ? 1 : 0) | (sort & 2 ? 2 : 0) | (sort & 4 ? 4 : 0));
            break;
        case 8: dot(X, Y); break;
        case 9: case 11: case 13: case 15: {         // along both ways, until something else
            const int stop = graphicsInk(sort == 13), beside = graphicsInk(true);
            auto open = [&](int a) { const int v = raw(a, Y); return a >= gl && a <= gr && (sort == 9 ? v == beside : sort == 11 ? v != beside : sort == 13 ? v != graphicsInk(false) : v == graphicsInk(false)); };
            (void)stop;
            if (Y < gb || Y > gt) break;
            int l = X, r = X;
            if (sort == 11 || sort == 15) { while (open(r)) r++; r--; if (r >= X) across(X, r, Y); ex[0] = ((std::max(r, X)) << m.xeig) - ox; px[0] = std::max(r, X); break; }
            if (!open(X)) break;
            while (open(l - 1)) l--;
            while (open(r + 1)) r++;
            across(l, r, Y);
            break;
        }
        case 10: triangle(X2, Y2, X1, Y1, X, Y); break;
        case 12: for (int j = std::max(gb, std::min(Y, Y1)); j <= std::min(gt, std::max(Y, Y1)); j++) across(X1, X, j); break;
        case 14: parallelogram(X2, Y2, X1, Y1, X, Y); break;
        case 16: flood(X, Y, false); break;
        case 17: flood(X, Y, true); break;
        case 18: case 19: {
            const int64_t dx = int64_t(ex[0]) - ex[1], dy = int64_t(ey[0]) - ey[1];
            const uint64_t r2 = uint64_t(dx * dx + dy * dy);
            if (r2 >> 40) break;
            const uint32_t r = root(r2 << 16);       // in 256ths of a unit
            ellipse(X1, Y1, int64_t(r) >> m.xeig, int((r + (128u << m.yeig)) >> (8 + m.yeig)), 0, sort == 19);
            break;
        }
        case 20: case 21: case 22: { const int a[3] = {X, X1, X2}, b[3] = {Y, Y1, Y2}; arc(sort - 20, a, b); break; }
        case 23: {
            if (what == 0) break;
            copy(X2, Y2, X1, Y1, X, Y, what == 1);
            break;
        }
        case 24: case 25: ellipse(X2, Y2, (int64_t(ex[1]) - ex[2]) * 256 >> m.xeig, Y - Y2, X - X2, sort == 25); break;
        default: break;
    }
}

bool Vdu::point(int x, int y, int& colour, int& tint) const {
    const int64_t X = (int64_t(x) + ox) >> m.xeig, Y = (int64_t(y) + oy) >> m.yeig;
    colour = -1; tint = 0;
    if (X < gl || X > gr || Y < gb || Y > gt || m.kind == TELETEXT) return false;
    const int v = raw(int(X), int(Y));
    colour = m.depth == 3 ? v & 63 : v;
    tint = m.depth == 3 ? v & 0xC0 : 0;
    return true;
}
