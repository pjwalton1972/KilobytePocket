// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks the ARM code that pocket5mx/beeb/make6502.py makes against Cpu::step(), an instruction at a time with everything about it picked
// at random: core6502 CODE.bin [TESTS] [each]. each: how long every one takes, too.
#include "../core/arm.h"
#include "../pocket5mx/beeb/cpu6502.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {
constexpr uint32_t ASKED = 0x4000, CPU = 0x5000, STACK = 0x9000, CODE = 0x10000, END = 0xF000, MEM = 0x100000, ROM = 0x120000, TOUCHED = 0x140000;
uint32_t seed = 1;
uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
struct Memory : arm::Bus {
    std::vector<uint8_t> b = std::vector<uint8_t>(0x150000);
    uint32_t get(uint32_t a) { uint32_t v; memcpy(&v, &b[a], 4); return v; }
    void set(uint32_t a, uint32_t v) { memcpy(&b[a], &v, 4); }
    uint32_t read(uint32_t a, int n) override { uint32_t v = 0; if (a + 4 <= b.size()) memcpy(&v, &b[a], size_t(n)); return v; }
    void write(uint32_t a, uint32_t v, int n) override { if (a + 4 <= b.size()) memcpy(&b[a], &v, size_t(n)); }
    uint8_t* hostPage(uint32_t a, bool) override { return a + 1024 <= b.size() ? &b[a & ~1023u] : nullptr; }
};
uint32_t asked = 0, given = 0;
}
namespace beeb {
uint8_t beebRead(Cpu*, uint32_t a) { asked = a; return uint8_t(a ^ 0x5A); }
void beebWrite(Cpu*, uint32_t a, uint8_t v) { asked = a; given = v; }
}

int main(int argc, char** argv) {
    static Memory m;
    FILE* f = fopen(argc > 1 ? argv[1] : "", "rb");
    if (!f || !fread(&m.b[CODE], 1, 0x40000, f)) { puts("no code"); return 1; }
    fclose(f);
    const int tests = argc > 2 ? atoi(argv[2]) : 1000000;
    const uint32_t table = m.get(CODE + 4);
    static arm::Arm a(m, arm::Arm::Model::ARM710T);
    a.reset(); a.setCpsr(0xD3);
    static uint8_t mem[0x10200], touched[0x2080];
    alignas(256) static uint8_t rom[0x10000];
    for (uint32_t i = 0; i < 0x10000; i++) mem[i] = m.b[MEM + i] = rom[i] = m.b[ROM + i] = uint8_t(rnd() >> 7);
    static beeb::Cpu c;
    c.mem = mem; c.touched = touched; c.seg[0] = c.seg[1] = mem; c.seg[2] = c.seg[3] = rom;
    m.set(CPU, MEM); m.set(CPU + 4, MEM); m.set(CPU + 8, ROM); m.set(CPU + 12, ROM); m.set(CPU + 20, MEM); m.set(CPU + 24, TOUCHED);
    static uint64_t spent[256]; static int done[256], other[256];
    int wrong = 0;
    for (int t = 0; t < tests && wrong < 12; t++) {
        const uint8_t op = uint8_t(t);
        const uint16_t at = uint16_t(0x300 + (rnd() >> 5) % 0x7C00);
        for (uint32_t i = 0; i < 3; i++) mem[at + i] = m.b[MEM + at + i] = i ? uint8_t(rnd() >> 9) : op;
        if (!(rnd() >> 6 & 7)) mem[at + 2] = m.b[MEM + at + 2] = uint8_t(0xFC + rnd() % 3);
        const uint32_t v[4] = {rnd() << 24, rnd() << 24, rnd() << 24, rnd() << 24};
        c.a = v[0]; c.x = v[1]; c.y = v[2]; c.s = v[3];
        const uint32_t some = rnd() >> 4;
        c.setFlags(uint8_t(some >> 3 & (some & 7 ? 0xF7 : 0xFF))); c.irq = !(some >> 12 & 7);
        c.go(at); c.left = int(some >> 15 & 63);
        // What the first 256 bytes and the stack are used for isn't noted, and nor should anything else be that isn't.
        memset(touched, 1, sizeof touched); memset(&m.b[TOUCHED], 1, sizeof touched);
        asked = given = 0; m.set(ASKED, 0); m.set(ASKED + 4, 0);
        for (int i = 0; i < 4; i++) m.set(CPU + 36 + uint32_t(i) * 4, v[i]);
        m.set(CPU + 16, MEM); m.set(CPU + 28, MEM + at); m.set(CPU + 32, uint32_t(c.left)); m.set(CPU + 52, c.nzc); m.set(CPU + 56, c.v); m.set(CPU + 60, c.di); m.set(CPU + 64, c.irq);
        for (int i = 4; i < 12; i++) a.setReg(i, 0x11111111u * uint32_t(i));
        a.setReg(0, CPU); a.setReg(13, STACK); a.setReg(14, END); a.setReg(15, CODE);
        int seen = 0, n = 0;
        uint64_t began = 0;
        uint32_t at4 = 0, at5 = 0;
        for (; n < 400; n++) {
            const uint32_t pc = a.reg(15);
            if (pc == END) break;
            if (pc - table < 0x8000 && !(pc & 63) && pc - table != 0xFF * 64) {        // it's come to one
                if (!seen++) { began = a.cycles(); at4 = a.reg(4); at5 = a.reg(5); } else if (a.reg(4) != at4 || a.reg(5) != at5) break;
            }
            a.step();
        }
        const bool left = a.reg(15) == END;
        if (left && (!a.reg(0) || m.get(CPU + 28) != MEM + at)) { memcpy(&m.b[MEM], mem, 0x10000); continue; }        // it was the next one that wasn't for here
        if (left) {                                  // it's for step() to do, and so nothing should have changed
            other[op]++;
            bool same = a.reg(0) == 1 && m.get(CPU + 28) == MEM + at && m.get(CPU + 32) == uint32_t(c.left) && a.reg(13) == STACK;
            for (int i = 0; i < 4; i++) same = same && m.get(CPU + 36 + uint32_t(i) * 4) == v[i];
            for (int i = 4; i < 12; i++) same = same && a.reg(i) == 0x11111111u * uint32_t(i);
            const bool memory = (op & 7) == 6 && op >> 5 != 4 && op >> 5 != 5;     // (N and Z are about to be set anyway)
            same = same && (op == 0x28 || (m.get(CPU + 52) & (memory ? 0x20000000u : 0xE0000000u)) == (c.nzc & (memory ? 0x20000000u : 0xE0000000u)));
            if (n >= 400 || !same) { printf("%02X at %04X: it gave up badly (%d)\n", op, at, int(a.reg(0))); wrong++; }
            continue;
        }
        spent[op] += a.cycles() - began; done[op]++;
        c.step();
        // Going past the very top is something only step() gets right, and nothing real does.
        const uint32_t base = m.get(CPU + 16), pc = a.reg(4) - 1 - base;
        const bool same = pc == c.where() && a.reg(5) == uint32_t(c.left) && a.reg(9) == c.a && a.reg(10) == c.x && a.reg(11) == c.y && a.reg(12) == c.s && (a.cpsr() & 0xE0000000) == (c.nzc & 0xE0000000) && (m.get(CPU + 56) >> 28 & 1) == (c.v >> 28 & 1) && m.get(CPU + 60) == c.di && a.reg(13) == CPU && a.reg(14) == 0x8000
            && m.get(ASKED) == asked && m.get(ASKED + 4) == given && !memcmp(mem, &m.b[MEM], 0x8000) && !memcmp(touched + 64, &m.b[TOUCHED + 64], 0x1000 - 64);
        if (!same) {
            const uint32_t e = mem[at + 1] | uint32_t(mem[at + 2]) << 8;
            if (e >= 0xFF00 || ((op & 0x1F) == 0x11 && mem[uint8_t(mem[at + 1] + 1)] == 0xFF)) { memcpy(&m.b[MEM], mem, 0x10000); continue; }      // (off the end)
            printf("%02X %02X %02X at %04X n=%d: PC %04X %04X, left %d %d, A %08X %08X, X %08X %08X, Y %08X %08X, S %08X %08X, NZC %X %X, V %X %X, asked %X %X %X %X mem %d touched %d\n", op, mem[at + 1], mem[at + 2], at, n, pc, c.where(), int(a.reg(5)), c.left, a.reg(9), c.a, a.reg(10), c.x, a.reg(11), c.y, a.reg(12), c.s, a.cpsr() >> 29, c.nzc >> 29, m.get(CPU + 56) >> 28 & 1, c.v >> 28 & 1, m.get(ASKED), asked, m.get(ASKED + 4), given, memcmp(mem, &m.b[MEM], 0x8000), memcmp(touched + 64, &m.b[TOUCHED + 64], 0x1000 - 64));
            wrong++; memcpy(&m.b[MEM], mem, 0x10000);
        }
    }
    if (argc > 3) for (int i = 0; i < 256; i++) if (done[i]) printf("%02X %5.1f%s", i, double(spent[i]) / done[i], i % 8 == 7 ? "\n" : "   ");
    int here = 0;
    for (int i = 0; i < 256; i++) here += done[i] != 0;
    printf("%d instructions done in ARM code, and %s\n", here, wrong ? "WRONG" : "right");
    return wrong != 0;
}
