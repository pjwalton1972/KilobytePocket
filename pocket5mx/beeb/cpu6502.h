// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The BBC Micro's 6502. make6502.py writes the quick one, in ARM code; step() here does the few instructions that leaves out, and
// all of them where there's no ARM. Both work on this, whose order make6502.py knows.
#pragma once
#include <cstdint>

namespace beeb {
struct Cpu {
    const uint8_t* seg[4];                           // where each 16 KB is read from, less its own address. Each ends in 00, as 6502 pages do
    const uint8_t* base;                             // the one that pc's in
    uint8_t* mem;                                    // the RAM, with room above it for what's written to ROM
    uint8_t* touched;                                // for each eight bytes of that: 0 if they've been written to, except by zero page and the stack
    const uint8_t* pc;
    int32_t left;                                    // cycles until something else has to be seen to
    uint32_t a, x, y, s;                             // in the top byte
    uint32_t nzc, v;                                 // as the ARM has them: N, Z and C at the top, and V in bit 28
    uint32_t di;                                     // D is 8 and I is 4
    uint32_t irq;                                    // whether something's asking
    void* stack;                                     // ours, while it runs
    void* owner;

    uint16_t where() const { return uint16_t(pc - base); }
    void go(uint16_t to) { base = seg[to >> 14]; pc = base + to; }
    uint8_t flags() const { return uint8_t((nzc >> 24 & 0x80) | (v >> 22 & 0x40) | 0x20 | di | (nzc >> 29 & 2) | (nzc >> 29 & 1)); }
    void setFlags(uint8_t p) { nzc = uint32_t(p & 0x80) << 24 | uint32_t(p & 2) << 29 | uint32_t(p & 1) << 29; v = uint32_t(p & 0x40) << 22; di = p & 12; }
    void push(uint8_t b) { mem[0x100 + (s >> 24)] = b; s -= 1u << 24; }
    uint8_t pull() { s += 1u << 24; return mem[0x100 + (s >> 24)]; }
    void interrupt(uint16_t vector, bool brk = false);        // pushes where it is, and goes there: seven cycles
    void step();                                     // one instruction, whatever it is
};
// What's at FC00 to FEFF. left says when it is, with this instruction's cycles gone already.
extern "C" uint8_t beebRead(Cpu* c, uint32_t address);
extern "C" void beebWrite(Cpu* c, uint32_t address, uint8_t value);
// Runs until left is less than nothing (0), or it comes to something that step() has to do (1).
extern "C" int beebRun(Cpu* c);
}
