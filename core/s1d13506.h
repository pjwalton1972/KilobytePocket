// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Epson SED1356 / S1D13506 display chip: 512K of video memory, the LCD side, and its
// drawing engine ("BitBLT").
#pragma once
#include <cstdint>
#include <functional>

class S1d13506 {
public:
    static constexpr uint32_t VRAM = 0x80000;
    static constexpr int WIDTH = 640, HEIGHT = 240;
    uint8_t vram[VRAM];

    void reset();
    uint32_t read(uint32_t a, int bytes);            // registers and the drawing engine's data port
    void write(uint32_t a, uint32_t v, int bytes);
    bool on() const { return (reg[0x1FC] & 1) && !(reg[0x1F0] & 1); }
    void draw(uint32_t* out) const;                  // WIDTH x HEIGHT, 0xAARRGGBB
    template <class S> void state(S& s) {
        s.block(vram, VRAM); s(reg); s(lut); s(lutAt); s(lutPart); s(active); s(bx); s(by); s(op); s(code); s(depth);
        s(src); s(dst); s(width); s(height); s(stride); s(fg); s(bg); s(srcLinear); s(dstLinear);
        if (depth != 2) depth = 1;
        if (lutPart > 2) lutPart = 0;
    }
    std::function<void(const char*)> log;

private:
    uint8_t reg[0x200];
    uint8_t lut[3][256][3];
    uint8_t lutAt = 0, lutPart = 0;
    // a drawing in progress that's waiting for the CPU to supply or take its data
    bool active = false;
    uint32_t bx = 0, by = 0;
    uint32_t r16(int a) const { return uint32_t(reg[a] | reg[a + 1] << 8); }
    uint32_t r24(int a) const { return uint32_t(reg[a] | reg[a + 1] << 8 | (reg[a + 2] & 0x1F) << 16); }
    uint8_t readReg(uint32_t a);
    void writeReg(uint32_t a, uint8_t v);
    void start();
    void feed(uint16_t v);
    uint16_t take();
    uint32_t get(uint32_t a) const { return depth == 2 ? uint32_t(vram[a & (VRAM - 2)] | vram[(a & (VRAM - 2)) + 1] << 8) : vram[a & (VRAM - 1)]; }
    void set(uint32_t a, uint32_t v) { if (depth == 2) { a &= VRAM - 2; vram[a] = uint8_t(v); vram[a + 1] = uint8_t(v >> 8); } else vram[a & (VRAM - 1)] = uint8_t(v); }
    static uint32_t rop(int code, uint32_t s, uint32_t d);
    int op = 0, code = 0, depth = 2;
    uint32_t src = 0, dst = 0, width = 0, height = 0, stride = 0, fg = 0, bg = 0;
    bool srcLinear = false, dstLinear = false;
};
