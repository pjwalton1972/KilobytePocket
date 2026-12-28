// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// See level9art.h. How they're kept is from the Level 9 interpreter by Glen Summers, David Kinder, Alan Staniforth, Simon Baldwin and
// Dieter Baron (GPL v2 or later).
#include "level9art.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace story {
namespace {
// Each of its pieces is a number, how long it is, and what to draw, which can be other pieces.
class Pen {
public:
    Pen(const uint8_t* d, uint32_t n, bool e, int w_, int h_) : data(d), size(n), early(e), w(w_), h(h_), dots(size_t(w_ * h_)) {}

    // As, if it's there, is the same at the size it was made for. A fill can get out through a line that's fallen differently at another, so
    // wherever there's a colour that isn't there or beside it in that one, it's from that one.
    bool draw(uint32_t n) { run(0); return run(n); }
    void mend(const Pen& as) {
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            const int c = (i * 2 + 1) * as.w / (w * 2), d = std::min(j * as.h / h, as.h - 1);
            uint8_t& o = dots[size_t(j * w + i)];
            bool near = as.dots[size_t(d * as.w + c)] == o;
            if (near) continue;
            for (int v = std::max(0, d - 1); v <= std::min(as.h - 1, d + 1); v++) for (int u = std::max(0, c - 1); u <= std::min(as.w - 1, c + 1); u++) near |= as.dots[size_t(v * as.w + u)] == o;
            if (!near) o = as.dots[size_t(d * as.w + c)];
        }
    }
    Greys greys() {
        Greys g;
        // Four colours for the screen's four greys, in order.
        static const uint8_t LIGHT[8] = {0, 76, 150, 226, 40, 105, 190, 255};
        uint8_t grey[4];
        for (int i = 0; i < 4; i++) {
            int below = 0;
            for (int j = 0; j < 4; j++) below += LIGHT[colours[j]] < LIGHT[colours[i]] && std::find(colours, colours + j, colours[j]) == colours + j;
            grey[i] = uint8_t(below);
        }
        const int most = *std::max_element(grey, grey + 4);
        for (uint8_t& v : grey) v = uint8_t(most ? (v * 3 + most / 2) / most * 85 : 0);
        for (uint8_t& d : dots) d = grey[d];
        g.w = w; g.h = h; g.dots = std::move(dots);
        return g;
    }

private:
    const uint8_t* data; uint32_t size; bool early; int w, h;
    std::vector<uint8_t> dots;
    uint8_t colours[4] = {0, 1, 2, 7};
    int ink = 3, over = 0, flip = 0, scale = 0x80, x = 0x1400, y = 0x1400;
    struct Back { uint32_t at; int scale; };
    std::vector<Back> stack; size_t scales = 0;      // scales: how many of them have one, as an early one can forget those

    bool find(uint32_t n, uint32_t& at) const {
        for (uint32_t a = 0; a + 3 < size;) {
            if (data[a] & 0x80) return false;
            if (uint32_t(data[a] << 4 | data[a + 1] >> 4) == n) { at = a + 3; return true; }
            const uint32_t l = uint32_t(data[a + 1] & 15) << 8 | data[a + 2];
            if (l < 3) return false;
            a += l;
        }
        return false;
    }
    int across(int v) const { return v * w >= 0 ? v * w / 0x2800 : -((-v * w + 0x27FF) / 0x2800); }
    int down(int v) const { return h - 1 - (v * h >= 0 ? v * h / 0x4000 : -((-v * h + 0x3FFF) / 0x4000)); }

    void to(int dx, int dy, bool pen) {
        if (flip & 2) dx = -dx;
        if (flip & 1) dy = -dy;
        const int fx = across(x), fy = down(y);
        x = std::clamp(x + ((dx * scale) & ~7), -0x20000, 0x20000); y = std::clamp(y + ((dy * scale) & ~7), -0x20000, 0x20000);
        if (pen && ink != over) line(fx, fy, across(x), down(y));
    }
    void line(int x1, int y1, int x2, int y2) {
        const int dx = std::abs(x2 - x1), dy = std::abs(y2 - y1), sx = x2 < x1 ? -1 : 1, sy = y2 < y1 ? -1 : 1, most = std::max(dx, dy), least = std::min(dx, dy);
        int b = 2 * least - most;
        for (int i = 0;; i++) {
            if (x1 >= 0 && x1 < w && y1 >= 0 && y1 < h) { uint8_t& d = dots[size_t(y1 * w + x1)]; if (d == over) d = uint8_t(ink); }
            if (i == most) return;
            if (b >= 0) { (dx >= dy ? y1 : x1) += dx >= dy ? sy : sx; b -= 2 * most; }
            b += 2 * least;
            (dx >= dy ? x1 : y1) += dx >= dy ? sx : sy;
        }
    }
    void fill(int c) {
        const int sx = across(x), sy = down(y);
        if (c == over || sx < 0 || sx >= w || sy < 0 || sy >= h || dots[size_t(sy * w + sx)] != over) return;
        std::vector<uint32_t> todo{uint32_t(sy) << 16 | uint32_t(sx)};
        while (!todo.empty()) {
            const int py = int(todo.back() >> 16); int px = int(todo.back() & 0xFFFF);
            todo.pop_back();
            uint8_t* r = &dots[size_t(py * w)];
            if (r[px] != over) continue;
            while (px && r[px - 1] == over) px--;
            bool up = false, dn = false;
            for (; px < w && r[px] == over; px++) {
                r[px] = uint8_t(c);
                if (py) { const bool o = r[px - w] == over; if (o && !up) todo.push_back(uint32_t(py - 1) << 16 | uint32_t(px)); up = o; }
                if (py + 1 < h) { const bool o = r[px + w] == over; if (o && !dn) todo.push_back(uint32_t(py + 1) << 16 | uint32_t(px)); dn = o; }
            }
        }
    }
    void piece(uint32_t n, uint32_t& a) {
        uint32_t t;
        if (stack.size() >= 100 || !find(n, t)) return;
        stack.push_back({a, scale});
        a = t;
    }

    bool run(uint32_t n) {
        uint32_t a;
        if (!find(n, a)) return false;
        auto next = [&]() -> int { return a < size ? data[a++] : 0xFF; };
        for (int left = 60000; left; left--) {
            const int v = next();
            if (v < 0xC0) {
                if (v >= 0x80) { piece(uint32_t(v & 0x3F), a); continue; }
                to((v >> 3 & 3) - (v & 0x20 ? 4 : 0), ((v & 3) << 2) - (v & 4 ? 16 : 0), v < 0x40);
                continue;
            }
            switch (v >> 3 & 7) {
                case 0: case 1: { const int q = v << 8 | next(); to((q >> 5 & 31) - (q & 0x400 ? 32 : 0), ((q & 15) << 2) - (q & 16 ? 64 : 0), !(v & 8)); break; }
                case 2: ink = v & 3; break;
                case 3: {
                    static const uint8_t TIMES[7] = {2, 4, 6, 7, 9, 12, 16};
                    if (v & 7) scale = std::min(255, scale * TIMES[(v & 7) - 1] >> 3); else { scale = 0x80; if (early) for (Back& b : stack) b.scale = -1; }
                    break;
                }
                case 4: fill(v & 7 ? v & 3 : ink); break;
                case 5: { const uint32_t q = uint32_t(v & 7) << 8; piece(q | uint32_t(next()), a); break; }
                case 6: flip = v & 4 ? flip ^ (v & 3) : v & 3; break;
                default: switch (v & 7) {
                    case 1: { const int q = next(); colours[q >> 3 & 3] = uint8_t(q & 7); break; }
                    case 3: x = 0x40 * next(); y = 0x40 * next(); break;
                    case 4: over = next() & 3; break;
                    case 5: if (!stack.empty() && stack.back().scale >= 0) scale = stack.back().scale; break;
                    case 7:
                        if (stack.empty()) return true;
                        a = stack.back().at;
                        if (stack.back().scale >= 0) scale = stack.back().scale;
                        stack.pop_back();
                }
            }
        }
        return true;
    }
};
}

bool findDrawings(const std::string& f, uint32_t& at, uint32_t& size) {
    const uint8_t* d = reinterpret_cast<const uint8_t*>(f.data());
    const uint32_t n = uint32_t(f.size());
    auto head = [&](uint32_t a) { return a + 3 < n && !(d[a] & 0x80) && !(d[a + 1] & 12) && d[a + 2] >= 4; };
    auto length = [&](uint32_t a) { return uint32_t(d[a + 1] & 15) << 8 | d[a + 2]; };
    for (uint32_t i = 4; i + 4 < n; i++) {
        if (d[i - 1] != 0xFF || !head(i)) continue;
        uint32_t a = i; int count = 0;
        while (head(a) && a + length(a) + 4 <= n && d[a + length(a) - 1] == 0xFF) { a += length(a); count++; }
        if (count <= 10) continue;
        at = i;
        for (uint32_t j = 4; j < 0x3FF && j <= i && d[i - j] != 0xFF; j++) if (length(i - j) == j) { at = i - j; break; }
        size = a - at;
        return true;
    }
    return false;
}

Greys drawing(const uint8_t* data, uint32_t size, uint32_t n, bool early, int w, int h) {
    Pen p(data, size, early, w, h), as(data, size, early, 320, 96);
    if (!p.draw(n)) return {};
    if (w != 320 || h != 96) { as.draw(n); p.mend(as); }
    return p.greys();
}

// Each dot's one of sixteen, from the dot before and a few bits that say which of those that follow that it is, the likeliest shortest.
Greys painting(const std::string& f) {
    Greys g;
    if (f.size() < 600) return g;
    const uint8_t* d = reinterpret_cast<const uint8_t*>(f.data());
    const int w = d[36] << 8 | d[37], h = d[38] << 8 | d[39];
    if (w < 1 || w > 512 || h < 1 || h > 256) return g;
    g.dots.resize(size_t(w * h));
    uint32_t have = 0, used[16] = {}; int bits = 0; size_t a = 570;
    uint8_t dot = d[40];
    for (uint8_t& o : g.dots) {
        while (bits < 16) { have |= uint32_t(a < f.size() ? d[a] : 0) << bits; a++; bits += 8; }
        uint8_t k; int n;
        if ((have & 0xFF) == 0xFF) { k = have >> 8 & 15; n = 12; } else { k = d[314 + (have & 0xFF)] & 15; n = d[298 + k] & 15; }
        have >>= n; bits -= n;
        dot = d[42 + ((dot & 15) << 4 | k)];
        used[o = dot & 15]++;
    }
    int light[16], least = 10000, most = 0;
    for (int i = 0; i < 16; i++) {
        light[i] = (d[4 + i * 2] & 7) * 30 + (d[5 + i * 2] >> 4 & 7) * 59 + (d[5 + i * 2] & 7) * 11;
        if (used[i] > g.dots.size() / 200) { least = std::min(least, light[i]); most = std::max(most, light[i]); }
    }
    for (uint8_t& o : g.dots) o = uint8_t(std::clamp((light[o] - least) * 255 / std::max(1, most - least), 0, 255));
    g.w = w; g.h = h;
    return g;
}
}
