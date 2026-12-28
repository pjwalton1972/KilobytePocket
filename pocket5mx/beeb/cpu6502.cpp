// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cpu6502.h"

namespace beeb {
void Cpu::interrupt(uint16_t vector, bool brk) {
    const uint16_t at = uint16_t(where() + (brk ? 1 : 0));
    push(uint8_t(at >> 8)); push(uint8_t(at)); push(uint8_t(brk ? flags() | 0x10 : flags()));
    di |= 4;
    go(uint16_t(seg[3][vector] | seg[3][vector + 1] << 8));
    left -= 7;
}

namespace {
// How long each takes, less what crossing a page or branching adds.
const uint8_t TIME[256] = {
    7, 6, 2, 8, 3, 3, 5, 5, 3, 2, 2, 2, 4, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7,
    6, 6, 2, 8, 3, 3, 5, 5, 4, 2, 2, 2, 4, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7,
    6, 6, 2, 8, 3, 3, 5, 5, 3, 2, 2, 2, 3, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7,
    6, 6, 2, 8, 3, 3, 5, 5, 4, 2, 2, 2, 5, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7,
    2, 6, 2, 6, 3, 3, 3, 3, 2, 2, 2, 2, 4, 4, 4, 4, 2, 6, 2, 6, 4, 4, 4, 4, 2, 5, 2, 5, 5, 5, 5, 5,
    2, 6, 2, 6, 3, 3, 3, 3, 2, 2, 2, 2, 4, 4, 4, 4, 2, 5, 2, 5, 4, 4, 4, 4, 2, 4, 2, 4, 4, 4, 4, 4,
    2, 6, 2, 8, 3, 3, 5, 5, 2, 2, 2, 2, 4, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7,
    2, 6, 2, 8, 3, 3, 5, 5, 2, 2, 2, 2, 4, 4, 6, 6, 2, 5, 2, 8, 4, 4, 6, 6, 2, 4, 2, 7, 4, 4, 7, 7};

struct One {                                         // one instruction, with the registers as they really are
    Cpu& c;
    uint8_t a, x, y;
    bool n, z, cy, ov;
    explicit One(Cpu& k) : c(k), a(uint8_t(k.a >> 24)), x(uint8_t(k.x >> 24)), y(uint8_t(k.y >> 24)), n(k.nzc >> 31), z(k.nzc >> 30 & 1), cy(k.nzc >> 29 & 1), ov(k.v >> 28 & 1) {}
    void done() { c.a = uint32_t(a) << 24; c.x = uint32_t(x) << 24; c.y = uint32_t(y) << 24; c.nzc = uint32_t(n) << 31 | uint32_t(z) << 30 | uint32_t(cy) << 29; c.v = uint32_t(ov) << 28; }
    uint8_t fetch() { return *c.pc++; }
    uint8_t rd(uint32_t p) { p &= 0xFFFF; if (p < 0x8000) return c.mem[p]; if (p - 0xFC00 < 0x300) return beebRead(&c, p); return c.seg[p >> 14][p]; }
    void wr(uint32_t p, uint8_t v) { p &= 0xFFFF; if (p - 0xFC00 < 0x300) { beebWrite(&c, p, v); return; } c.mem[p] = v; if (p >= 0x200) c.touched[p >> 3] = 0; }
    void nz(uint8_t v) { n = v & 0x80; z = !v; }
    void adc(uint8_t v) {
        if (!(c.di & 8)) { const int r = a + v + cy; ov = ~(a ^ v) & (a ^ r) & 0x80; cy = r > 255; a = uint8_t(r); nz(a); return; }
        int l = (a & 15) + (v & 15) + cy;
        if (l > 9) l = ((l + 6) & 15) + 16;
        int r = (a & 0xF0) + (v & 0xF0) + l;
        z = !uint8_t(a + v + cy); n = r & 0x80; ov = ~(a ^ v) & (a ^ r) & 0x80;
        if (r >= 0xA0) r += 0x60;
        cy = r >= 0x100; a = uint8_t(r);
    }
    void sbc(uint8_t v) {
        const int r = a - v - !cy;
        const uint8_t b = uint8_t(r), was = a;
        const bool in = cy;
        ov = (a ^ v) & (a ^ b) & 0x80; cy = r >= 0; nz(b); a = b;
        if (!(c.di & 8)) return;
        int l = (was & 15) - (v & 15) + in - 1;
        if (l < 0) l = ((l - 6) & 15) - 16;
        int t = (was & 0xF0) - (v & 0xF0) + l;
        if (t < 0) t -= 0x60;
        a = uint8_t(t);
    }
    void cmp(uint8_t r, uint8_t v) { cy = r >= v; nz(uint8_t(r - v)); }
    uint8_t shift(int how, uint8_t v) {
        const bool in = cy;
        switch (how) {
            case 0: cy = v & 0x80; v = uint8_t(v << 1); break;
            case 1: cy = v & 0x80; v = uint8_t(v << 1 | in); break;
            case 2: cy = v & 1; v >>= 1; break;
            case 3: cy = v & 1; v = uint8_t(v >> 1 | in << 7); break;
            case 6: v--; break;
            default: v++; break;
        }
        nz(v);
        return v;
    }
    void crossed(uint32_t p, uint32_t q) { if ((p ^ q) & 0x100) c.left--; }
    uint32_t zp(uint8_t p) { return c.mem[p] | uint32_t(c.mem[uint8_t(p + 1)]) << 8; }
    uint32_t abs() { const uint32_t l = fetch(); return l | uint32_t(fetch()) << 8; }
    // Where it's about, by how the middle of the instruction says. reads: crossing a page takes longer only then.
    uint32_t find(int mode, uint8_t index, bool reads) {
        switch (mode) {
            case 0: return zp(uint8_t(fetch() + x));
            case 1: return fetch();
            case 3: return abs();
            case 4: { const uint32_t p = zp(fetch()), q = p + y; if (reads) crossed(p, q); return q; }
            case 5: return uint8_t(fetch() + index);
            case 6: index = y; [[fallthrough]];
            default: { const uint32_t p = abs(), q = p + index; if (reads) crossed(p, q); return q; }
        }
    }
    void branch(bool yes) { const int d = int8_t(fetch()); if (!yes) return; const uint16_t p = c.where(), q = uint16_t(p + d); c.left -= 1 + ((p ^ q) >> 8 & 1); c.go(q); }
};
}

void Cpu::step() {
    const uint8_t op = *pc++;
    left -= TIME[op];
    One k(*this);
    const int mode = op >> 2 & 7, how = op >> 5;
    switch (op) {
        case 0x00: left += 7; interrupt(0xFFFE, true); return;
        case 0x20: { const uint32_t l = k.fetch(); const uint16_t p = where(); push(uint8_t(p >> 8)); push(uint8_t(p)); go(uint16_t(l | uint32_t(k.fetch()) << 8)); return; }
        case 0x40: { setFlags(pull()); const uint32_t l = pull(); go(uint16_t(l | uint32_t(pull()) << 8)); return; }
        case 0x60: { const uint32_t l = pull(); go(uint16_t((l | uint32_t(pull()) << 8) + 1)); return; }
        case 0x4C: go(uint16_t(k.abs())); return;
        case 0x6C: { const uint32_t p = k.abs(), l = k.rd(p); go(uint16_t(l | uint32_t(k.rd((p & 0xFF00) | ((p + 1) & 0xFF))) << 8)); return; }
        case 0x08: push(flags() | 0x10); return;
        case 0x28: setFlags(pull()); return;
        case 0x48: push(k.a); return;
        case 0x68: k.a = pull(); k.nz(k.a); break;
        case 0x10: k.branch(!k.n); return;
        case 0x30: k.branch(k.n); return;
        case 0x50: k.branch(!k.ov); return;
        case 0x70: k.branch(k.ov); return;
        case 0x90: k.branch(!k.cy); return;
        case 0xB0: k.branch(k.cy); return;
        case 0xD0: k.branch(!k.z); return;
        case 0xF0: k.branch(k.z); return;
        case 0x18: k.cy = false; break;
        case 0x38: k.cy = true; break;
        case 0x58: di &= ~4u; return;
        case 0x78: di |= 4; return;
        case 0xB8: k.ov = false; break;
        case 0xD8: di &= ~8u; return;
        case 0xF8: di |= 8; return;
        case 0x88: k.nz(--k.y); break;
        case 0xC8: k.nz(++k.y); break;
        case 0xCA: k.nz(--k.x); break;
        case 0xE8: k.nz(++k.x); break;
        case 0x98: k.nz(k.a = k.y); break;
        case 0xA8: k.nz(k.y = k.a); break;
        case 0x8A: k.nz(k.a = k.x); break;
        case 0xAA: k.nz(k.x = k.a); break;
        case 0x9A: s = uint32_t(k.x) << 24; return;
        case 0xBA: k.nz(k.x = uint8_t(s >> 24)); break;
        case 0x0A: case 0x2A: case 0x4A: case 0x6A: k.a = k.shift(how, k.a); break;
        case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: return;
        case 0x24: case 0x2C: { const uint8_t v_ = k.rd(k.find(mode, 0, false)); k.n = v_ & 0x80; k.ov = v_ & 0x40; k.z = !(k.a & v_); break; }
        case 0x84: case 0x8C: case 0x94: k.wr(k.find(mode, k.x, false), k.y); return;
        case 0x86: case 0x8E: case 0x96: k.wr(k.find(mode, k.y, false), k.x); return;
        case 0xA0: k.nz(k.y = k.fetch()); break;
        case 0xA4: case 0xAC: case 0xB4: case 0xBC: k.nz(k.y = k.rd(k.find(mode, k.x, true))); break;
        case 0xA2: k.nz(k.x = k.fetch()); break;
        case 0xA6: case 0xAE: case 0xB6: case 0xBE: k.nz(k.x = k.rd(k.find(mode, k.y, true))); break;
        case 0xC0: k.cmp(k.y, k.fetch()); break;
        case 0xC4: case 0xCC: k.cmp(k.y, k.rd(k.find(mode, 0, false))); break;
        case 0xE0: k.cmp(k.x, k.fetch()); break;
        case 0xE4: case 0xEC: k.cmp(k.x, k.rd(k.find(mode, 0, false))); break;
        // The rest of these aren't in Acorn's books, but some games use them.
        case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: pc++; return;
        case 0x04: case 0x44: case 0x64: case 0x0C: case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: k.rd(k.find(mode, k.x, true)); return;
        case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52: case 0x62: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2: pc--; return;        // it stops dead
        case 0x0B: case 0x2B: k.nz(k.a &= k.fetch()); k.cy = k.n; break;
        case 0x4B: k.a &= k.fetch(); k.a = k.shift(2, k.a); break;
        case 0x6B: {
            const uint8_t t = k.a & k.fetch();
            k.a = uint8_t(t >> 1 | k.cy << 7);
            k.nz(k.a);
            if (di & 8) { k.ov = (t ^ k.a) & 0x40; if ((t & 15) + (t & 1) > 5) k.a = uint8_t((k.a & 0xF0) | ((k.a + 6) & 15)); k.cy = (t & 0xF0) + (t & 0x10) > 0x50; if (k.cy) k.a = uint8_t(k.a + 0x60); }
            else { k.cy = k.a & 0x40; k.ov = (k.a >> 6 ^ k.a >> 5) & 1; }
            break;
        }
        case 0x8B: k.nz(k.a = uint8_t((k.a | 0xEE) & k.x & k.fetch())); break;
        case 0xAB: k.nz(k.a = k.x = uint8_t((k.a | 0xEE) & k.fetch())); break;
        case 0xCB: { const uint8_t v_ = k.fetch(), t = k.a & k.x; k.cy = t >= v_; k.nz(k.x = uint8_t(t - v_)); break; }
        case 0xEB: k.sbc(k.fetch()); break;
        case 0x9C: case 0x9E: case 0x9F: case 0x9B: case 0x93: {
            const uint32_t p = op == 0x93 ? k.zp(k.fetch()) : k.abs();
            uint8_t v_ = op == 0x9C ? k.y : op == 0x9E ? k.x : k.a & k.x;
            if (op == 0x9B) s = uint32_t(v_) << 24;
            uint32_t q = p + (op == 0x9C ? k.x : k.y);
            v_ = uint8_t(v_ & ((p >> 8) + 1));
            if ((p ^ q) & 0x100) q = (q & 0xFF) | uint32_t(v_) << 8;
            k.wr(q, v_);
            return;
        }
        case 0xBB: { const uint8_t v_ = uint8_t(k.rd(k.find(7, k.y, true)) & (s >> 24)); k.a = k.x = v_; s = uint32_t(v_) << 24; k.nz(v_); break; }
        default:
            if ((op & 3) == 1) {
                if (how == 4) { k.wr(k.find(mode, k.x, false), k.a); return; }
                const uint8_t v_ = mode == 2 ? k.fetch() : k.rd(k.find(mode, k.x, true));
                switch (how) { case 0: k.nz(k.a |= v_); break; case 1: k.nz(k.a &= v_); break; case 2: k.nz(k.a ^= v_); break; case 3: k.adc(v_); break; case 5: k.nz(k.a = v_); break; case 6: k.cmp(k.a, v_); break; default: k.sbc(v_); }
                break;
            }
            if ((op & 3) == 3 && how == 4) { k.wr(k.find(mode, k.y, false), k.a & k.x); return; }
            if ((op & 3) == 3 && how == 5) { k.nz(k.a = k.x = k.rd(k.find(mode, k.y, true))); break; }
            {
                const uint32_t p = k.find(mode, k.x, false);
                uint8_t v_ = k.rd(p);
                k.wr(p, v_);
                v_ = k.shift(how, v_);
                k.wr(p, v_);
                if ((op & 3) == 3) switch (how) { case 0: k.nz(k.a |= v_); break; case 1: k.nz(k.a &= v_); break; case 2: k.nz(k.a ^= v_); break; case 3: k.adc(v_); break; case 6: k.cmp(k.a, v_); break; default: k.sbc(v_); }
            }
    }
    k.done();
}

#ifndef __arm__
extern "C" int beebRun(Cpu* c) { while (c->left >= 0) { if (*c->pc == 0x02) return 1; c->step(); } return 0; }
#endif
}
