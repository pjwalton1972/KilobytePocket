// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What the Graph unit draws on: 640 by 240, in sixteen colours, with everything that Turbo Pascal's could draw.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

namespace pascal {
class Canvas {
public:
    static constexpr int W = 640, H = 240, LINE = W / 2;
    uint8_t dots[LINE * H];                          // two to a byte, the left one in the low half
    int from = 0, to = H;                            // which rows have changed

    Canvas() { reset(); }
    void reset();
    void clear() { memset(dots, back * 17, sizeof dots); from = 0; to = H; x = y = 0; }

    // Everything's counted from the corner of this, and nothing's drawn outside it if clip.
    int vx0, vy0, vx1, vy1; bool clip;
    int x, y;
    uint8_t ink, back;
    int style, wide; uint16_t pattern;               // of lines
    bool exclusive;                                  // SetWriteMode(XorPut)
    int fill; uint8_t fillInk; uint8_t fillPattern[8];
    int font, upright, size, across, down;           // of letters
    struct { int x, y, x0, y0, x1, y1; } arcAt = {};

    void view(int a, int b, int c, int d, bool e) { vx0 = a; vy0 = b; vx1 = c; vy1 = d; clip = e; x = y = 0; }
    void setFill(int f, uint8_t c);
    void put(int px, int py, uint8_t c) { px += vx0; py += vy0; if (seen(px, py)) set(px, py, c); }
    uint8_t get(int px, int py) const { px += vx0; py += vy0; return unsigned(px) < unsigned(W) && unsigned(py) < unsigned(H) ? dots[py * LINE + px / 2] >> (px & 1) * 4 & 15 : 0; }
    void line(int a, int b, int c, int d);
    void bar(int a, int b, int c, int d);            // filled as fill says
    void rectangle(int a, int b, int c, int d) { line(a, b, c, b); line(c, b, c, d); line(a, d, c, d); line(a, b, a, d); }
    void ellipse(int cx, int cy, int start, int stop, int rx, int ry);
    void sector(int cx, int cy, int start, int stop, int rx, int ry);
    void polygon(const int16_t* p, int n, bool filled);
    bool flood(int px, int py, uint8_t border);      // false: there isn't the memory
    void text(int px, int py, const std::string& s);
    int wideText(const std::string& s) const { return int(s.size()) * 8 * scale(); }
    int tallText() const { return 8 * scale(); }
    static uint32_t imageSize(int a, int b, int c, int d) { return 6 + uint32_t((std::abs(c - a) + 2) / 2) * uint32_t(std::abs(d - b) + 1); }
    void take(int a, int b, int c, int d, uint8_t* to) const;
    void give(int a, int b, const uint8_t* from, int how);
private:
    bool seen(int px, int py) const { return unsigned(px) < unsigned(W) && unsigned(py) < unsigned(H) && (!clip || (px >= vx0 && px <= vx1 && py >= vy0 && py <= vy1)); }
    void set(int px, int py, uint8_t c) { uint8_t& d = dots[py * LINE + px / 2]; d = px & 1 ? uint8_t((d & 15) | c << 4) : uint8_t((d & 240) | c); if (py < from) from = py; if (py >= to) to = py + 1; }
    void dot(int px, int py) { px += vx0; py += vy0; if (seen(px, py)) set(px, py, exclusive ? uint8_t((dots[py * LINE + px / 2] >> (px & 1) * 4 & 15) ^ ink) : ink); }
    void solid(int a, int b, int py, uint8_t c);     // where it really is, and all of it to be seen
    void span(int a, int b, int py);                 // as fill says
    int scale() const;
    void one(int a, int b, int c, int d);
};
}
