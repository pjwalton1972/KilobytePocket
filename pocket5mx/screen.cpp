// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "screen.h"
#include "hardware.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
struct Mono { int w, h; const uint8_t* bits; };
#include "mono.inc"

int letter(uint32_t c) {
    if (c >= 32 && c < 127) return int(c - 32);
    if (c >= 161 && c < 256) return int(c - 161 + 95);
    static const uint16_t MORE[] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC};
    for (int i = 0; i < 9; i++) if (MORE[i] == c) return 95 + 95 + i;
    return -1;
}
// Box drawing's arms: up, right, down and left. 1 is thin and 2 is thick or double.
int arms(uint32_t c) {
    static const uint16_t T[] = {
        0x0101, 0x0202, 0x1010, 0x2020, 0x0101, 0x0202, 0x1010, 0x2020, 0x0101, 0x0202, 0x1010, 0x2020,                      // 2500: lines, and dashed ones. (up right down left, a digit each)
        0x0110, 0x0210, 0x0120, 0x0220, 0x0011, 0x0012, 0x0021, 0x0022, 0x1100, 0x1200, 0x2100, 0x2200, 0x1001, 0x1002, 0x2001, 0x2002};    // 250C: corners
    if (c < 0x250C) return T[c - 0x2500];
    if (c < 0x251C) return T[c - 0x2500];
    if (c < 0x2524) return 0x1110;
    if (c < 0x252C) return 0x1011;
    if (c < 0x2534) return 0x0111;
    if (c < 0x253C) return 0x1101;
    if (c < 0x254C) return 0x1111;
    if (c < 0x2550) return c & 1 ? 0x0101 : 0x1010;
    switch (c) {
        case 0x2550: return 0x0202; case 0x2551: return 0x2020;
        case 0x2552: case 0x2553: case 0x2554: return 0x0220; case 0x2555: case 0x2556: case 0x2557: return 0x0022;
        case 0x2558: case 0x2559: case 0x255A: return 0x2200; case 0x255B: case 0x255C: case 0x255D: return 0x2002;
        case 0x255E: case 0x255F: case 0x2560: return 0x2220; case 0x2561: case 0x2562: case 0x2563: return 0x2022;
        case 0x2564: case 0x2565: case 0x2566: return 0x0222; case 0x2567: case 0x2568: case 0x2569: return 0x2202;
        case 0x256A: case 0x256B: case 0x256C: return 0x2222;
        case 0x256D: return 0x0110; case 0x256E: return 0x0011; case 0x256F: return 0x1001; case 0x2570: return 0x1100;
        case 0x2574: return 0x0001; case 0x2575: return 0x1000; case 0x2576: return 0x0100; case 0x2577: return 0x0010;
    }
    return 0x1111;
}
}

void Screen::size(int n) {
    kind = std::clamp(n, 0, SIZES - 1);
    const int c = std::min(ui::W / MONOS[kind].w, WIDEST), r = std::min(ui::H / MONOS[kind].h, TALLEST);
    auto fit = [&](std::vector<Cell>& v, int skip) {
        std::vector<Cell> k(size_t(c * r));
        if (!v.empty()) for (int j = 0; j < std::min(r, lines - skip); j++) for (int i = 0; i < std::min(c, cols); i++) k[size_t(j * c + i)] = v[size_t((j + skip) * cols + i)];
        v = std::move(k);
    };
    const int skip = cells.empty() ? 0 : std::max(0, y - r + 1);
    fit(cells, skip);
    if (full || !other.empty()) fit(other, 0);
    cols = c; lines = r;
    y -= skip;
    x = std::min(x, cols - 1); y = std::clamp(y, 0, lines - 1);
    top = 0; bottom = lines - 1; waiting = false;
    savedX = std::min(savedX, cols - 1); savedY = std::min(savedY, lines - 1);
    shown.assign(size_t(cols * lines), Cell());
    gone.assign(size_t(cols * KEPT), Cell()); goneAt = goneRows = 0; back = 0;
    tabs.assign(size_t(cols), false);
    for (int i = 8; i < cols; i += 8) tabs[size_t(i)] = true;
    fresh = true;
}

void Screen::reset() {
    a = savedA = 0; x = y = savedX = savedY = 0; top = 0; bottom = lines - 1;
    wrap = visible = true; waiting = insert = origin = full = arrowsAreApp = pasteIsMarked = false;
    lineDrawing[0] = lineDrawing[1] = false; charset = 0; state = 0; more = 0; back = 0;
    other.clear(); reply.clear();
    std::fill(cells.begin(), cells.end(), Cell());
    goneAt = goneRows = 0;
    fresh = true;
}

// ------------------------------------------------------------ what comes

void Screen::write(std::string_view s) {
    for (char ch : s) {
        const uint8_t c = uint8_t(ch);
        if (state == 4 || state == 5) {              // a title and suchlike, to a bell or Esc and a backslash
            if (c == 7 || (state == 5 && c == '\\')) state = 0; else state = c == 27 ? 5 : 4;
            continue;
        }
        if (c < 32 || c == 127) { more = 0; if (c == 27) { state = 1; between = 0; } else if (c == 24 || c == 26) state = 0; else control(c); continue; }
        switch (state) {
            case 1: escape(c); continue;
            case 2: command(c); continue;
            case 3: if (between == '(' || between == ')') lineDrawing[between == ')'] = c == '0'; else if (between == '#' && c == '8') { std::fill(cells.begin(), cells.end(), Cell{'E', 0}); } state = 0; continue;
        }
        if (more && (c & 0xC0) == 0x80) { code = code << 6 | (c & 63); if (!--more) put(code); continue; }
        if (more) { more = 0; put(0xFFFD); }
        if (c < 0x80) put(lineDrawing[charset] && c >= 0x60 ? [&] {
            static const uint16_t D[] = {0x25C6, 0x2592, '?', '?', '?', '?', 0xB0, 0xB1, '?', '?', 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x2500, 0x2500, 0x2500, 0x2500, 0x2500, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x3C0, 0x2260, 0xA3, 0xB7};
            return uint32_t(D[c - 0x60]); }() : c);
        else if (c >= 0xF0) { code = c & 7; more = 3; }
        else if (c >= 0xE0) { code = c & 15; more = 2; }
        else if (c >= 0xC2) { code = c & 31; more = 1; }
        else put(0xFFFD);
    }
}

void Screen::put(uint32_t c) {
    if ((c >= 0x300 && c < 0x370) || (c >= 0x200B && c < 0x2010) || c == 0xFE0F || c == 0xFEFF) return;        // these take no room
    const bool two = (c >= 0x1100 && c < 0x1160) || (c >= 0x2E80 && c < 0xA4D0) || (c >= 0xAC00 && c < 0xD7A4) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFE30 && c < 0xFE70) || (c >= 0xFF00 && c < 0xFF61) || (c >= 0x1F300 && c < 0x1FAFF);
    last = c;
    if (waiting && wrap) { x = 0; feedLine(); }
    waiting = false;
    if (two && x == cols - 1 && wrap) { x = 0; feedLine(); }
    Cell* r = row(y);
    const int n = two ? 2 : 1;
    if (insert) for (int i = cols - 1; i >= x + n; i--) r[i] = r[i - n];
    for (int i = 0; i < n && x + i < cols; i++) { r[x + i].c = uint16_t(i ? ' ' : c > 0xFFFF ? 0xFFFD : c); r[x + i].a = a; }
    if (x + n >= cols) { x = cols - 1; waiting = true; } else x += n;
}

void Screen::up(int from, int to, int n) {
    n = std::min(n, to - from + 1);
    if (n <= 0) return;
    if (!from && !full && to == lines - 1) for (int i = 0; i < n; i++) {
        std::copy(row(i), row(i) + cols, gone.begin() + long(goneAt * size_t(cols)));
        goneAt = (goneAt + 1) % KEPT; goneRows = std::min<size_t>(goneRows + 1, KEPT);
        if (back) back = std::min(back + 1, int(goneRows));
    }
    std::copy(row(from + n), row(from) + (to - from + 1) * cols, row(from));
    std::fill(row(to - n + 1), row(to - n + 1) + n * cols, blank());
}
void Screen::down(int from, int to, int n) {
    n = std::min(n, to - from + 1);
    if (n <= 0) return;
    std::copy_backward(row(from), row(from) + (to - from + 1 - n) * cols, row(from) + (to - from + 1) * cols);
    std::fill(row(from), row(from) + n * cols, blank());
}
void Screen::feedLine() { if (y == bottom) up(top, bottom, 1); else if (y < lines - 1) y++; }
void Screen::clear(int from, int to) { from = std::max(from, 0); to = std::min(to, cols * lines); if (from < to) std::fill(cells.begin() + from, cells.begin() + to, blank()); }

void Screen::control(uint8_t c) {
    switch (c) {
        case 8: if (x) x--; waiting = false; break;
        case 9: do x++; while (x < cols - 1 && !tabs[size_t(x)]); x = std::min(x, cols - 1); break;
        case 10: case 11: case 12: feedLine(); waiting = false; break;
        case 13: x = 0; waiting = false; break;
        case 14: charset = 1; break;
        case 15: charset = 0; break;
    }
}

void Screen::escape(uint8_t c) {
    state = 0;
    switch (c) {
        case '[': state = 2; args.assign(1, 0); some = false; mark = between = 0; return;
        case ']': case 'P': case '_': case '^': case 'X': state = 4; return;
        case '(': case ')': case '#': case '*': case '+': case '%': case ' ': state = 3; between = char(c); return;
        case '7': savedX = x; savedY = y; savedA = a; savedLines = lineDrawing[0]; return;
        case '8': x = std::min(savedX, cols - 1); y = std::min(savedY, lines - 1); a = savedA; lineDrawing[0] = savedLines; waiting = false; return;
        case 'D': feedLine(); return;
        case 'E': x = 0; feedLine(); return;
        case 'M': if (y == top) down(top, bottom, 1); else if (y) y--; return;
        case 'H': tabs[size_t(x)] = true; return;
        case 'c': reset(); return;
    }
}

void Screen::modes(bool on) {
    for (int m : args) {
        if (mark != '?') { if (m == 4) insert = on; continue; }
        switch (m) {
            case 1: arrowsAreApp = on; break;
            case 6: origin = on; x = 0; y = on ? top : 0; break;
            case 7: wrap = on; break;
            case 25: visible = on; break;
            case 47: case 1047: swap(on); break;
            case 1049: if (on) { savedX = x; savedY = y; savedA = a; } swap(on); if (!on) { x = std::min(savedX, cols - 1); y = std::min(savedY, lines - 1); a = savedA; } break;
            case 2004: pasteIsMarked = on; break;
        }
    }
}

void Screen::swap(bool alternate) {
    if (alternate == full) return;
    if (alternate) { other = cells; std::fill(cells.begin(), cells.end(), Cell()); }
    else if (other.size() == cells.size()) cells = other;
    full = alternate;
    back = 0;
}

void Screen::colours() {
    for (size_t i = 0; i < args.size(); i++) {
        const int n = args[i];
        if (!n) a = 0;
        else if (n == 1) a |= BOLD;
        else if (n == 2) a |= DIM;
        else if (n == 4) a |= UNDER;
        else if (n == 7) a |= REVERSE;
        else if (n == 8) a |= HIDDEN;
        else if (n == 22) a &= uint8_t(~(BOLD | DIM));
        else if (n == 24) a &= uint8_t(~UNDER);
        else if (n == 27) a &= uint8_t(~REVERSE);
        else if (n == 28) a &= uint8_t(~HIDDEN);
        else if (n == 38 || n == 48) {
            // One of 256, or any. There are only greys here, so all that matters is whether there's something behind the letters.
            const bool behind = n == 48;
            if (!behind) a &= uint8_t(~(DIM | BLACK));
            if (!behind && i + 2 < args.size() && args[i + 1] == 5 && (args[i + 2] == 0 || args[i + 2] == 16 || args[i + 2] == 232)) a |= BLACK;
            if (i + 2 < args.size() && args[i + 1] == 5) { const int c = args[i + 2]; if (behind) a = uint8_t((a & ~TINT) | (c == 0 || c == 16 ? 0 : TINT)); i += 2; }
            else if (i + 4 < args.size() && args[i + 1] == 2) { if (behind) a = uint8_t((a & ~TINT) | (args[i + 2] + args[i + 3] + args[i + 4] < 60 ? 0 : TINT)); i += 4; }
            else return;
        }
        else if (n == 30) a = uint8_t((a & ~DIM) | BLACK);
        else if (n == 90) a = uint8_t((a & ~BLACK) | DIM);
        else if ((n >= 30 && n <= 39) || (n > 90 && n <= 97)) a &= uint8_t(~(DIM | BLACK));
        else if (n == 49 || n == 40) a &= uint8_t(~TINT);
        else if ((n > 40 && n <= 47) || (n >= 100 && n <= 107)) a |= TINT;
    }
}

void Screen::command(uint8_t c) {
    if (c >= '0' && c <= '9') { args.back() = std::min(args.back() * 10 + c - '0', 9999); some = true; return; }
    if (c == ';' || c == ':') { if (args.size() < 16) args.push_back(0); return; }
    if (c >= '<' && c <= '?') { mark = char(c); return; }
    if (c < 0x40) { between = char(c); return; }
    state = 0;
    const int n = arg(0, 1);
    if (between) { if (between == '!' && c == 'p') { const auto k = cells; a = 0; insert = origin = false; wrap = visible = true; top = 0; bottom = lines - 1; } return; }
    if (mark && c != 'h' && c != 'l' && !(mark == '?' && (c == 'J' || c == 'K' || c == 'n')) && !(mark == '>' && c == 'c')) return;
    auto go = [&](int nx, int ny) { x = std::clamp(nx, 0, cols - 1); y = std::clamp(ny, 0, lines - 1); waiting = false; };
    switch (c) {
        case 'A': go(x, std::max(y - n, y >= top ? top : 0)); break;
        case 'B': case 'e': go(x, std::min(y + n, y <= bottom ? bottom : lines - 1)); break;
        case 'C': case 'a': go(x + n, y); break;
        case 'D': go(x - n, y); break;
        case 'E': go(0, y + n); break;
        case 'F': go(0, y - n); break;
        case 'G': case '`': go(n - 1, y); break;
        case 'H': case 'f': go(arg(1, 1) - 1, n - 1 + (origin ? top : 0)); break;
        case 'd': go(x, n - 1 + (origin ? top : 0)); break;
        case 'I': for (int i = 0; i < std::min(n, cols); i++) control(9); break;
        case 'Z': for (int i = 0; i < std::min(n, cols); i++) { do x--; while (x > 0 && !tabs[size_t(x)]); x = std::max(x, 0); } break;
        case 'J': { const int at = y * cols + x; if (args[0] == 0) clear(at, cols * lines); else if (args[0] == 1) clear(0, at + 1); else if (args[0] == 2) clear(0, cols * lines); else { goneRows = goneAt = 0; back = 0; } break; }
        case 'K': { const int at = y * cols; if (args[0] == 0) clear(at + x, at + cols); else if (args[0] == 1) clear(at, at + x + 1); else clear(at, at + cols); break; }
        case 'L': if (y >= top && y <= bottom) { down(y, bottom, n); x = 0; } break;
        case 'M': if (y >= top && y <= bottom) { const bool f = full; full = true; up(y, bottom, n); full = f; x = 0; } break;
        case 'S': up(top, bottom, n); break;
        case 'T': down(top, bottom, n); break;
        case 'P': { Cell* r = row(y); const int k = std::min(n, cols - x); std::copy(r + x + k, r + cols, r + x); std::fill(r + cols - k, r + cols, blank()); break; }
        case '@': { Cell* r = row(y); const int k = std::min(n, cols - x); std::copy_backward(r + x, r + cols - k, r + cols); std::fill(r + x, r + x + k, blank()); break; }
        case 'X': clear(y * cols + x, y * cols + std::min(x + n, cols)); break;
        case 'b': for (int i = 0; i < std::min(n, cols * lines); i++) put(last); break;
        case 'g': if (args[0] == 3) tabs.assign(size_t(cols), false); else tabs[size_t(x)] = false; break;
        case 'h': modes(true); break;
        case 'l': modes(false); break;
        case 'm': colours(); break;
        case 'n': if (args[0] == 6) reply += "\x1b[" + std::to_string(y + 1) + ";" + std::to_string(x + 1) + "R"; else if (args[0] == 5) reply += "\x1b[0n"; break;
        case 'c': reply += mark == '>' ? "\x1b[>0;1;0c" : "\x1b[?6c"; break;
        case 'r': { const int t = n - 1, b = std::min(arg(1, lines), lines) - 1; if (t < b) { top = t; bottom = b; go(0, origin ? top : 0); } break; }
        case 's': savedX = x; savedY = y; savedA = a; break;
        case 'u': go(savedX, savedY); a = savedA; break;
        case 't': if (args[0] == 18) reply += "\x1b[8;" + std::to_string(lines) + ";" + std::to_string(cols) + "t"; break;
    }
}

bool Screen::look(int by) {
    const int to = std::clamp(back + by, 0, full ? 0 : int(goneRows));
    if (to == back) return false;
    back = to;
    return true;
}

std::string Screen::text() const {
    std::string s;
    for (int j = 0; j < lines; j++) {
        std::string l;
        for (int i = 0; i < cols; i++) l += ui::utf8(cells[size_t(j * cols + i)].c);
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------ on the 5mx's screen

void Screen::letterSize(int n, int& w, int& h) { w = MONOS[n].w; h = MONOS[n].h; }

void Screen::drawCell(int kind, int px, int py, Cell c, bool cursor) {
    const Mono& m = MONOS[kind];
    const int wide = m.w, high = m.h;
    // Letters are black on nothing. Any colour behind them is a light grey, and what's reversed is nothing on black.
    int behind = c.a & TINT ? 1 : 0, ink = c.a & DIM ? 2 : 3;
    if (bool(c.a & REVERSE) != ((c.a & (TINT | BLACK)) == (TINT | BLACK))) { behind = 3; ink = 0; }       // black on a colour is what's chosen, usually
    if (cursor) { behind = 3 - behind; if (behind == 2) behind = 3; ink = behind == 3 ? 0 : 3; }
    ui::fill(px, py, wide, high, behind);
    const uint32_t ch = c.c;
    if (ch == ' ' || ch == 0xA0 || c.a & HIDDEN) { if (c.a & UNDER) ui::fill(px, py + high - 1, wide, 1, ink); return; }
    const int n = letter(ch);
    if (n >= 0) {
        const int each = (wide * 2 + 7) / 8;
        const uint8_t* b = m.bits + n * each * high;
        const int shift = (px & 3) * 2;
        for (int j = 0; j < high; j++, b += each) {
            uint32_t v = b[0] | uint32_t(b[1]) << 8 | (each > 2 ? uint32_t(b[2]) << 16 : 0) | (each > 3 ? uint32_t(b[3]) << 24 : 0);
            if (!v) continue;
            if (c.a & BOLD) v |= (v << 2) & (wide == 16 ? ~0u : (1u << wide * 2) - 1);
            // From how much ink each dot has, to a shade between what's behind and the ink's.
            uint32_t mask, dots;
            if (ink == 3 && !behind) { dots = v; mask = v | (v >> 1 & 0x55555555); mask = (mask & 0x55555555) * 3; }
            else if (ink == 0 && behind == 3) { mask = ((v | v >> 1) & 0x55555555) * 3; dots = ~v & mask; }
            else { const uint32_t strong = (v >> 1 & 0x55555555) * 3; mask = strong; dots = strong & (uint32_t(ink) * 0x55555555u); }
            uint8_t* o = hw::screen + (py + j) * hw::LINE + px / 4;
            uint64_t M = uint64_t(mask) << shift, D = uint64_t(dots) << shift;
            for (; M; M >>= 8, D >>= 8, o++) *o = uint8_t((*o & ~uint8_t(M)) | uint8_t(D));
        }
        if (c.a & UNDER) ui::fill(px, py + high - 1, wide, 1, ink);
        return;
    }
    const int cx = px + wide / 2, cy = py + high / 2;
    if (ch >= 0x2500 && ch < 0x2580) {
        const int d = arms(ch);
        auto thick = [](int k) { return k ? k : 0; };
        const int u = thick(d >> 12 & 15), r = thick(d >> 8 & 15), w = thick(d >> 4 & 15), l = thick(d & 15);
        if (u) ui::fill(cx, py, u, cy - py + 1, ink);
        if (w) ui::fill(cx, cy, w, py + high - cy, ink);
        if (l) ui::fill(px, cy, cx - px + 1, l, ink);
        if (r) ui::fill(cx, cy, px + wide - cx, r, ink);
        return;
    }
    if (ch >= 0x2580 && ch < 0x25A0) {
        if (ch == 0x2580) ui::fill(px, py, wide, high / 2, ink);
        else if (ch <= 0x2588) { const int h = high * int(ch - 0x2580) / 8; ui::fill(px, py + high - h, wide, h, ink); }
        else if (ch < 0x2590) ui::fill(px, py, wide * int(0x2590 - ch) / 8, high, ink);
        else if (ch == 0x2590) ui::fill(cx, py, px + wide - cx, high, ink);
        else if (ch <= 0x2593) { const int k = int(ch - 0x2590); ui::fill(px, py, wide, high, behind == 3 ? 3 - k : std::min(k, 2)); }
        else ui::fill(px, py, wide, high, 2);
        return;
    }
    switch (ch) {
        case 0x2190: case 0x2192: case 0x2191: case 0x2193: {
            const bool flat = ch == 0x2190 || ch == 0x2192, less = ch == 0x2190 || ch == 0x2191;
            const int s = std::min(wide, high) / 2 - 1;
            if (flat) ui::fill(cx - s, cy, s * 2 + 1, 1, ink); else ui::fill(cx, cy - s, 1, s * 2 + 1, ink);
            for (int k = 0; k <= s / 2 + 1; k++) { const int q = less ? -s + k : s - k; if (flat) { ui::fill(cx + q, cy - k, 1, 1, ink); ui::fill(cx + q, cy + k, 1, 1, ink); } else { ui::fill(cx - k, cy + q, 1, 1, ink); ui::fill(cx + k, cy + q, 1, 1, ink); } }
            return;
        }
        case 0x25B2: case 0x25B3: case 0x25B4: case 0x25BC: case 0x25BD: case 0x25BE: for (int k = 0; k < wide / 2; k++) ui::fill(cx - k, ch < 0x25B6 ? cy - wide / 4 + k : cy + wide / 4 - k, k * 2 + 1, 1, ink); return;
        case 0x25C6: case 0x25CF: case 0x25CB: case 0x2713: case 0x2714: case 0x25B6: case 0x25A0: case 0x2605: ui::fill(cx - 2, cy - 2, 5, 5, ink); return;
        default: ui::frame(px + 1, py + 1, wide - 2, high - 2, ink == 3 ? 2 : ink);        // there's no letter for it
    }
}

void Screen::draw(bool cursor) {
    const Mono& m = MONOS[kind];
    const int left = (ui::W - cols * m.w) / 2 & ~3, above = (ui::H - lines * m.h) / 2;
    if (fresh) { ui::fill(0, 0, ui::W, ui::H, 0); drawnX = drawnY = -1; }
    const int cx = cursor && visible && !back ? x : -1, cy = cx < 0 ? -1 : y;
    for (int j = 0; j < lines; j++) {
        const Cell* from = j < back ? &gone[((goneAt + KEPT - size_t(back) + size_t(j)) % KEPT) * size_t(cols)] : row(j - back);
        Cell* was = &shown[size_t(j * cols)];
        const bool here = j == cy || j == drawnY;
        if (!fresh && !here && std::equal(from, from + cols, was)) continue;
        for (int i = 0; i < cols; i++) {
            const bool on = j == cy && i == cx, wasOn = j == drawnY && i == drawnX;
            if (!fresh && from[i] == was[i] && on == wasOn) continue;
            if (fresh && from[i] == Cell() && !on) { was[i] = from[i]; continue; }
            was[i] = from[i];
            drawCell(kind, left + i * m.w, above + j * m.h, from[i], on);
        }
    }
    drawnX = cx; drawnY = cy;
    if (back) { const int h = std::max(10, ui::H * lines / (lines + int(goneRows))); ui::fill(ui::W - 3, 0, 3, ui::H, 0); ui::fill(ui::W - 3, (ui::H - h) * (int(goneRows) - back) / std::max(1, int(goneRows)), 3, h, 2); fresh = true; }
    else fresh = false;
}
