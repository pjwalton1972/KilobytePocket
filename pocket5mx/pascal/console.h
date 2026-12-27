// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The text screen that Pascal programs write to: 80 by 25 with a colour each, as a PC's is, and windows as the Crt unit has.
#pragma once
#include <cstdint>
#include <cstring>

namespace pascal {
struct Console {
    static constexpr int W = 80, H = 25;
    uint8_t letter[H][W], colour[H][W];              // code page 437, and TextAttr
    uint32_t changed = 0;                            // which rows, a bit each
    int x = 0, y = 0, x0 = 0, y0 = 0, x1 = W - 1, y1 = H - 1;        // where the next one goes, and the window: all counted from 0
    uint8_t attr = 7;
    bool rang = false;

    Console() { reset(); }
    void reset() { memset(letter, ' ', sizeof letter); memset(colour, 7, sizeof colour); changed = ~0u; x = y = x0 = y0 = 0; x1 = W - 1; y1 = H - 1; attr = 7; }
    void blank(int from, int to, int row) { if (to < from) return; memset(&letter[row][from], ' ', size_t(to - from + 1)); memset(&colour[row][from], attr, size_t(to - from + 1)); changed |= 1u << row; }
    void clear() { for (int r = y0; r <= y1; r++) blank(x0, x1, r); x = x0; y = y0; }
    void rows(int from, int to, bool up) {           // moves them all by one, leaving an empty one
        const size_t n = size_t(x1 - x0 + 1);
        for (int i = 0; i < to - from; i++) {
            const int d = up ? from + i : to - i, s = up ? d + 1 : d - 1;
            memcpy(&letter[d][x0], &letter[s][x0], n); memcpy(&colour[d][x0], &colour[s][x0], n);
        }
        for (int r = from; r <= to; r++) changed |= 1u << r;
        blank(x0, x1, up ? to : from);
    }
    void feed() { if (y < y1) y++; else rows(y0, y1, true); }
    void put(uint8_t c) {
        switch (c) {
            case 7: rang = true; return;
            case 8: if (x > x0) x--; return;
            case 10: feed(); return;
            case 13: x = x0; return;
        }
        letter[y][x] = c; colour[y][x] = attr; changed |= 1u << y;
        if (x < x1) x++; else { x = x0; feed(); }
    }
};
}
