// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "s1d13506.h"
#include <cstdio>
#include <cstring>

void S1d13506::reset() {
    memset(vram, 0, sizeof vram);
    memset(reg, 0, sizeof reg);
    memset(lut, 0, sizeof lut);
    lutAt = lutPart = 0;
    active = false;
}

uint32_t S1d13506::read(uint32_t a, int bytes) {
    if (a >= 0x100000) {
        uint32_t v = take();
        if (bytes == 4) v |= uint32_t(take()) << 16;
        return v;
    }
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= uint32_t(readReg(a + uint32_t(i))) << (i * 8);
    return v;
}

void S1d13506::write(uint32_t a, uint32_t v, int bytes) {
    if (a >= 0x100000) {
        feed(uint16_t(v));
        if (bytes == 4) feed(uint16_t(v >> 16));
        return;
    }
    // The drawing engine's start bit is in the lowest byte of its registers, so it goes last.
    for (int i = bytes - 1; i >= 0; i--) writeReg(a + uint32_t(i), uint8_t(v >> (i * 8)));
}

uint8_t S1d13506::readReg(uint32_t a) {
    if (a >= 0x200) return 0;
    switch (a) {
        case 0x000: return 0x11;                     // which chip it is
        case 0x03A: return uint8_t(reg[a] | 0x80);   // always between pictures
        case 0x058: return uint8_t(reg[a] | 0x80);
        case 0x100: return uint8_t((reg[a] & 3) | (active ? (op == 1 ? 0xF0 : 0x80) : 0));
        case 0x1E4: {
            const uint8_t v = lut[0][lutAt][lutPart];
            if (++lutPart == 3) { lutPart = 0; lutAt++; }
            return v;
        }
        case 0x1F1: return uint8_t(reg[0x1F0] & 1 ? 3 : 0);
    }
    return reg[a];
}

void S1d13506::writeReg(uint32_t a, uint8_t v) {
    if (a >= 0x200) return;
    reg[a] = v;
    switch (a) {
        case 0x100: if (v & 0x80) start(); break;
        case 0x1E2: lutAt = v; lutPart = 0; break;
        case 0x1E4: {
            const int mode = reg[0x1E0] & 3;         // both palettes, or just the LCD's or the TV's
            if (mode != 2) lut[0][lutAt][lutPart] = v & 0xF0;
            if (mode != 1) lut[1][lutAt][lutPart] = v & 0xF0;
            if (++lutPart == 3) { lutPart = 0; lutAt++; }
            break;
        }
    }
}

uint32_t S1d13506::rop(int c, uint32_t s, uint32_t d) {
    // Each bit of the code says what S and D make together: S=1 D=1 is bit 3, S=1 D=0 bit 2,
    // S=0 D=1 bit 1 and S=0 D=0 bit 0.
    return (c & 8 ? s & d : 0) | (c & 4 ? s & ~d : 0) | (c & 2 ? ~s & d : 0) | (c & 1 ? ~s & ~d : 0);
}

void S1d13506::start() {
    op = reg[0x103] & 15;
    code = reg[0x102] & 15;
    depth = reg[0x101] & 1 ? 2 : 1;
    src = r24(0x104); dst = r24(0x108);
    stride = (r16(0x10C) & 0x7FF) * 2;
    width = (r16(0x110) & 0x3FF) + 1;
    height = (r16(0x112) & 0x3FF) + 1;
    bg = r16(0x114); fg = r16(0x118);
    srcLinear = reg[0x100] & 1; dstLinear = reg[0x100] & 2;
    bx = by = 0;
    active = false;
    const uint32_t n = uint32_t(depth), srcStep = srcLinear ? width * n : stride, dstStep = dstLinear ? width * n : stride;
    const uint32_t key = depth == 2 ? bg : bg & 0xFF;
    switch (op) {
        case 0: case 1: case 4: case 8: case 9: active = true; return;       // the CPU has the data
        case 2: case 5:
            for (uint32_t y = 0; y < height; y++) for (uint32_t x = 0; x < width; x++) {
                const uint32_t s = get(src + y * srcStep + x * n), at = dst + y * dstStep + x * n;
                if (op == 5) { if (s != key) set(at, s); } else set(at, rop(code, s, get(at)));
            }
            return;
        case 3:                                      // from the last dot backwards, for overlaps
            for (uint32_t y = 0; y < height; y++) for (uint32_t x = 0; x < width; x++) {
                const uint32_t at = dst - y * dstStep - x * n;
                set(at, rop(code, get(src - y * srcStep - x * n), get(at)));
            }
            return;
        case 6: case 7: {                            // an 8x8 pattern; the address says which of its dots is first
            const uint32_t line = 8 * n, base = src & ~(line * 8 - 1), px = src / n & 7, py = src / line & 7;
            for (uint32_t y = 0; y < height; y++) for (uint32_t x = 0; x < width; x++) {
                const uint32_t s = get(base + ((y + py) & 7) * line + ((x + px) & 7) * n), at = dst + y * dstStep + x * n;
                if (op == 7) { if (s != key) set(at, s); } else set(at, rop(code, s, get(at)));
            }
            return;
        }
        case 10: case 11: {                          // one bit a dot, already in video memory
            const uint32_t first = 7 - (uint32_t(code) & 7);
            for (uint32_t y = 0; y < height; y++) {
                const uint32_t row = src + y * (srcLinear ? (width + first + 15) / 16 * 2 : stride);
                for (uint32_t x = 0; x < width; x++) {
                    const uint32_t b = first + x;
                    const bool set1 = vram[(row + b / 8) & (VRAM - 1)] >> (7 - (b & 7)) & 1;
                    if (set1 || op == 10) set(dst + y * dstStep + x * n, set1 ? fg : bg);
                }
            }
            return;
        }
        case 12:
            for (uint32_t y = 0; y < height; y++) for (uint32_t x = 0; x < width; x++) set(dst + y * dstStep + x * n, fg);
            return;
        default: if (log) { char s[60]; snprintf(s, sizeof s, "display: drawing operation %d", op); log(s); }
    }
}

void S1d13506::feed(uint16_t v) {
    if (!active || op == 1) return;
    const uint32_t n = uint32_t(depth), step = dstLinear ? width * n : stride;
    auto place = [&](uint32_t s) {
        const uint32_t at = dst + by * step + bx * n;
        if (op == 4) { if (s != (depth == 2 ? bg : bg & 0xFF)) set(at, s); } else set(at, rop(code, s, get(at)));
    };
    auto nextLine = [&] { bx = 0; if (++by >= height) active = false; };
    if (op == 8 || op == 9) {
        // Bits, first byte first and from the bit that the code register says. Lines start on whole words.
        static_assert(sizeof v == 2);
        uint32_t b = bx ? 0 : (src & 1) * 8 + (7 - (uint32_t(code) & 7));
        for (; b < 16 && bx < width; b++, bx++) {
            const bool on = v >> (b < 8 ? 7 - b : 23 - b) & 1;
            if (on || op == 8) set(dst + by * step + bx * n, on ? fg : bg);
        }
        if (bx >= width) nextLine();
        return;
    }
    if (depth == 2) { place(v); if (++bx >= width) nextLine(); return; }
    for (uint32_t b = bx ? 0 : src & 1; b < 2 && bx < width; b++, bx++) place(b ? v >> 8 : v & 0xFF);
    if (bx >= width) nextLine();
}

uint16_t S1d13506::take() {
    if (!active || op != 1) return 0;
    const uint32_t n = uint32_t(depth), at = src + by * (srcLinear ? width * n : stride) + bx * n;
    uint32_t v = get(at);
    if (depth == 1) { v |= bx + 1 < width ? get(at + 1) << 8 : 0; bx++; }
    if (++bx >= width) { bx = 0; if (++by >= height) active = false; }
    return uint16_t(v);
}

void S1d13506::draw(uint32_t* out) const {
    if (!on()) { for (int i = 0; i < WIDTH * HEIGHT; i++) out[i] = 0xFF000000u; return; }
    const uint32_t start = (uint32_t(reg[0x42]) | uint32_t(reg[0x43]) << 8 | uint32_t(reg[0x44] & 15) << 16) * 2;
    const uint32_t line = (r16(0x46) & 0x7FF) * 2;
    const int mode = reg[0x40] & 7;
    const bool blank = reg[0x40] & 0x80;
    for (int y = 0; y < HEIGHT; y++) {
        const uint32_t row = start + uint32_t(y) * line;
        for (int x = 0; x < WIDTH; x++) {
            uint32_t c = 0;
            if (blank) {}
            else if (mode == 5 || mode == 4) {
                const uint32_t a = (row + uint32_t(x) * 2) & (VRAM - 2), v = uint32_t(vram[a] | vram[a + 1] << 8);
                uint32_t r, g, b;
                if (mode == 5) { r = v >> 11; g = v >> 5 & 63; b = v & 31; g = g << 2 | g >> 4; }
                else { r = v >> 10 & 31; g = v >> 5 & 31; b = v & 31; g = g << 3 | g >> 2; }
                c = (r << 3 | r >> 2) << 16 | g << 8 | (b << 3 | b >> 2);
            } else {
                const uint8_t* e;
                if (mode == 3) e = lut[0][vram[(row + uint32_t(x)) & (VRAM - 1)]];
                else { const uint8_t v = vram[(row + uint32_t(x) / 2) & (VRAM - 1)]; e = lut[0][x & 1 ? v & 15 : v >> 4]; }
                c = uint32_t(e[0] * 17 >> 4) << 16 | uint32_t(e[1] * 17 >> 4) << 8 | uint32_t(e[2] * 17 >> 4);
            }
            out[y * WIDTH + x] = 0xFF000000u | c;
        }
    }
}
