// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "outlines.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>
#include "outlines.inc"

namespace letters {
namespace {
constexpr int COUNT = 95 + 96 + 10;
constexpr size_t STORE = 60000, ALL = 400000;        // bytes of drawn letters: for one font, as Glyph::at goes no further, and for the lot
constexpr int IN = 24, FINE = 4;                              // this many looks at each row of dots

struct Live {
    Font font;
    const Outline* o;
    int face, style, pixels;
    uint32_t used = 0;
    Glyph glyphs[COUNT];
    uint8_t made[(COUNT + 7) / 8] = {};
    std::vector<uint8_t> store;
};
std::vector<std::unique_ptr<Live>> live;
size_t total = 0;
uint32_t turn = 0;

struct Cross { int32_t x; int16_t next; int8_t way; };
std::vector<Cross> crossings;
std::vector<int16_t> rows;                           // where each row's crossings start, from left to right

void drop(Live& l) { total -= l.store.size(); l.store = {}; memset(l.made, 0, sizeof l.made); }

// Everything's in 256ths of a dot, and y goes down from the top of the line.
void edge(int x0, int y0, int x1, int y1) {
    if (y0 == y1) return;
    const int8_t way = y0 < y1 ? 1 : -1;
    if (way < 0) { std::swap(x0, x1); std::swap(y0, y1); }
    constexpr int STEP = 256 / FINE;
    int r = (y0 + STEP / 2 - 1) / STEP;              // the first whose middle isn't above it
    if (y0 + STEP / 2 - 1 < 0) r = 0;
    const int end = std::min(int(rows.size()), (y1 + STEP / 2 - 1) / STEP);
    if (r >= end) return;
    const int32_t slope = ((x1 - x0) * 256) / (y1 - y0);
    int32_t x = x0 * 256 + slope * (r * STEP + STEP / 2 - y0);
    for (; r < end; r++, x += slope * STEP) {
        if (crossings.size() > 30000) return;
        const int32_t at = x >> 8;
        int16_t* p = &rows[size_t(r)];
        // (By number, as there may be more of them than there were.)
        int16_t before = -1, i = *p;
        while (i >= 0 && crossings[size_t(i)].x < at) { before = i; i = crossings[size_t(i)].next; }
        crossings.push_back({at, i, way});
        const int16_t me = int16_t(crossings.size() - 1);
        if (before < 0) *p = me; else crossings[size_t(before)].next = me;
    }
}

void make(Live& l, int n) {
    const Outline& o = *l.o;
    Glyph& g = l.glyphs[n];
    const uint8_t* p = o.bits + o.at[n];
    // The top of an x and of an H are put on the edge of a row of dots, so that they're sharp.
    const int px = l.pixels, xTop = std::max(1, (o.x * px + 512) / 1024) * 256, capTop = std::max(xTop + 256, (o.cap * px + 512) / 1024 * 256), up = l.font.up * 256;
    auto down = [&](int y) { return up - (y <= 0 ? y * px / 4 : y <= o.x ? y * xTop / o.x : y <= o.cap ? xTop + (y - o.x) * (capTop - xTop) / (o.cap - o.x) : capTop + (y - o.cap) * px / 4); };
    auto along = [&](int x) { return x * px / 4 + IN * 256; };          // (some way in, as some start before their place)
    rows.assign(size_t(l.font.line + 2) * FINE, -1);
    crossings.clear();
    auto number = [&] { int v = *p++; if (v & 128) v = (v & 127) << 8 | *p++; return v; };
    auto back = [](int v) { return v & 1 ? -(v + 1) / 2 : v / 2; };
    struct P { int x, y; bool on; };
    static std::vector<P> c;
    const int bend = px < 24 ? 3 : px < 48 ? 5 : 8;
    int x = 0, y = 0, widest = 0;
    for (int k = *p++; k--;) {
        c.clear();
        for (int m = number(); m--;) { const int a = number(); x += back(a >> 1); y += back(number()); c.push_back({along(x), down(y), bool(a & 1)}); widest = std::max(widest, c.back().x); }
        const size_t s = c.size();
        // From somewhere that's on it: between two that aren't, it's half way.
        P first = c[0], at;
        size_t from = 0;
        if (!first.on) { const P& z = c[s - 1]; if (z.on) { first = z; from = s - 1; } else { first = {(first.x + z.x) / 2, (first.y + z.y) / 2, true}; from = s - 1; } }
        at = first;
        for (size_t i = 1; i <= s;) {
            const P a = i == s && c[from].on ? first : c[(from + i) % s];
            if (a.on) { edge(at.x, at.y, a.x, a.y); at = a; i++; continue; }
            P b = i + 1 > s ? first : (i + 1 == s && c[from].on) ? first : i == s ? first : c[(from + i + 1) % s];
            const bool shared = i < s && !b.on;
            if (shared) b = {(a.x + b.x) / 2, (a.y + b.y) / 2, true};
            P was = at;
            for (int t = 1; t <= bend; t++) {
                const int u = bend - t, d = bend * bend;
                const P q{(at.x * u * u + a.x * 2 * u * t + b.x * t * t) / d, (at.y * u * u + a.y * 2 * u * t + b.y * t * t) / d, true};
                edge(was.x, was.y, q.x, q.y);
                was = q;
            }
            at = b;
            i += shared ? 1 : 2;
        }
        edge(at.x, at.y, first.x, first.y);
    }
    const int wide = widest / 256 + 3, tall = l.font.line + 2;
    static std::vector<int16_t> cover;
    static std::vector<uint8_t> dots;
    dots.assign(size_t(wide * tall), 0);
    int left = wide, right = 0, top = tall, bottom = 0;
    for (int r = 0; r < tall; r++) {
        cover.assign(size_t(wide) + 1, 0);
        bool any = false;
        for (int f = 0; f < FINE; f++) {
            int in = 0, from = 0;
            for (int16_t i = rows[size_t(r * FINE + f)]; i >= 0; i = crossings[size_t(i)].next) {
                const Cross& q = crossings[size_t(i)];
                const int was = in;
                in += q.way;
                if (!was && in) from = q.x;
                else if (was && !in && q.x > std::max<int>(from, 0)) {
                    any = true;
                    const int a = std::max<int>(0, from), b = std::min<int>(wide * 256 - 1, q.x), i0 = a >> 8, i1 = b >> 8;
                    if (i0 == i1) cover[size_t(i0)] = int16_t(cover[size_t(i0)] + b - a);
                    else { cover[size_t(i0)] = int16_t(cover[size_t(i0)] + 256 - (a & 255)); for (int d = i0 + 1; d < i1; d++) cover[size_t(d)] = int16_t(cover[size_t(d)] + 256); cover[size_t(i1)] = int16_t(cover[size_t(i1)] + (b & 255)); }
                }
            }
        }
        if (!any) continue;
        for (int d = 0; d < wide; d++) {
            const int v = cover[size_t(d)] / FINE, shade = v < 38 ? 0 : v < 98 ? 1 : v < 165 ? 2 : 3;
            if (!shade) continue;
            dots[size_t(r * wide + d)] = uint8_t(shade);
            left = std::min(left, d); right = std::max(right, d + 1); top = std::min(top, r); bottom = std::max(bottom, r + 1);
        }
    }
    if (right <= left) left = right = top = bottom = 0;
    const int across = (right - left + 3) / 4;
    const size_t need = size_t(across * (bottom - top));
    if (l.store.size() + need > STORE) drop(l);
    while (total + need > ALL) {                     // the one that's been used least lately
        Live* old = nullptr;
        for (auto& k : live) if (k.get() != &l && !k->store.empty() && (!old || k->used < old->used)) old = k.get();
        if (!old) break;
        drop(*old);
    }
    g.at = uint16_t(l.store.size()); g.left = int8_t(std::clamp(left - IN, -128, 127)); g.top = uint8_t(top); g.width = uint8_t(std::min(255, right - left)); g.height = uint8_t(bottom - top);
    for (int r = top; r < bottom; r++) for (int b = 0; b < across; b++) {
        uint8_t v = 0;
        for (int d = 0; d < 4; d++) if (left + b * 4 + d < right) v = uint8_t(v | dots[size_t(r * wide + left + b * 4 + d)] << (d * 2));
        l.store.push_back(v);
    }
    total += need;
    l.font.bits = l.store.data();
    l.made[n / 8] = uint8_t(l.made[n / 8] | 1 << (n & 7));
}

void wanted(const Font& f, const Glyph& g) {
    Live& l = *reinterpret_cast<Live*>(const_cast<Font*>(&f));      // (it's the first thing in it)
    const int n = int(&g - l.glyphs);
    l.used = ++turn;
    if (!(l.made[n / 8] >> (n & 7) & 1)) make(l, n);
}
}

const Font& font(int face, int style, int pixels) {
    pixels = std::clamp(pixels, LEAST, MOST);
    face &= 3; style &= 3;
    for (auto& l : live) if (l->pixels == pixels && l->face == face && l->style == style) return l->font;
    auto l = std::make_unique<Live>();
    const Outline& o = OUTLINES[face][style];
    l->o = &o; l->face = face; l->style = style; l->pixels = pixels;
    const int up = (o.up * pixels + 512) / 1024, down = (o.down * pixels + 512) / 1024;
    l->font = {nullptr, l->glyphs, up, up + down, wanted};
    for (int i = 0; i < COUNT; i++) l->glyphs[i] = {0, uint8_t(std::min(255, (o.wide[i] * pixels + 1024) / 2048)), 0, 0, 0, 0};
    live.push_back(std::move(l));
    return live.back()->font;
}
void forget() { live.clear(); total = 0; crossings = {}; rows = {}; }

int faceOf(const char* name) {
    std::string n;
    for (; *name; name++) if (*name != ' ') n += *name >= 'A' && *name <= 'Z' ? char(*name + 32) : *name;
    auto has = [&](std::initializer_list<const char*> l) { for (const char* s : l) if (n.find(s) != n.npos) return true; return false; };
    if (has({"mono", "courier", "consolas", "typewriter", "console", "menlo", "cousine"})) return 3;
    if (has({"arial", "helvetica", "liberationsans", "verdana", "tahoma", "dejavusans", "arimo", "nimbussans", "swiss"})) return 1;
    if (has({"sans", "gothic"})) return 0;
    if (has({"times", "serif", "roman", "georgia", "cambria", "garamond", "palatino", "bookman", "bookantiqua", "century", "tinos", "minion", "baskerville", "dutch", "caladea", "constantia"})) return 2;
    return 0;
}
}
