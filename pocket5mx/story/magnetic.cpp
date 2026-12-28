// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Magnetic Scrolls's adventures, in the .mag files that people have made from them, with their pictures from the .gfx beside one. They were
// written for the 68000, with some instructions of their own, and that's what's here. What each of those does, and where it isn't quite a
// 68000, was learnt from Magnetic by Niclas Karlsson, David Kinder, Stefan Meier and Paul David Doherty (GPL v2 or later).
#include "story.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace story {
namespace {
constexpr size_t BACKS = 24, BACK_BYTES = 400000;
constexpr uint32_t PAD = 8, PATIENCE = 2000000;

class Magnetic : public Teller {
public:
    explicit Magnetic(Stage& s) : out(s) {}

    bool load(std::string f) {
        auto four = [&](size_t a) { return uint32_t(uint8_t(f[a])) << 24 | uint32_t(uint8_t(f[a + 1])) << 16 | uint32_t(uint8_t(f[a + 2])) << 8 | uint8_t(f[a + 3]); };
        if (f.size() < 100 || f.compare(0, 4, "MaSc") || four(8) != 42 || uint8_t(f[13]) > 4) return false;
        version = uint8_t(f[13]);
        const uint32_t code = four(14), one = four(18), two = four(22), dict = four(26), n = uint32_t(f.size()) - 42;
        decode = four(30); turn = four(38); strings = one;
        if (code < 1000 || code > n || one > n - code || two > n - code - one || dict > n - code - one - two || decode > one + two) return false;
        first.assign(f.begin() + 42, f.begin() + 42 + long(code));
        while (first.size() & 3) first.push_back(0);
        words.assign(f.begin() + 42 + long(code), f.begin() + 42 + long(code + one + two));
        firstDict.assign(f.begin() + 42 + long(code + one + two), f.begin() + 42 + long(code + one + two + dict));
        small = version < 4 && first.size() <= 0x10000;
        size = small ? 0x10000 : uint32_t(first.size());
        f.clear(); f.shrink_to_fit();
        afresh();
        return true;
    }

    bool over() const override { return ended; }
    const char* wrong() const override { return trouble; }
    bool typed() const override { return false; }
    void afresh() override {
        again();
        seed = out.chance(); properties = sub = table = tableSize = props = propsSize = 0;
        big = period = pipe = false; last = 0; textAt = 0; textBit = 1;
        said.clear(); top.clear(); along.clear(); line.clear(); lineAt = 0; backs.clear(); prompt = false; ended = stopped = false; trouble = nullptr;
    }

    void tell() override {
        stopped = ended;
        while (!stopped) {
            for (int i = 0; i < 20000 && !stopped; i++) step();
            if (!stopped && out.leaving()) { asked = pc; stopped = true; }
        }
        flush();
    }

    // What's changed in memory since it began, and the rest. It's said to be where it asks.
    std::string keep() const override {
        std::string s = "KPMS";
        auto two = [&](uint32_t v) { s += char(v); s += char(v >> 8); };
        auto four = [&](uint32_t v) { two(v); two(v >> 16); };
        s += char(version);
        for (uint32_t v : r) four(v);
        four(asked); four(seed); four(textAt); four(uint32_t(first.size()));
        s += char(z | n << 1 | c << 2 | v << 3 | quick << 4 | big << 5 | period << 6 | pipe << 7); s += char(last); s += char(textBit); s += char(prompt);
        for (uint32_t v : {properties, sub, table, tableSize, props, propsSize}) two(v);
        const std::string left = line.substr(lineAt, 250);
        s += char(left.size()); s += left;
        s += char(shown.size()); s += shown;
        s += char(along.size()); s += along;
        auto changes = [&](const std::vector<uint8_t>& now, const std::vector<uint8_t>& was, uint32_t n) {
            for (uint32_t i = 0; i < n;) {
                uint32_t k = i;
                while (k < n && k - i < 0xFFFC) {
                    if (!(k & 3) && k + 4 <= n) { uint32_t a, b = 0; memcpy(&a, &now[k], 4); if (k + 4 <= was.size()) memcpy(&b, &was[k], 4); else for (uint32_t j = 0; j < 4; j++) if (k + j < was.size()) reinterpret_cast<uint8_t*>(&b)[j] = was[k + j]; if (a == b) { k += 4; continue; } }
                    if (now[k] != (k < was.size() ? was[k] : 0)) break;
                    k++;
                }
                two(k - i); i = k;
                // As far as there are four together that haven't.
                uint32_t same = 0;
                while (k < n && k - i < 0xFFFC && same < 4) { same = now[k] == (k < was.size() ? was[k] : 0) ? same + 1 : 0; k++; }
                if (same == 4) k -= 4;
                two(k - i); s.append(reinterpret_cast<const char*>(now.data()) + i, k - i); i = k;
            }
        };
        changes(mem, first, size); changes(dict, firstDict, uint32_t(dict.size()));
        return s;
    }
    bool resume(const std::string& s) override {
        if (s.size() < 105 || s.compare(0, 4, "KPMS") || s[4] != char(version)) return false;
        size_t a = 5;
        bool good = true;
        auto one = [&]() -> uint32_t { if (a >= s.size()) { good = false; return 0; } return uint8_t(s[a++]); };
        auto two = [&] { const uint32_t v = one(); return v | one() << 8; };
        auto four = [&] { const uint32_t v = two(); return v | two() << 16; };
        uint32_t regs[16];
        for (uint32_t& v : regs) v = four();
        const uint32_t at = four(), luck = four(), text = four();
        if (four() != first.size()) return false;
        const uint32_t f = one(), l = one(), bit = one(), p = one();
        uint32_t six[6];
        for (uint32_t& v : six) v = two();
        auto some = [&] { const uint32_t k = one(); std::string t; if (k > s.size() - a) good = false; else { t = s.substr(a, k); a += k; } return t; };
        const std::string left = some(), pic = some(), above = some();
        std::vector<uint8_t> m(size + PAD), d = firstDict;
        std::copy(first.begin(), first.end(), m.begin());
        auto changes = [&](std::vector<uint8_t>& to, uint32_t n) {
            for (uint32_t i = 0; i < n && good;) {
                i += two();
                const uint32_t k = two();
                if (i > n || k > n - i || k > s.size() - std::min(a, s.size())) { good = false; break; }
                memcpy(to.data() + i, s.data() + a, k); a += k; i += k;
            }
        };
        changes(m, size); changes(d, uint32_t(d.size()));
        if (!good) return false;
        mem.swap(m); dict.swap(d);
        std::copy(regs, regs + 16, r);
        pc = asked = at; seed = luck; textAt = text; textBit = uint8_t(bit); last = uint8_t(l); prompt = p & 1;
        z = f & 1; n = f >> 1 & 1; c = f >> 2 & 1; v = f >> 3 & 1; quick = f >> 4 & 1; big = f >> 5 & 1; period = f >> 6 & 1; pipe = f >> 7 & 1;
        properties = uint16_t(six[0]); sub = uint16_t(six[1]); table = uint16_t(six[2]); tableSize = uint16_t(six[3]); props = uint16_t(six[4]); propsSize = uint16_t(six[5]);
        line = left; lineAt = 0; said.clear(); top.clear(); begun = true; ended = stopped = false; trouble = nullptr;
        along = above; status();
        if (pic != shown) { shown = pic; picture(); }
        return true;
    }

private:
    Stage& out;
    std::vector<uint8_t> first, firstDict, mem, dict, words;       // as it all began, and as it is. words: what every sentence is packed in
    uint32_t size = 0, decode = 0, turn = 0, strings = 0;     // turn: where it goes to ask for the next line
    int version = 0;
    bool small = true;
    uint32_t r[16] = {}, pc = 0, asked = 0, seed = 1;
    bool z = false, n = false, c = false, v = false, quick = false;
    uint16_t properties = 0, sub = 0, table = 0, tableSize = 0, props = 0, propsSize = 0;
    bool big = false, period = false, pipe = false; uint8_t last = 0, textBit = 1; uint32_t textAt = 0;
    std::string said, top, along, line, shown;       // not printed yet; what's to go along the top, so far, and what's there; what's been typed; and the picture
    size_t lineAt = 0;
    bool prompt = false, begun = false, ended = false, stopped = false; const char* trouble = nullptr;
    std::vector<std::string> backs;
    uint32_t spent = 0;
    uint8_t one_ = 0, two_ = 0;                      // the instruction

    void fail(const char* why) { if (!trouble) trouble = why; ended = stopped = true; }
    // For whatever goes round until it finds something, in case it's not there.
    bool on() { if (++spent < PATIENCE) return true; fail("It went round and round."); return false; }
    void again() {
        mem.assign(size + PAD, 0); std::copy(first.begin(), first.end(), mem.begin()); dict = firstDict;
        std::fill(r, r + 16, 0u); r[15] = 0xFFFE; pc = asked = 0; z = n = c = v = quick = begun = false;
        if (!shown.empty()) { shown.clear(); picture(); }
    }

    // ------------------------------------------------ memory and registers

    uint8_t* at(uint32_t a) {
        if (small) return &mem[a & 0xFFFF];
        if (a < size) return &mem[a];
        // Wonderland does, if it's asked to open something there isn't. What it had there was somebody else's: here, nothing.
        memset(&mem[size], 0, PAD);
        return &mem[size];
    }
    static uint32_t two(const uint8_t* p) { return uint32_t(p[0] << 8 | p[1]); }
    static uint32_t four(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
    static void put2(uint8_t* p, uint32_t x) { p[0] = uint8_t(x >> 8); p[1] = uint8_t(x); }
    static void put4(uint8_t* p, uint32_t x) { put2(p, x >> 16); put2(p + 2, x); }
    uint8_t m1(uint32_t a) { return *at(a); }
    uint32_t m2(uint32_t a) { return two(at(a)); }
    uint16_t low(int i) const { return uint16_t(r[i]); }
    void low(int i, uint32_t x) { r[i] = (r[i] & 0xFFFF0000) | (x & 0xFFFF); }
    void byte(int i, uint32_t x) { r[i] = (r[i] & 0xFFFFFF00) | (x & 0xFF); }

    struct Place { uint32_t a; bool reg; };
    Place where(int mode, int g, int w) {
        switch (mode) {
            case 0: return {uint32_t(g), true};
            case 1: return {uint32_t(8 + g), true};
            case 2: return {r[8 + g], false};
            case 3: { const uint32_t a = r[8 + g]; r[8 + g] += 1u << w; return {a, false}; }
            case 4: r[8 + g] -= 1u << w; return {r[8 + g], false};
            case 5: { const uint32_t a = r[8 + g] + uint32_t(int32_t(int16_t(m2(pc)))); pc += 2; return {a, false}; }
            case 6: { const uint32_t a = extra(r[8 + g]); return {a, false}; }
        }
        switch (g) {
            case 0: { const uint32_t a = m2(pc); pc += 2; return {a, false}; }
            case 1: { const uint32_t a = four(at(pc)); pc += 4; return {a, false}; }
            case 2: { const uint32_t a = pc + uint32_t(int32_t(int16_t(m2(pc)))); pc += 2; return {a, false}; }
            case 3: return {extra(pc), false};
            case 4: { const uint32_t a = pc + (w == 0); pc += w == 2 ? 4 : 2; return {a, false}; }
        }
        fail("It isn't a proper instruction.");
        return {0, true};
    }
    uint32_t extra(uint32_t a) {
        const uint8_t* p = at(pc);
        pc += 2;
        return a + uint32_t(int32_t(int8_t(p[1]))) + (p[0] & 8 ? r[p[0] >> 4] : uint32_t(int32_t(int16_t(r[p[0] >> 4]))));
    }
    Place where(uint8_t b, int w) { return where(b >> 3 & 7, b & 7, w); }
    uint32_t get(Place p, int w) {
        if (p.reg) return w == 0 ? r[p.a] & 0xFF : w == 1 ? r[p.a] & 0xFFFF : r[p.a];
        const uint8_t* q = at(p.a);
        return w == 0 ? *q : w == 1 ? two(q) : four(q);
    }
    void put(Place p, int w, uint32_t x) {
        if (p.reg) { if (w == 0) byte(int(p.a), x); else if (w == 1) low(int(p.a), x); else r[p.a] = x; return; }
        uint8_t* q = at(p.a);
        if (w == 0) *q = uint8_t(x); else if (w == 1) put2(q, x); else put4(q, x);
    }
    static uint32_t mask(int w) { return w == 0 ? 0xFF : w == 1 ? 0xFFFF : 0xFFFFFFFF; }
    static uint32_t whole(uint32_t x, int w) { return w == 0 ? uint32_t(int32_t(int8_t(x))) : w == 1 ? uint32_t(int32_t(int16_t(x))) : x; }
    void flags(uint32_t x, int w) { x &= mask(w); z = !x; n = x >> ((8 << w) - 1); }
    void push(uint32_t x) { r[15] -= 4; put4(at(r[15]), x); }
    uint32_t pop() { const uint32_t x = four(at(r[15])); r[15] += 4; return x; }

    // ------------------------------------------------ the instructions

    uint32_t add(uint32_t a, uint32_t b, int w) { const uint32_t x = (a + b) & mask(w); c = b > x; if (version < 3 || !quick) { v = false; flags(x, w); } return x; }
    uint32_t less(uint32_t a, uint32_t b, int w) { const uint32_t x = (a - b) & mask(w); c = b > a; if (version < 3 || !quick) { v = false; flags(x, w); } return x; }
    uint32_t logic(uint32_t x, int w) { c = v = false; flags(x, w); return x; }
    bool test(int k) const {
        bool t;
        switch (k >> 1 & 7) {
            case 0: t = true; break;
            case 1: t = !(z || c); break;
            case 2: t = !c; break;
            case 3: t = !z; break;
            case 4: t = !v; break;
            case 5: case 6: t = !n; break;
            default: t = !(z || n);
        }
        return t != bool(k & 1);
    }
    void branch(uint8_t b) { if (b) pc += uint32_t(int32_t(int8_t(b))); else pc += uint32_t(int32_t(int16_t(m2(pc)))); }
    uint32_t constant(int w) { const uint32_t x = w == 2 ? four(at(pc)) : w ? m2(pc) : at(pc)[1]; pc += w == 2 ? 4 : 2; return x; }
    void bits(Place p, uint32_t k) {
        const int w = p.reg && p.a < 8 ? 2 : 0;
        k = 1u << (k & (w ? 31 : 7));
        const uint32_t x = get(p, w);
        z = !(x & k);
        switch (two_ >> 6) { case 1: put(p, w, x ^ k); break; case 2: put(p, w, x & ~k); break; case 3: put(p, w, x | k); }
    }
    void lea() {
        if ((two_ & 0xC0) != 0xC0) { fail("There's an instruction in it that isn't known."); return; }
        const Place p = where(two_, 2);
        if (p.reg) fail("It isn't a proper instruction."); else r[8 + (one_ >> 1 & 7)] = p.a;
    }
    void many(bool in) {
        const int w = two_ >> 6 & 1 ? 2 : 1;
        const uint8_t b = two_;
        const uint32_t l = m2(pc);
        pc += 2;
        for (int i = 0; i < 16; i++) if (l >> i & 1) { const Place p = where(b, w); if (!in) put(p, w, r[15 - i]); else if (w == 2) r[i] = get(p, w); else low(i, get(p, w)); }
    }

    void step() {
        if (pc == turn && turn) { prompt = true; line.clear(); lineAt = 0; }
        if (!small && pc >= size) { fail("It ran off the end."); return; }
        const uint8_t* p = at(pc);
        const uint8_t a = one_ = p[0], b = two_ = p[1];
        pc += 2;
        const int w = b >> 6, g = a >> 1 & 7;        // g: the other register
        switch (a >> 4) {
            case 0: {
                if (a & 1) { const Place q = where(b, 0); bits(q, r[g]); return; }
                if (a == 8) { const uint32_t k = at(pc)[1]; pc += 2; bits(where(b, 0), k); return; }
                if ((b == 0x3C || b == 0x7C) && (a == 0 || a == 2 || a == 10)) {
                    const uint32_t f = at(pc)[1], now = uint32_t(c | v << 1 | z << 2 | n << 3), x = a == 0 ? now | f : a == 2 ? now & f : now ^ f;
                    pc += 2;
                    c = x & 1; v = x >> 1 & 1; z = x >> 2 & 1; n = x >> 3 & 1;
                    return;
                }
                if (w == 3 || a == 14) break;
                const uint32_t k = constant(w);
                const Place q = where(b, w);
                const uint32_t x = get(q, w);
                switch (a) {
                    case 0: put(q, w, logic(x | k, w)); return;
                    case 2: put(q, w, logic(x & k, w)); return;
                    case 4: put(q, w, less(x, k, w)); return;
                    case 6: put(q, w, add(x, k, w)); return;
                    case 10: put(q, w, logic(x ^ k, w)); return;
                    case 12: quick = false; less(x, k, w); return;
                }
                break;
            }
            case 1: case 2: case 3: {
                const int y = a >> 4 == 1 ? 0 : a >> 4 == 2 ? 2 : 1, mode = (b >> 6 & 3) | (a << 2 & 4);
                const Place from = where(b, y), to = where(mode, g, y);
                const uint32_t x = get(from, y);
                put(to, y, x);
                if (version < 2 || mode != 1) logic(x, y);
                return;
            }
            case 4: other(a, b, w); return;
            case 5: {
                if (w == 3) {
                    if ((b >> 3 & 7) == 1) { if (test(a & 15)) { pc += 2; return; } low(b & 7, r[b & 7] - 1); if (low(b & 7) != 0xFFFF) branch(0); else pc += 2; return; }
                    const Place q = where(b, 0);
                    put(q, 0, test(a & 15) ? 0xFF : 0);
                    return;
                }
                const Place q = where(b, w);
                quick = (b >> 3 & 7) == 1;
                const uint32_t x = get(q, w), k = g ? uint32_t(g) : 8;
                put(q, w, a & 1 ? less(x, k, w) : add(x, k, w));
                return;
            }
            case 6:
                if (a == 0x61) push(b ? pc : pc + 2);
                else if (a == 0x60 && b == 0xFE) { ended = stopped = true; return; }
                else if (a != 0x60 && !test(a & 15)) { if (!b) pc += 2; return; }
                branch(b);
                return;
            case 7: r[g] = uint32_t(int32_t(int8_t(b))); z = !b; n = b >> 7; return;
            case 8: case 12: {
                if (a >> 4 == 12 && a & 1) {
                    const int k = b & 7;
                    switch (b & 0xF8) { case 0x40: std::swap(r[g], r[k]); return; case 0x48: std::swap(r[8 + g], r[8 + k]); return; case 0x88: std::swap(r[g], r[8 + k]); return; }
                }
                if (w == 3) break;
                const Place q = where(b, w);
                const uint32_t x = get(q, w), y = r[g] & mask(w), o = logic(a >> 4 == 8 ? x | y : x & y, w);
                put(a & 1 ? q : Place{uint32_t(g), true}, w, o);
                return;
            }
            case 9: case 13: {
                quick = false;
                const bool plus = a >> 4 == 13;
                if (w == 3) { const int y = a & 1 ? 2 : 1; const uint32_t x = whole(get(where(b, y), y), y); r[8 + g] += plus ? x : 0 - x; return; }
                const Place q = where(b, w);
                const uint32_t x = get(q, w), y = r[g] & mask(w);
                if (a & 1) put(q, w, plus ? add(x, y, w) : less(x, y, w)); else put({uint32_t(g), true}, w, plus ? add(y, x, w) : less(y, x, w));
                return;
            }
            case 10:
                switch (a & 15) {
                    case 0: case 1: case 12: case 13: case 14: case 15: own(b); return;
                    case 2: case 3: pc = pop(); return;
                    case 4: case 5: push(b ? pc : pc + 2); branch(b); return;
                    case 6: case 7: if (w == 3) break; logic(get(where(b, w), w), w); return;
                    case 8: case 9: many(false); return;
                    default: many(true); return;
                }
                break;
            case 11: {
                quick = false;
                if (w == 3) { const int y = a & 1 ? 2 : 1; const uint32_t x = get(where(b, y), y); less(r[8 + g] & mask(y), x, y); return; }
                const Place q = where(b, w);
                const uint32_t x = get(q, w), y = r[g] & mask(w);
                if (a & 1) put(q, w, logic(x ^ y, w)); else less(y, x, w);
                return;
            }
            case 14: {
                const int y = w == 3 ? 2 : w;
                const Place q = w == 3 ? where(b, y) : Place{uint32_t(b & 7), true};
                const int kind = w == 3 ? a >> 1 & 3 : b >> 3 & 3;
                int k = w == 3 ? 1 : b & 0x20 ? int(r[g] & 0xFF) : g ? g : 8;
                uint32_t x = get(q, y);
                const uint32_t high = 1u << ((8 << y) - 1);
                for (; k-- > 0;) {
                    if (a & 1) { c = x & high; x = (x << 1 | (c && kind == 3)) & mask(y); }
                    else { c = x & 1; x = x >> 1 | (c && kind == 3 ? high : 0); }
                }
                put(q, y, x); flags(x, y);
                return;
            }
            case 15: {
                if (version == 0) { letter(uint8_t(r[1])); return; }
                if (version > 1) {
                    const uint32_t k = uint32_t(a & 7) << 8 | b;
                    if (k >= tableSize) {
                        if (!(a & 8)) push(pc);
                        const uint16_t to = uint16_t(table + 2 * ((uint32_t(a) << 8 | b | 0x800) ^ 0xFFFF));
                        pc = to + uint32_t(int32_t(int16_t(m2(to))));
                        return;
                    }
                }
                push(pc); pc = sub;
                return;
            }
        }
        fail("There's an instruction in it that isn't known.");
    }

    void other(uint8_t a, uint8_t b, int w) {
        if (a & 1) { lea(); return; }
        switch (a) {
            case 0x42: if (w == 3) break; put(where(b, w), w, 0); n = c = false; z = true; return;
            case 0x44:
                if (w == 3) { const uint32_t f = get(where(b, 1), 1); c = f & 1; v = f >> 1 & 1; z = f >> 2 & 1; n = f >> 3 & 1; return; }
                { const Place q = where(b, w); const uint32_t x = (0 - get(q, w)) & mask(w); put(q, w, x); c = x; v = false; flags(x, w); }
                return;
            case 0x46: if (w == 3) break; { const Place q = where(b, w); put(q, w, logic(~get(q, w) & mask(w), w)); } return;
            case 0x48: {
                uint32_t& d = r[b & 7];
                if ((b & 0xF8) == 0x40) { d = d >> 16 | d << 16; flags(d, 2); }
                else if ((b & 0xF8) == 0x80) { low(b & 7, whole(d, 0)); flags(d, 1); }
                else if ((b & 0xF8) == 0xC0) { d = whole(d, 1); flags(d, 2); }
                else if (w == 1) { const Place q = where(b, 2); if (q.reg) break; push(q.a); }
                else many(false);
                return;
            }
            case 0x4A: if (w == 3) break; logic(get(where(b, w), w), w); return;
            case 0x4C: many(true); return;
            case 0x4E:
                if (b == 0x75) { pc = pop(); return; }
                if (b == 0x71) return;
                if (b < 0x80) break;
                { const Place q = where(b, 2); if (q.reg) break; if (w == 2) push(pc); pc = q.a; }
                return;
        }
        fail("There's an instruction in it that isn't known.");
    }

    // ------------------------------------------------ what it says

    void flush() {
        for (char x : said) out.print(uint8_t(x));
        said.clear();
    }
    void print(char x) { if (x == 8) { if (!said.empty()) said.pop_back(); return; } said += x; if (said.size() > 200) { const std::string l = said.substr(196); said.resize(196); flush(); said = l; } }
    void print(const char* t) { while (*t) print(*t++); }

    void status() {
        const size_t cut = along.find('\t');
        auto trimmed = [](std::string t) { std::erase(t, '\t'); while (!t.empty() && t.back() == ' ') t.pop_back(); t.erase(0, std::min(t.size(), t.find_first_not_of(' '))); return t; };
        out.status(trimmed(along.substr(0, cut)), cut == along.npos ? "" : trimmed(along.substr(cut)));
    }
    void letter(uint8_t x) {
        if (x == 0xFF) { big = true; return; }
        x &= 0x7F;
        if (r[3] & 0xFF) {                           // it's for along the top
            if (x == '_' || x == '@') x = ' ';
            if (x >= 'a' && x <= 'z') x &= 0xDF;
            if (version == 4) return;
            if (x != '\n') { if (top.size() < 100) top += char(x); return; }
            along = top; top.clear();
            status();
            return;
        }
        if (x == '^') x = '\n';
        if (x == '@') { if (r[2] & 0xFF) return; x = 's'; }
        if (version < 3 && x == '~') { last = '~'; x = '\n'; }
        if ((x > '@' && x < '[') || (x > '`' && x < '{')) {
            if (big) { x &= 0xDF; big = false; }
            if (period) letter(' ');
        }
        period = false;
        if (version == 4 && x == ' ' && last == '\n') return;
        if (x == '.' || x == '?' || x == '!' || x == '\n') big = true; else if (x == '"') big = false;
        if ((x == ' ' || x == '\n') && x == last) return;
        if (version < 3) {
            if (pipe) { pipe = false; return; }
            if (x == '|') { pipe = true; return; }
        } else if (x == '~') { x = '\n'; if (last != '\n') letter('\n'); }
        last = x;
        if (x == '_') x = ' ';
        if (x == '.' || x == ',' || x == ';' || x == ':' || x == '!' || x == '?') period = true;
        print(char(x));
    }

    // A sentence's letters are each as many bits as it takes to get from the top of a tree to it.
    uint8_t packed(uint32_t a) const { return a < words.size() ? words[a] : 0; }
    void sentence() {
        uint32_t at = textAt; uint8_t bit = textBit;
        if (!c) {
            const uint32_t k = low(0);
            at = 0; bit = 1;
            if (k) {
                at = uint32_t(packed(decode + 0x100 + 2 * k)) << 8 | packed(decode + 0x101 + 2 * k);
                const uint32_t second = uint32_t(packed(decode + 0x100)) << 8 | packed(decode + 0x101);
                if (second && k >= second) at += strings;
            }
        }
        uint8_t x;
        do {
            x = 0;
            while (x < 0x80 && on()) { x = packed(decode + (packed(at) & bit ? 0x80u : 0u) + x); bit = uint8_t(bit << 1); if (!bit) { bit = 1; at++; } }
            x &= 0x7F;
            if (x && (x != '@' || last != ' ')) letter(x);
        } while (x && (x != '@' || last != ' ') && !stopped);
        // Where it's to go on from, if it's not the end: another can come before that.
        c = x;
        if (x) { textAt = at; textBit = bit; }
    }

    uint32_t luck() { seed = 1103515245u * seed + 12345u; return seed & 0x7FFFFFFF; }

    // ------------------------------------------------ what's said to it

    // The next letter that's been typed, asking for a line if there isn't one. -1 if it's somewhere else now, or being left.
    int typedNext() {
        if (lineAt < line.size()) return uint8_t(line[lineAt++]);
        asked = pc - 2;
        line.clear(); lineAt = 0;
        flush();
        // Wonderland starts without its pictures, which nobody'd guess.
        if (prompt && !begun) { begun = true; std::string s; if (version == 4 && shown.empty() && out.beside(".gfx", 0, 4, s)) { line = "graphics\n"; lineAt = 1; prompt = false; return line[0]; } }
        std::string mine;
        if (prompt) mine = keep();
        for (;;) {
            std::string s;
            const int k = out.line(s, 200, 0, "");
            if (k == ELSEWHERE) return -1;
            if (k == LEFT) { pc = asked; stopped = true; return -1; }
            std::string w;
            for (char x : s) if (x != ' ' && x != '#') w += char(x | 32);
            const bool undo = prompt && w == "undo";
            if (k == TOOK_BACK || undo) {
                if (backs.empty()) { if (undo) { print("There's nothing to take back.\n\n>"); flush(); continue; } pc = asked; return -1; }
                if (undo) { print("[Taken back]\n\n>"); flush(); }
                const std::string b = backs.back();
                backs.pop_back(); resume(b);
                return -1;
            }
            if (k < 0) { pc = asked; return -1; }
            if (prompt && w == "save") { print(out.save(mine) ? "Saved.\n\n>" : "It hasn't been saved.\n\n>"); flush(); continue; }
            if (prompt && (w == "restore" || w == "load")) {
                std::string b;
                if (out.restore(b) && resume(b)) { print("Restored.\n\n>"); flush(); return -1; }
                print("It hasn't been restored.\n\n>"); flush();
                continue;
            }
            for (char& x : s) if (x < 32 || x > 126) x = ' ';
            if (prompt) {
                backs.push_back(std::move(mine));
                size_t all = 0;
                for (const std::string& b : backs) all += b.size();
                while (backs.size() > BACKS || (all > BACK_BYTES && backs.size() > 1)) { all -= backs[0].size(); backs.erase(backs.begin()); }
            }
            prompt = false;
            line = s + "\n"; lineAt = 1;
            return uint8_t(line[0]);
        }
    }

    // ------------------------------------------------ the instructions of their own

    uint8_t entry(uint32_t a) { return firstDict.empty() ? m1(uint16_t(a)) : a < dict.size() ? dict[a] : 0x81; }
    void own(uint8_t b) {
        spent = 0;
        if (b < 0xDD || (version < 4 && b < 0xE4) || (version < 2 && b < 0xED)) {
            const int k = typedNext();
            if (k >= 0) { luck(); r[1] = uint32_t(k); }
            return;
        }
        switch (b) {
            case 0xDE: byte(1, 1); return;
            case 0xDF: {
                const uint32_t a = r[9];
                switch (m1(a + 2)) {
                    case 7: { std::string s; for (uint32_t i = a + 3; s.size() < 8 && m1(i); i++) s += char(m1(i)); show(s); break; }
                    case 10: if (m1(a + 3) == 4) hints(); else print("[There's no window for that here.]\n"); break;
                }
                return;
            }
            case 0xE1: {
                const uint32_t to = r[9];
                std::string s;
                do { const int k = typedNext(); if (k < 0) return; s += char(k); } while (s.back() != '\n');
                luck();
                for (size_t i = 0; i < s.size(); i++) *at(to + uint32_t(i)) = uint8_t(s[i]);
                r[9] = to + uint32_t(s.size()) - 1;
                low(1, s.size() == 1);
                return;
            }
            case 0xE3: if (!r[1] && (version < 4 || !r[6])) show(""); return;
            case 0xE4: low(15, r[15] + 4); pc = pop(); return;
            case 0xE5: case 0xE6: pc = pop(); z = b == 0xE5; return;
            case 0xE7: z = true; return;
            case 0xE8: z = false; return;
            case 0xE9: { uint16_t to = low(8), a = low(9); uint8_t x; do { x = a < dict.size() ? dict[a] : 0x80; a++; *at(to++) = x; } while (x < 0x80 && on()); low(8, to); low(9, a); return; }
            case 0xEA: { uint16_t a = low(9); const uint32_t was = r[3]; byte(3, r[1]); uint8_t x; do { x = a < dict.size() ? dict[a] : 0x80; a++; letter(x); } while (x < 0x80 && on()); low(9, a); byte(3, was); return; }
            case 0xEB: if (low(9) < dict.size()) dict[low(9)] = uint8_t(r[1]); return;
            case 0xEC: byte(1, low(9) < dict.size() ? dict[low(9)] : 0); return;
            case 0xED: ended = stopped = true; return;
            case 0xEE: again(); return;
            case 0xF0: { const uint32_t k = r[0] & 0xFF; show(r[1] & 0xFF ? std::string(1, char(k)) : ""); return; }
            case 0xF1: { uint16_t a = low(9); for (uint32_t k = low(0); k; k--) while (m1(a++) && on()) {} low(9, a); return; }
            case 0xF2: {
                c = false;
                low(0, r[2]); property();
                uint16_t a = low(8);
                while (low(2) && on()) {
                    if ((m2(uint16_t(a + 12)) & 0x3FFF) || low(2) == (low(4) & 0x7FFF)) { c = true; break; }
                    a = uint16_t(a - 14); low(2, r[2] - 1);
                }
                return;
            }
            case 0xF3: letter(uint8_t(r[1])); return;
            // Usually these are seen to before it gets this far. Where it was is before it was asked to.
            case 0xF4: byte(7, backs.empty() || !out.save(backs.back())); return;
            case 0xF5: { std::string s; if (out.restore(s) && resume(s)) return; byte(7, 1); return; }
            case 0xF6: { const uint32_t k = r[1] & 0xFF; low(1, luck() % (k ? k : 1)); return; }
            case 0xF7: { const uint32_t k = luck() & 0xFFFF; byte(0, k + (k >> 8)); return; }
            case 0xF8: sentence(); return;
            case 0xF9: carried(); return;
            case 0xFA: {
                uint16_t a = low(8);
                bool it;
                do {
                    it = r[5] & 0xFF ? (m2(a) & 0x3FFF) == low(2) : m1(a) == uint8_t(r[2]);
                    if (low(3) == low(4)) { c = false; low(8, a); }
                    else { low(3, r[3] + 1); a = uint16_t(a + 14); if (it) { c = true; low(8, a); } }
                } while (!it && low(3) != low(4) && on());
                return;
            }
            case 0xFB: { uint16_t a = low(9); do { while (entry(a++) < 0x80 && on()) {} low(2, r[2] - 1); } while (low(2) && on()); low(9, a); return; }
            case 0xFC: {
                uint16_t a = low(8), e = low(9);
                do { while (entry(a++) < 0x80 && on()) {} while (m1(e++) && on()) {} low(0, r[0] - 1); } while (low(0) && on());
                low(8, a); low(9, e);
                return;
            }
            case 0xFD:
                properties = low(8);
                if (version > 0) sub = low(11);
                if (version > 1) { table = low(13); tableSize = uint16_t(low(7) + 1); }
                if (version > 2) { props = low(14); propsSize = low(6); }
                return;
            case 0xFE: property(); return;
            case 0xFF: lookUp(); return;
        }
    }

    void property() {
        uint32_t k;
        if (version > 2 && (low(0) & 0x3FFF) > propsSize) k = m2(uint16_t(uint16_t((uint32_t(propsSize - (low(0) & 0x3FFF)) ^ 0xFFFF) << 1) + props));
        else { if (version < 2) r[0] &= 0x7FFF; else low(0, r[0] & 0x7FFF); k = low(0); }
        r[8] = (k & 0x3FFF) * 14 + properties;
    }

    void carried() {
        z = false;
        uint16_t k = low(0);
        do {
            low(0, k);
            while (on()) {
                property();
                const uint16_t a = low(8);
                if (m1(uint16_t(a + 5)) & 1) break;
                const uint8_t f = m1(uint16_t(a + 6));
                const uint32_t in = m2(uint16_t(a + 8));
                if (!f) { if (!in) z = true; break; }
                if (f & 0xCC) break;
                if (!in) { z = true; break; }
                low(0, in);
            }
            k--;
        } while (!z && k && on());
        low(0, k + 1u);
    }

    // What a word can be: everything in the dictionary that it's the start or all of, less whatever the words before it say that it isn't.
    void lookUp() {
        const uint16_t more = low(13); uint16_t to = low(10), a = low(11), lists = low(8);
        low(13, r[14]);
        uint16_t bank = uint8_t(r[6]), word = 0;
        uint8_t flag = 0, matched = 0, longest = 0, x;
        low(0, 0);
        while ((x = entry(a)) != 0x81 && on()) {
            bool take = false, over = false;
            if (x == 0x82) { flag = matched = 0; word = 0; low(14, r[13]); bank++; a++; continue; }
            const uint8_t whole = x, y = m1(low(14)) & 0x5F;
            x &= 0x5F;
            if (whole >= 0x80) {
                if (y == x) {
                    low(14, r[14] + 1);
                    const uint8_t e = m1(low(14));
                    if (!e || e == ' ' || e == '\'' || (!version && matched > 6)) {
                        if (e == '\'') { low(14, r[14] + 1); low(0, 0x200u + m1(low(14))); }
                        take = version < 4 || whole != 0xA0;
                        if (!take) continue;         // as it does: the same letter's looked at again
                    } else over = true;
                } else if (!version && matched > 6 && !y) take = true;
                else over = true;
            } else if ((y == x && x) || (version && !y && x == 0x5F)) {
                if (version && !y && x == 0x5F) flag = 0x80;
                matched++; low(14, r[14] + 1); a++;
            } else if (!version && matched > 6 && !y) take = true;
            else over = true;
            if (take) {
                *at(low(10)) = version ? flag : 0; *at(low(10) + 1u) = uint8_t(bank); put2(at(low(10) + 2u), word);
                low(10, r[10] + 4);
                longest = std::max(longest, matched);
                over = true;
            }
            if (over) { low(14, r[13]); flag = matched = 0; word++; while (entry(a++) < 0x80 && on()) {} }
        }
        put2(at(low(10)), 0xFFFF);

        const uint16_t from = to;
        if (version) {                               // some only stand for another
            while ((x = m1(to + 1u)) != 0xFF && on()) {
                if (x == 0x0B) { const uint32_t e = more + m2(to + 2u) * 2, k = firstDict.empty() ? m2(uint16_t(e)) : uint32_t(entry(uint16_t(e)) << 8 | entry(uint16_t(e + 1))); *at(to + 1u) = k & 0x1F; put2(at(to + 2u), k >> 5); }
                to = uint16_t(to + 4);
            }
            to = from;
        }

        low(1, 0);
        uint8_t all = 0;
        uint16_t next = to;
        while ((bank = m1(next + 1u)) != 0xFF && on()) {
            uint16_t said = low(9);                  // the words that came before it
            byte(1, 0);
            flag = m1(next); word = uint16_t(m2(next + 2u));
            next = uint16_t(next + 4);
            if (m2(said) && bank == 6) {
                for (uint16_t i = word; i && on(); i--) while (m1(lists++) && on()) {}
                const uint16_t mine = lists;
                uint32_t w;
                do {
                    lists = mine;
                    const uint8_t k = m1(said + 1u);
                    if ((w = m2(said))) {
                        said = uint16_t(said + 2);
                        while ((x = m1(lists++)) && x - 3 != k && on()) {}
                        if (x - 3 != k) byte(1, 1);
                    }
                } while (w && !(r[1] & 0xFF) && on());
                lists = low(8);
            }
            if (!(r[1] & 0xFF)) { all |= flag; *at(to) = all; *at(to + 1u) = uint8_t(bank); put2(at(to + 2u), word); to = uint16_t(to + 4); }
        }
        low(10, to);
        if (all & 0x80) {
            uint16_t e = uint16_t(from);
            while (!(m1(e) & 0x80) && on()) e = uint16_t(e + 4);
            put4(at(from), four(at(e)) & 0x7FFFFFFF);
            r[10] = from + 4u;
            if (longest > 1) low(13, r[13] + longest - 2);
        }
        low(14, r[13] + 1);
    }

    // ------------------------------------------------ pictures

    void show(const std::string& s) { if (s != shown) { shown = s; picture(); } }
    void picture() {
        std::vector<uint8_t> dots; int w = 0, h = 0; uint32_t colours[16] = {};
        if (shown.empty() || !(version < 4 ? drawn(dots, w, h, colours) : planes(dots, w, h, colours))) { out.picture(0, 0, {}); return; }
        // Greys, as far apart as they'll go.
        uint32_t used[16] = {};
        for (uint8_t d : dots) used[d & 15]++;
        int light[16], least = 10000, most = 0;
        for (int i = 0; i < 16; i++) { light[i] = int((colours[i] >> 8 & 7) * 30 + (colours[i] >> 4 & 7) * 59 + (colours[i] & 7) * 11); if (used[i] > dots.size() / 200) { least = std::min(least, light[i]); most = std::max(most, light[i]); } }
        for (int& l : light) l = std::clamp((l - least) * 255 / std::max(1, most - least), 0, 255);
        for (uint8_t& d : dots) d = uint8_t(light[d & 15]);
        out.picture(w, h, std::move(dots));
    }
    static uint32_t w2(const std::string& s, size_t a) { return a + 2 <= s.size() ? uint32_t(uint8_t(s[a]) << 8 | uint8_t(s[a + 1])) : 0; }
    static uint32_t w4(const std::string& s, size_t a) { return w2(s, a) << 16 | w2(s, a + 2); }
    static uint32_t back2(const std::string& s, size_t a) { return a + 2 <= s.size() ? uint32_t(uint8_t(s[a + 1]) << 8 | uint8_t(s[a])) : 0; }
    // Before Wonderland: numbered, and each dot packed as sentences are.
    bool drawn(std::vector<uint8_t>& dots, int& w, int& h, uint32_t (&colours)[16]) {
        std::string s;
        const uint32_t k = uint8_t(shown[0]);
        if (k > 31 || !out.beside(".gfx", 0, 136, s) || s.compare(0, 4, "MaPi")) return false;
        const uint32_t from = w4(s, 8 + 4 * k), next = k < 31 ? w4(s, 12 + 4 * k) : 0, to = next > from ? next : w4(s, 4);
        if (from < 8 || to <= from || to - from > 100000 || !out.beside(".gfx", from, to - from, s) || s.size() < 0x60) return false;
        for (size_t i = 0; i < 16; i++) colours[i] = w2(s, 0x1C + 2 * i);
        w = int(w2(s, 4)) - int(w2(s, 2)); h = int(w2(s, 6));
        if (w < 1 || h < 1 || w > 640 || h > 400) return false;
        const uint32_t top = w2(s, 0x3C);
        const size_t tree = 0x42, all = size_t(w) * size_t(h);
        size_t j = tree + top * 2 + 2;
        dots.resize(all);
        int bit = 7; uint32_t left = 0; uint8_t x = 0;
        for (size_t i = 0; i < all; i++, left--) {
            if (!left) {
                uint32_t q = top;
                while (q < 0x80) { if (j >= s.size() || tree + 2 * q + 1 >= s.size()) return false; q = uint8_t(s[tree + 2 * q + !(s[j] >> bit & 1)]); if (!bit--) { bit = 7; j++; } }
                q &= 0x7F;
                if (q >= 0x10) left = q - 0x10; else { x = uint8_t(q); left = 1; }
                if (!left) return false;
            }
            dots[i] = x;
        }
        for (size_t i = size_t(w); i < all; i++) dots[i] ^= dots[i - size_t(w)];
        // Without what's empty above and below.
        auto empty = [&](int y) { return std::all_of(dots.begin() + y * w, dots.begin() + (y + 1) * w, [](uint8_t d) { return !d; }); };
        while (h && empty(h - 1)) h--;
        int skip = 0;
        while (skip < h && empty(skip)) skip++;
        h -= skip;
        dots.resize(size_t((h + skip) * w)); dots.erase(dots.begin(), dots.begin() + skip * w);
        return h > 0;
    }
    // From Wonderland on: named, and a bit of every dot in each of four planes. Those that move are still.
    bool planes(std::vector<uint8_t>& dots, int& w, int& h, uint32_t (&colours)[16]) {
        std::string s, l;
        if (!out.beside(".gfx", 0, 6, s) || s.compare(0, 4, "MaP2") || !out.beside(".gfx", 6, w2(s, 4), l)) return false;
        std::string mine = shown.substr(0, 6);
        mine.resize(6);
        size_t i = 0;
        while (i + 16 <= l.size() && l.compare(i, 6, mine)) i += 16;
        if (i + 16 > l.size()) return false;
        const uint32_t from = w4(l, i + 8), n = w4(l, i + 12);
        if (!from || n < 60 || !out.beside(".gfx", from, 48, s)) return false;
        for (size_t k = 0; k < 16; k++) colours[k] = back2(s, 4 + 2 * k);
        w = int(back2(s, 42)); h = int(back2(s, 44));
        const uint32_t all = back2(s, 38) << 16 | back2(s, 40);
        if (w < 1 || h < 1 || w > 640 || h > 400 || all > 130000 || !out.beside(".gfx", from + 48, all, s)) return false;
        const uint32_t row = all / uint32_t(h), plane = row / 4;
        if (plane * 8 < uint32_t(w)) return false;
        dots.resize(size_t(w * h));
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t d = 0; for (uint32_t k = 0; k < 4; k++) d |= uint8_t((uint8_t(s[uint32_t(y) * row + plane * k + uint32_t(x) / 8]) >> (7 - (x & 7)) & 1) << k); dots[size_t(y * w + x)] = d; }
        return true;
    }

    // ------------------------------------------------ hints

    void hints() {
        struct Page { uint32_t kind = 0, parent = 0; std::vector<std::string> lines; std::vector<uint32_t> to; };
        std::vector<Page> pages;
        std::string s;
        size_t a = 6;
        if (out.beside(".hnt", 0, 100000, s) && !s.compare(0, 4, "MaHt")) {
            auto two = [&] { const uint32_t v = back2(s, a); a += 2; return v; };
            for (uint32_t i = std::min<uint32_t>(back2(s, 4), 300); i && a < s.size(); i--) {
                Page p;
                const uint32_t k = two();
                p.kind = two();
                for (uint32_t j = 0; j < k && a < s.size(); j++) { const uint32_t l = two(); p.lines.push_back(s.substr(std::min(a, s.size()), l ? l - 1 : 0)); a += l; }
                if (p.kind == 1) for (uint32_t j = 0; j < k && a < s.size(); j++) p.to.push_back(two());
                p.parent = two();
                pages.push_back(std::move(p));
            }
        }
        if (pages.empty()) { print("[The hints are in a file that isn't with it.]\n"); return; }
        asked = pc - 2;
        uint32_t at = 0; size_t seen = 0;
        while (at < pages.size() && !pages[at].lines.empty()) {
            const Page& p = pages[at];
            const bool list = p.kind == 1, end = !list && seen + 1 >= p.lines.size();
            if (list) for (size_t i = 0; i < p.lines.size(); i++) print((std::to_string(i + 1) + ". " + p.lines[i] + "\n").c_str());
            else print((p.lines[std::min(seen, p.lines.size() - 1)] + "\n").c_str());
            print(list ? p.parent < pages.size() ? "A number, B to go back, or Enter to stop: " : "A number, or Enter to stop: " : end ? "That's the last one. B to go back, or Enter to stop: " : "N for more, B to go back, or Enter to stop: ");
            flush();
            std::string t;
            const int k = out.line(t, 20, 0, "");
            if (k == ELSEWHERE) return;
            if (k == LEFT) { pc = asked; stopped = true; return; }
            if (k < 0) return;
            const uint32_t n = uint32_t(atoi(t.c_str()));
            const char x = char((t.empty() ? 'e' : t[0]) | 32);
            if (list && n && n <= p.to.size()) { at = p.to[n - 1]; seen = 0; }
            else if (x == 'b' || x == 'p') { if (p.parent >= pages.size()) return; at = p.parent; seen = 0; }
            else if (!list && x == 'n' && !end) seen++;
            else return;
        }
    }
};
}

std::unique_ptr<Teller> openMagnetic(std::string file, Stage& s) {
    if (file.compare(0, 4, "MaSc")) return nullptr;
    std::unique_ptr<Magnetic> t(new Magnetic(s));
    if (!t->load(std::move(file))) return nullptr;
    return t;
}
}
