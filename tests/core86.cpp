// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks the ARM processor code that pocket5mx/makecore.py makes against the I8088 it stands in for:
// core86 CODE.bin [TESTS]. Each test is one instruction with everything about it picked at random.
#define I8088_FLAT
#define private public
#include "../core/i8088.cpp"
#undef private
#include "../core/arm.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" int core86_run(I8088*, int) { return 1; }
extern "C" int core86_one(I8088*, int) { return 1; }

namespace {
constexpr uint32_t CODE = 0x10000, CPU = 0x2000, STACK = 0x8000, END = 0xF000, FLAT = 0x100000, SIZE = 0x30000;
uint32_t seed = 1;
uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

struct Memory : arm::Bus {
    std::vector<uint8_t> b = std::vector<uint8_t>(0x210000);
    uint32_t read(uint32_t a, int n) override { uint32_t v = 0; if (a + 4 <= b.size()) memcpy(&v, &b[a], size_t(n)); return v; }
    void write(uint32_t a, uint32_t v, int n) override { if (a + 4 <= b.size()) memcpy(&b[a], &v, size_t(n)); }
    uint8_t* hostPage(uint32_t a, bool) override { return a + 1024 <= b.size() ? &b[a & ~1023u] : nullptr; }
};
struct Pc : Bus8088 {
    uint8_t read(uint32_t a) override { return flat[a]; }
    void write(uint32_t a, uint8_t v) override { flat[a] = v; }
    uint8_t in(uint16_t p) override { return uint8_t(p * 7); }
    void out(uint16_t, uint8_t) override {}
    bool intr() override { return false; }
    uint8_t inta() override { return 0; }
};
}

int main(int argc, char** argv) {
    static Memory m;
    FILE* f = fopen(argc > 1 ? argv[1] : "", "rb");
    if (!f || !fread(&m.b[CODE], 1, 0xF0000, f)) { puts("no code"); return 1; }
    fclose(f);
    const int tests = argc > 2 ? atoi(argv[2]) : 1000000;
    static arm::Arm a(m, arm::Arm::Model::ARM710T);
    a.reset();
    a.setCpsr(0xD3);
    static uint8_t mine[SIZE + 16];
    Pc pc; pc.flat = mine;
    static I8088 c(&pc);
    c.i186 = true;
    uint8_t* const theirs = &m.b[FLAT];
    for (uint32_t i = 0; i < SIZE; i++) mine[i] = theirs[i] = uint8_t(rnd());
    int wrong = 0;
    static int done[256], quick[256];
    for (int t = 0; t < tests && wrong < 12; t++) {
        for (int i = 0; i < 8; i++) c.r[i] = uint16_t(rnd() & 3 ? rnd() >> 8 : rnd() & 1 ? rnd() & 31 : 0xFFF0 + (rnd() & 31));
        if (rnd() & 1) c.r[1] = rnd() & 63;
        for (int i = 0; i < 4; i++) c.sr[i] = uint16_t(rnd() >> 8 & 0x1FFF);
        c.flags = uint16_t(0xF002 | (rnd() >> 8 & (0x8D5 | (rnd() & 7 ? 0 : 0x400))));
        c.ip = uint16_t(rnd() >> 8) % 0xFE00 + 0x100;
        c.halted = c.inhibitIrq = false;
        const uint32_t at = uint32_t(c.sr[1] << 4) + c.ip;
        for (uint32_t i = 0; i < 10; i++) mine[at + i] = theirs[at + i] = uint8_t(rnd() >> 9);
        uint32_t p = at;
        static const uint8_t PRE[] = {0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3, 0xF3, 0x26};
        while (!(rnd() >> 7 & 3) && p < at + 2) { mine[p] = theirs[p] = PRE[rnd() >> 5 & 7]; p++; }
        const uint8_t op = uint8_t(t);
        mine[p] = theirs[p] = op;
        uint32_t e = at;                         // where the instruction is, after any prefixes, even random ones
        while (e < at + 9 && ((mine[e] & 0xE7) == 0x26 || (mine[e] & 0xFC) == 0xF0)) e++;
        const uint8_t real = mine[e];
        uint8_t code[10]; memcpy(code, mine + at, 10);
        uint16_t r0[8]; memcpy(r0, c.r, 16);
        const uint16_t ip0 = c.ip, f0 = c.flags;

        // the ARM's
        uint8_t* s = &m.b[CPU];
        auto put = [&](int o, uint32_t v) { memcpy(s + o, &v, 4); };
        auto get = [&](int o) { uint32_t v; memcpy(&v, s + o, 4); return v; };
        memcpy(s, c.r, 16); memcpy(s + 16, c.sr, 8); memcpy(s + 24, &c.ip, 2); memcpy(s + 26, &c.flags, 2);
        c.toFast();
        put(28, FLAT); for (int i = 0; i < 4; i++) put(32 + i * 4, FLAT + uint32_t(c.sr[i] << 4));
        put(56, c.fast.nzcv); put(60, c.fast.last); put(64, 0x1000); m.b[0x1000] = !(rnd() >> 6 & 3);
        uint32_t keep[8]; for (int i = 4; i < 12; i++) keep[i - 4] = rnd(), a.setReg(i, keep[i - 4]);
        a.setReg(0, CPU); a.setReg(1, 100); a.setReg(13, STACK); a.setReg(14, END); a.setReg(15, CODE);
        int n = 0;
        while (a.reg(15) != END && ++n < 3000000) a.step();
        const bool handed = a.reg(0) == 1;
        bool ok = n < 3000000 && a.reg(13) == STACK;
        for (int i = 4; i < 12; i++) ok &= a.reg(i) == keep[i - 4];

        // ours
        done[op]++;
        if (!handed) {
            quick[op]++;
            do c.plain(); while (c.ip == ip0 && c.rep && real >= 0xA4 && real <= 0xAF && c.r[1]);
            const I8088 want = c;
            memcpy(c.r, s, 16); memcpy(c.sr, s + 16, 8); memcpy(&c.ip, s + 24, 2); memcpy(&c.flags, s + 26, 2);
            c.fast.nzcv = get(56); c.fast.last = get(60);
            c.fromFast();
            uint16_t mask = 0xFFFF;
            if ((real & 0xFE) == 0xF6 && (want.reg == 4 || want.reg == 5)) mask = uint16_t(~0xD4);
            ok &= !memcmp(c.r, want.r, 16) && !memcmp(c.sr, want.sr, 8) && c.ip == want.ip && !((c.flags ^ want.flags) & mask);
            const bool same = !memcmp(mine, theirs, SIZE);
            if (!ok || !same) {
                // Words across the end of a segment are the one thing that's different.
                auto edge = [](uint16_t v) { return v >= 0xFFF8 || v < 8; };
                // And so is an instruction that changes itself, repeating.
                const bool excused = ((real & 0xFD) == 0xA1 && mine[e + 1] == 0xFF && mine[e + 2] == 0xFF) || memcmp(code, mine + at, 10) || edge(want.eaOff) || edge(r0[4]) || edge(r0[6]) || edge(r0[7]) || edge(r0[5]) || edge(want.r[6]) || edge(want.r[7]);
                if (!excused) {
                    wrong++;
                    printf("%02X %02X %02X %02X %02X %02X at %04X, flags %04X, reg %d mod %d rm %d rep %d seg %d%s\n", code[0], code[1], code[2], code[3], code[4], code[5], ip0, f0, want.reg, want.mod, want.rm, want.rep, want.segOverride, same ? "" : ", memory");
                    printf("  had  "); for (int i = 0; i < 8; i++) printf(" %04X", r0[i]);
                    printf("\n  want "); for (int i = 0; i < 8; i++) printf(" %04X", want.r[i]);
                    printf("  ip %04X flags %04X  ES %04X DS %04X CS %04X\n  has  ", want.ip, want.flags, want.sr[0], want.sr[3], want.sr[1]); for (int i = 0; i < 8; i++) printf(" %04X", c.r[i]);
                    printf("  ip %04X flags %04X  ES %04X DS %04X CS %04X\n", c.ip, c.flags, c.sr[0], c.sr[3], c.sr[1]);
                }
                memcpy(theirs, mine, SIZE);
            }
        } else if (memcmp(mine, theirs, SIZE) || memcmp(s, r0, 16) || uint16_t(s[24] | s[25] << 8) != ip0) {
            wrong++;
            printf("%02X %02X %02X %02X was handed back half done\n", mine[at], mine[at + 1], mine[at + 2], mine[at + 3]);
            memcpy(theirs, mine, SIZE);
        }
    }
    int whole = 0; for (int i = 0; i < 256; i++) whole += quick[i] > 0;
    printf("%d tests, %d wrong; %d of the 256 instructions are done quickly\n", tests, wrong, whole);
    if (argc > 3) for (int i = 0; i < 256; i++) printf("%02X:%d%% ", i, done[i] ? quick[i] * 100 / done[i] : 0);
    return wrong != 0;
}
