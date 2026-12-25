// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// HP's graphics calls, INT 5Fh, from their descriptions in Ralf Brown's Interrupt List.
// They draw in the 640x200 mode, where 1 is a dark dot. The two larger fonts are our
// own stretchings of free ones, in the sizes HP's have.
#include "lx200.h"
#include "font8x16.inc"
#include "font8x8.inc"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
enum { SMALL = 1, MEDIUM = 2, LARGE = 3 };
const int FONT_W[4] = {8, 8, 10, 12}, FONT_H[4] = {8, 8, 11, 16};
bool dot(int font, uint8_t c, int x, int y) {
    if (font == LARGE) return FONT16[c * 16 + y] >> (7 - x * 8 / 12) & 1;
    if (font == MEDIUM) return FONT8[c * 8 + y * 8 / 11] >> (7 - x * 8 / 10) & 1;
    return FONT8[c * 8 + y] >> (7 - x) & 1;
}
}

void Lx200::graphicsReset() {
    g = Graphics{};
    g.colour = 1;
    g.line = 0xFFFF;
    g.right = (bda[0x49] == 6 ? 640 : 320) - 1;
    g.bottom = 199;
    g.font = SMALL;
    memset(g.mask, 0xFF, 8);
}

void Lx200::ruled(int x, int y, int bit, int rule) {
    x += g.originX; y += g.originY;
    if (x < g.left || x > g.right || y < g.top || y > g.bottom || x < 0 || y < 0) return;
    if (rule & 4) bit = !bit;
    switch (rule & 3) {
        case 1: bit &= pixel(x, y); break;
        case 2: bit |= pixel(x, y); break;
        case 3: bit ^= pixel(x, y); break;
    }
    plot(x, y, bit);
}

void Lx200::graphicsText(uint16_t seg, uint16_t at, bool rotated) {
    const int w = FONT_W[g.font], h = FONT_H[g.font];
    int x = g.x, y = g.y;
    for (int n = 0; n < 256; n++) {
        const uint8_t c = read(((uint32_t(seg) << 4) + uint16_t(at + n)) & 0xFFFFF);
        if (!c) break;
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            const bool on = dot(g.font, c, i, j);
            if (g.rule == 8 && !on) continue;        // the text rule leaves the background alone
            const int bit = on ? g.colour : !g.colour, rule = g.rule == 8 ? 0 : g.rule;
            if (rotated) ruled(x + j, y + w - 1 - i, bit, rule); else ruled(x + i, y + j, bit, rule);
        }
        if (rotated) y -= w; else x += w;
    }
}

void Lx200::graphics() {
    uint16_t* r = cpu.r;
    const int x = int16_t(r[I8088::CX]), y = int16_t(r[I8088::DX]);
    const uint16_t es = cpu.sr[I8088::ES], di = r[I8088::DI];
    auto at = [&](unsigned n) { return cpu.linear(I8088::ES, uint16_t(di + n)); };
    auto put16 = [&](unsigned n, int v) { write(at(n), uint8_t(v)); write(at(n + 1), uint8_t(v >> 8)); };
    auto get16 = [&](unsigned n) { return read(at(n)) | read(at(n + 1)) << 8; };
    const int rule = g.rule == 8 ? 0 : g.rule;
    // Everything but these needs a graphics screen.
    const int fn = ah();
    if (bda[0x49] < 4 && (fn == 5 || fn == 6 || fn == 7 || fn == 0x0D || fn == 0x0E || fn == 0x0F)) return;
    switch (fn) {
        case 0x00: { const int m = al() & 0x7F; setMode(m == 6 ? 6 : m == 4 || m == 5 ? m : 3); break; }
        case 0x01: for (unsigned i = 0; i < 8; i++) g.mask[i] = read(at(i)); break;
        case 0x02: {
            write(at(0), bda[0x49]); write(at(1), 3);
            const int v[] = {bda[0x49] < 4 ? 80 : bda[0x49] == 6 ? 640 : 320, bda[0x49] < 4 ? 25 : 200, g.x, g.y, g.line, g.rule, g.colour, g.left, g.right, g.top, g.bottom, g.originX, g.originY};
            for (unsigned i = 0; i < 13; i++) put16(2 + i * 2, v[i]);
            for (unsigned i = 0; i < 8; i++) write(at(28 + i), g.mask[i]);
            r[I8088::DX] = es; r[I8088::AX] = di;
            break;
        }
        case 0x03: g.originX = x; g.originY = y; break;
        case 0x04: g.left = x; g.top = y; g.right = int16_t(r[I8088::SI]); g.bottom = int16_t(di); break;
        case 0x05: {
            // clipped first, so that a silly size takes no time
            const int l = std::max(std::min(g.x, x), -1024), rr = std::min(std::max(g.x, x), 1024);
            const int t = std::max(std::min(g.y, y), -1024), b = std::min(std::max(g.y, y), 1024);
            int n = 0;
            for (int j = t; j <= b; j++) for (int i = l; i <= rr; i++) {
                if (al() == 0) {
                    if (i != l && i != rr && j != t && j != b) { i = rr - 1; continue; }
                    if (g.line >> (15 - (n++ & 15)) & 1) ruled(i, j, g.colour, rule);
                } else if (al() == 1) ruled(i, j, g.colour, rule);
                else ruled(i, j, g.mask[(j + g.originY) & 7] >> (7 - ((i + g.originX) & 7)) & 1 ? g.colour : !g.colour, rule);
            }
            break;
        }
        case 0x06: {
            const int dx = std::abs(x - g.x), dy = -std::abs(y - g.y), sx = g.x < x ? 1 : -1, sy = g.y < y ? 1 : -1;
            int e = dx + dy;
            for (int n = 0; ; n++) {
                if (g.line >> (15 - (n & 15)) & 1) ruled(g.x, g.y, g.colour, rule);
                if (g.x == x && g.y == y) break;
                const int e2 = 2 * e;
                if (e2 >= dy) { e += dy; g.x += sx; }
                if (e2 <= dx) { e += dx; g.y += sy; }
            }
            break;
        }
        case 0x07: g.x = x; g.y = y; ruled(x, y, g.colour, rule); break;
        case 0x08: g.x = x; g.y = y; break;
        case 0x09: g.colour = al() ? 1 : 0; break;
        case 0x0A: g.rule = al() > 8 ? 0 : al(); break;
        case 0x0B: g.line = r[I8088::CX]; break;
        case 0x0C: {
            const int px = x + g.originX, py = y + g.originY;
            r[I8088::AX] = uint16_t(px < 0 || py < 0 || bda[0x49] < 4 ? 0 : pixel(px, py));
            break;
        }
        case 0x0D: {
            const int x2 = int16_t(r[I8088::SI]), y2 = int16_t(r[I8088::BP]);
            const int l = std::min(x, x2), t = std::min(y, y2), w = std::abs(x2 - x) + 1, h = std::abs(y2 - y) + 1;
            if (w > 640 || h > 200) return;
            put16(0, 1); put16(2, 1); put16(4, w); put16(6, h);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i += 8) {
                uint8_t v = 0;
                for (int k = 0; k < 8; k++) {
                    const int px = l + i + k + g.originX, py = t + j + g.originY;
                    if (i + k < w && px >= 0 && py >= 0 && pixel(px, py)) v |= uint8_t(0x80 >> k);
                }
                write(at(unsigned(8 + j * ((w + 7) / 8) + i / 8)), v);
            }
            break;
        }
        case 0x0E: {
            const int w = get16(4), h = get16(6);
            if (w > 640 || h > 200 || x + g.originX + w > 640 || y + g.originY + h > 200 || x + g.originX < 0 || y + g.originY < 0) return;
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++)
                ruled(x + i, y + j, read(at(unsigned(8 + j * ((w + 7) / 8) + i / 8))) >> (7 - (i & 7)) & 1, al() & 7);
            break;
        }
        case 0x0F: {
            const int px = g.x, py = g.y;
            g.x = x; g.y = y;
            graphicsText(es, di, al() != 0);
            g.x = px; g.y = py;
            break;
        }
        case 0x10: r[I8088::DX] = 0; r[I8088::AX] = r[I8088::CX] == 0x100C ? LARGE : r[I8088::CX] == 0x0A0B ? MEDIUM : SMALL; break;
        case 0x11: g.font = es == 0 && di >= SMALL && di <= LARGE ? int(di) : int(SMALL); break;
    }
}
