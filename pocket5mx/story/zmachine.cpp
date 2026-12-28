// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Infocom's Z-machine, versions 1 to 5, 7 and 8, from the Z-Machine Standards Document 1.1. Saved games are in Quetzal, so Frotz and others can have them.
#include "story.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace story {
namespace {
constexpr size_t DEEPEST = 1024, STACK = 32000, BACKS = 24;
constexpr uint16_t WIDE[69] = {0xE4, 0xF6, 0xFC, 0xC4, 0xD6, 0xDC, 0xDF, 0xBB, 0xAB, 0xEB, 0xEF, 0xFF, 0xCB, 0xCF, 0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xDD, 0xE0, 0xE8, 0xEC, 0xF2, 0xF9, 0xC0, 0xC8, 0xCC, 0xD2, 0xD9,
    0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0xC2, 0xCA, 0xCE, 0xD4, 0xDB, 0xE5, 0xC5, 0xF8, 0xD8, 0xE3, 0xF1, 0xF5, 0xC3, 0xD1, 0xD5, 0xE6, 0xC6, 0xE7, 0xC7, 0xFE, 0xF0, 0xDE, 0xD0, 0xA3, 0x153, 0x152, 0xA1, 0xBF};
constexpr char ALPHABET[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ \n0123456789.,!?_#'\"/\\-:()", FIRST[] = " 0123456789.,!?_#'\"/\\<-:()";

class Z : public Teller {
public:
    Z(std::string file, Stage& s) : out(s), m(std::move(file)) {
        size = uint32_t(m.size());
        m.append(16, char(0));                       // for looking a little past the end
        mem = reinterpret_cast<uint8_t*>(m.data());
        version = mem[0];
        still = word(0x0E);
        beginning = m.substr(0, still);
        packed = version <= 3 ? 1 : version <= 5 ? 2 : version == 8 ? 3 : 2;
        if (version == 7) { routines = uint32_t(word(0x28)) * 8; strings = uint32_t(word(0x2A)) * 8; }
        stack.resize(STACK + 64);
        luck = s.chance();
        begin();
    }
    static bool good(const std::string& f, std::string& why) {
        const uint8_t v = f.empty() ? 0 : uint8_t(f[0]);
        auto w = [&](size_t a) { return uint32_t(uint8_t(f[a])) << 8 | uint8_t(f[a + 1]); };
        if (v == 6) { why = "It's one of the four with pictures, which can't be played yet."; return false; }
        if (f.size() < 64 || v < 1 || v > 8 || w(0x0E) < 64 || w(0x0E) > f.size() || w(4) >= f.size() || w(8) >= f.size() || w(10) >= f.size() || w(12) + 480 > f.size() || (v != 7 && w(6) >= f.size())) { why = "It isn't one of Infocom's, or it's damaged."; return false; }
        return true;
    }

    bool over() const override { return ended; }
    const char* wrong() const override { return trouble; }
    void afresh() override { memcpy(mem, beginning.data(), still); begin(); }
    void tell() override;
    std::string keep() const override { return quetzal(asked, askedSp); }
    bool resume(const std::string& s) override { if (!unquetzal(s)) return false; ended = false; trouble = nullptr; return true; }

private:
    struct Frame { uint32_t pc; uint16_t base; uint8_t locals, args; int16_t to; };         // to: the variable for what it gives, -1 for none, or -2 for one of ours that interrupts

    Stage& out;
    std::string m, beginning;                        // the file; and the part of it that changes, as it was
    uint8_t* mem;
    uint32_t size, pc = 0, asked = 0, routines = 0, strings = 0;       // asked: where the instruction being done began
    uint16_t still;
    uint8_t version, packed;
    bool ended = false, stopped = false; const char* trouble = nullptr;
    std::vector<uint16_t> stack;
    size_t sp = 0, askedSp = 0;                      // askedSp: as it was before that instruction took anything from it
    std::vector<Frame> frames;
    std::vector<std::string> backs, undos;           // before each line that was typed; and what the game asked for itself
    uint32_t luck = 1;
    int predictable = 0, counted = 0;
    uint16_t given = 0;                              // what an interrupting routine gave

    int window = 0, style = 0, font = 1; bool shows = true, notes = false;
    struct Table { uint32_t at; uint16_t n; };
    std::vector<Table> tables;                       // that printing goes to instead

    void fail(const char* why) { if (!trouble) trouble = why; stopped = ended = true; }

    // ------------------------------------------------ memory

    uint8_t byte(uint32_t a) const { return a < size ? mem[a] : 0; }
    uint16_t word(uint32_t a) const { return a + 1 < size ? uint16_t(mem[a] << 8 | mem[a + 1]) : uint16_t(0); }
    void put(uint32_t a, uint8_t v) {
        if (a >= still) return;
        if (a == 0x11) { notes = v & 1; }
        mem[a] = v;
    }
    void put2(uint32_t a, uint16_t v) { put(a, uint8_t(v >> 8)); put(a + 1, uint8_t(v)); }

    Frame& top() { return frames.back(); }
    void push(uint16_t v) { if (sp >= STACK) { fail("It filled the stack."); return; } stack[sp++] = v; }
    uint16_t pop() { const Frame& f = top(); if (sp <= size_t(f.base + f.locals)) { fail("It took more from the stack than there was."); return 0; } return stack[--sp]; }
    uint16_t get(uint8_t n) { if (!n) return pop(); if (n < 16) return n <= top().locals ? stack[size_t(top().base + n - 1)] : uint16_t(0); return word(globals + uint32_t(n - 16) * 2); }
    void set(uint8_t n, uint16_t v) { if (!n) push(v); else if (n < 16) { if (n <= top().locals) stack[size_t(top().base + n - 1)] = v; } else put2(globals + uint32_t(n - 16) * 2, v); }
    // By way of a number, so that what's on the stack is looked at, and changed, where it is.
    uint16_t look(uint16_t n) { if (uint8_t(n)) return get(uint8_t(n)); const uint16_t v = pop(); if (!stopped) sp++; return v; }
    void change(uint16_t n, uint16_t v) { if (!uint8_t(n)) pop(); if (!stopped) set(uint8_t(n), v); }
    uint32_t globals = 0, objects = 0;

    uint8_t next() { return mem[pc++]; }
    void store(uint16_t v) { set(next(), v); }
    void branch(bool on) {
        const uint8_t a = next();
        int32_t to = a & 63;
        if (!(a & 64)) { to = (to << 8) | next(); if (to & 0x2000) to -= 0x4000; }
        if (on != bool(a & 128)) return;
        if (to == 0 || to == 1) finish(uint16_t(to)); else jump(to);
    }
    void jump(int32_t by) { pc = uint32_t(int32_t(pc) + by - 2); if (pc >= size) fail("It went somewhere that isn't in it."); }

    uint32_t routine(uint16_t a) const { return (uint32_t(a) << packed) + routines; }
    uint32_t string(uint16_t a) const { return (uint32_t(a) << packed) + strings; }

    void call(uint16_t to, const uint16_t* args, int n, int gives) {
        if (!to) { if (gives >= 0) set(uint8_t(gives), 0); else if (gives == -2) given = 0; return; }
        const uint32_t a = routine(to);
        if (a >= size || mem[a] > 15 || frames.size() >= DEEPEST) { fail(a >= size || mem[a] > 15 ? "It went somewhere that isn't in it." : "It went too deep."); return; }
        const uint8_t locals = mem[a];
        frames.push_back({pc, uint16_t(sp), locals, uint8_t(n), int16_t(gives)});
        pc = a + 1;
        for (int i = 0; i < locals; i++) {
            uint16_t v = 0;
            if (version < 5) { v = word(pc); pc += 2; }
            push(i < n ? args[i] : v);
        }
    }
    void finish(uint16_t v) {
        if (frames.size() < 2) { fail("It finished something that hadn't begun."); return; }
        const Frame f = top();
        sp = f.base; pc = f.pc;
        frames.pop_back();
        if (f.to >= 0) set(uint8_t(f.to), v); else if (f.to == -2) { given = v; interrupted = true; }
    }
    bool interrupted = false;
    // One of the game's own routines, in the middle of something else.
    uint16_t interrupt(uint16_t r) {
        const bool was = interrupted;
        const uint32_t from = asked; const size_t from_ = askedSp, spWas = sp;
        sp = askedSp;                                // what the instruction took may be wanted again
        interrupted = false; given = 0;
        call(r, nullptr, 0, -2);
        if (r) while (!stopped && !interrupted) step();
        interrupted = was; asked = from; askedSp = from_; if (!stopped) sp = spWas;
        return given;
    }

    // ------------------------------------------------ beginning

    void begin() {
        frames.clear(); frames.push_back({0, 0, 0, 0, -1}); sp = 0;
        ended = stopped = false; trouble = nullptr; tables.clear(); shows = true; window = style = 0;
        globals = word(0x0C); objects = word(0x0A);
        pc = word(6);
        about();
        undos.clear();
    }
    // What it's told about the Psion.
    void about() {
        uint8_t f = mem[1];
        if (version <= 3) f = uint8_t((f & 0x8F) | 0x60); else f = uint8_t((f & 0x40) | 0x9C);
        mem[1] = f;
        mem[0x10] &= version >= 5 ? 0xFE : 0xFF;     // no menus
        mem[0x11] &= 0x57;                           // no pictures, mouse or sounds
        notes = mem[0x11] & 1;
        mem[0x1E] = 1; mem[0x1F] = 'K';
        const int w = std::min(out.columns(), 255), h = std::min(out.rows(), 255);
        mem[0x32] = 1; mem[0x33] = 1;
        if (version < 4) return;
        mem[0x20] = uint8_t(h); mem[0x21] = uint8_t(w);
        if (version < 5) return;
        mem[0x22] = 0; mem[0x23] = uint8_t(w); mem[0x24] = 0; mem[0x25] = uint8_t(h); mem[0x26] = mem[0x27] = 1; mem[0x2C] = 9; mem[0x2D] = 2;
    }

    // ------------------------------------------------ words

    uint32_t wide(uint16_t c) const {
        if (c < 155 || c > 251) return c == 13 ? '\n' : c;
        const uint32_t more = version >= 5 ? word(0x36) : 0, t = more && word(more) >= 3 ? word(more + 6) : 0;
        if (t) return c - 155 < byte(t) ? word(t + 1 + uint32_t(c - 155) * 2) : '?';
        return c - 155 < 69 ? WIDE[c - 155] : '?';
    }
    uint8_t narrow(uint32_t c) const {
        if (c == '\n') return 13;
        if (c < 127) return uint8_t(c);
        for (uint16_t i = 155; i < 252; i++) if (wide(i) == c) return uint8_t(i);
        return '?';
    }
    void print(uint16_t c) {                         // by Infocom's numbers
        if (!c) return;
        if (!tables.empty()) { Table& t = tables.back(); put(t.at + 2 + t.n++, uint8_t(c == 10 ? 13 : c)); return; }
        printWide(wide(c));
    }
    void printWide(uint32_t c) {
        if (!tables.empty()) { print(narrow(c)); return; }
        if (c < 32 && c != '\n') return;
        if (shows) out.print(c);
        if (notes && window == 0) out.transcript(c);
    }
    void print(const char* s) { while (*s) print(uint16_t(uint8_t(*s++))); }
    void number(int n) { char b[12]; int k = 12; b[--k] = 0; unsigned v = unsigned(n < 0 ? -n : n); do b[--k] = char('0' + v % 10); while (v /= 10); if (n < 0) b[--k] = '-'; print(b + k); }

    uint8_t letter(int alphabet, int z) const {
        if (alphabet == 2 && z == 7 && version > 1) return 13;
        if (version >= 5) if (const uint32_t t = word(0x34)) return byte(t + uint32_t(alphabet * 26 + z - 6));
        if (version == 1 && alphabet == 2) return uint8_t(FIRST[z - 6]);
        return uint8_t(ALPHABET[alphabet * 26 + z - 6]);
    }
    // Returns where it ends. to: somewhere to put it, instead of printing it.
    uint32_t words(uint32_t a, std::string* to = nullptr, int deep = 0) {
        int alphabet = 0, lock = 0, abbreviation = 0, big = 0; uint16_t code = 0;
        auto say = [&](uint16_t c) { if (to) { if (c) *to += char(c); } else print(c); };
        for (;;) {
            if (a + 1 >= size) return a;
            const uint16_t w = word(a);
            a += 2;
            for (int s = 10; s >= 0; s -= 5) {
                const int z = w >> s & 31;
                if (abbreviation) {
                    const uint32_t t = word(0x18) + uint32_t(32 * (abbreviation - 1) + z) * 2;
                    abbreviation = 0;
                    if (deep < 3) words(uint32_t(word(t)) * 2, to, deep + 1);
                    alphabet = lock;
                } else if (big == 1) { code = uint16_t(z << 5); big = 2; }
                else if (big == 2) { say(code | uint16_t(z)); big = 0; }
                else if (z >= 6) { if (alphabet == 2 && z == 6) big = 1; else say(letter(alphabet, z)); alphabet = lock; }
                else if (!z) { say(' '); alphabet = lock; }
                else if (version <= 2) {
                    if (z == 1) { if (version == 1) { say(13); alphabet = lock; } else abbreviation = 1; }
                    else { alphabet = (lock + (z & 1 ? 2 : 1)) % 3; if (z >= 4) lock = alphabet; }
                }
                else if (z <= 3) abbreviation = z;
                else alphabet = z - 3;
            }
            if (w & 0x8000) return a;
        }
    }
    // As the dictionary has them: four bytes, or six.
    void encode(const std::string& s, uint8_t* o) const {
        const int most = version <= 3 ? 6 : 9;
        uint8_t z[16]; int n = 0;
        for (size_t i = 0; i < s.size() && n < most; i++) {
            const uint8_t c = uint8_t(s[i]);
            if (c == ' ') { z[n++] = 0; continue; }
            int alphabet = -1, at = 0;
            for (int b = 0; b < 3 && alphabet < 0; b++) for (int k = b == 2 ? (version == 1 ? 7 : 8) : 6; k < 32; k++) if (letter(b, k) == c) { alphabet = b; at = k; break; }
            if (alphabet > 0) z[n++] = uint8_t(version <= 2 ? alphabet + 1 : alphabet + 3);
            if (alphabet >= 0) { z[n++] = uint8_t(at); continue; }
            z[n++] = version <= 2 ? 3 : 5;
            if (n < 13) { z[n++] = 6; z[n++] = c >> 5; z[n++] = c & 31; }
        }
        while (n < most) z[n++] = 5;
        for (int i = 0; i < most / 3; i++) { uint16_t v = uint16_t(z[i * 3] << 10 | z[i * 3 + 1] << 5 | z[i * 3 + 2]); if (i == most / 3 - 1) v |= 0x8000; o[i * 2] = uint8_t(v >> 8); o[i * 2 + 1] = uint8_t(v); }
    }
    uint16_t find(const std::string& w, uint32_t dictionary) const {
        uint8_t e[6];
        encode(w, e);
        const uint32_t from = dictionary + 1 + byte(dictionary), each = byte(from);
        int n = int16_t(word(from + 1));
        const size_t l = version <= 3 ? 4 : 6;
        const uint32_t a = from + 3;
        if (n < 0) { for (n = -n; n--;) if (const uint32_t at = a + uint32_t(n) * each; at + l <= size && !memcmp(mem + at, e, l)) return uint16_t(at); return 0; }
        for (int low = 0, high = n - 1; low <= high;) {
            const int mid = (low + high) / 2;
            const uint32_t at = a + uint32_t(mid) * each;
            if (at + l > size) return 0;
            const int c = memcmp(e, mem + at, l);
            if (!c) return uint16_t(at);
            if (c < 0) high = mid - 1; else low = mid + 1;
        }
        return 0;
    }
    void split(uint32_t text, uint32_t parse, uint32_t dictionary, bool onlyKnown) {
        if (!dictionary) dictionary = word(8);
        const uint32_t from = text + (version >= 5 ? 2 : 1);
        uint32_t n = 0;
        if (version >= 5) n = byte(text + 1); else while (byte(from + n)) n++;
        const int most = byte(parse);
        int found = 0;
        auto ends = [&](uint8_t c) { for (uint32_t i = 0; i < byte(dictionary); i++) if (byte(dictionary + 1 + i) == c) return true; return false; };
        for (uint32_t i = 0; i < n && found < most;) {
            if (byte(from + i) == ' ') { i++; continue; }
            const uint32_t s = i;
            std::string w(1, char(byte(from + i++)));
            if (!ends(uint8_t(w[0]))) while (i < n && byte(from + i) != ' ' && !ends(byte(from + i))) w += char(byte(from + i++));
            const uint32_t at = parse + 2 + uint32_t(found++) * 4;
            const uint16_t d = find(w, dictionary);
            if (d || !onlyKnown) put2(at, d);
            put(at + 2, uint8_t(i - s)); put(at + 3, uint8_t(s + (version >= 5 ? 2 : 1)));
        }
        put(parse + 1, uint8_t(found));
    }

    // ------------------------------------------------ objects

    uint32_t object(uint16_t n) const { return version <= 3 ? objects + 62 + uint32_t(n - 1) * 9 : objects + 126 + uint32_t(n - 1) * 14; }
    enum Kin { PARENT, SIBLING, CHILD };
    uint16_t kin(uint16_t n, Kin k) const { if (!n) return 0; const uint32_t a = object(n); return version <= 3 ? byte(a + 4 + k) : word(a + 6 + uint32_t(k) * 2); }
    void kin(uint16_t n, Kin k, uint16_t v) { if (!n) return; const uint32_t a = object(n); if (version <= 3) put(a + 4 + k, uint8_t(v)); else put2(a + 6 + uint32_t(k) * 2, v); }
    void takeOut(uint16_t n) {
        const uint16_t p = kin(n, PARENT);
        if (!p) return;
        uint16_t c = kin(p, CHILD);
        if (c == n) kin(p, CHILD, kin(n, SIBLING));
        else for (int i = 0; c && i < 65536; i++) { const uint16_t s = kin(c, SIBLING); if (s == n) { kin(c, SIBLING, kin(n, SIBLING)); break; } c = s; }
        kin(n, PARENT, 0); kin(n, SIBLING, 0);
    }
    uint32_t propertiesOf(uint16_t n) const { return word(object(n) + (version <= 3 ? 7 : 12)); }
    uint32_t firstProperty(uint16_t n) const { const uint32_t a = propertiesOf(n); return a + 1 + byte(a) * 2u; }
    // Which it is, how long, and where what's in it starts. at: where its size is.
    int property(uint32_t at, int& length, uint32_t& data) const {
        const uint8_t s = byte(at);
        if (version <= 3) { length = (s >> 5) + 1; data = at + 1; return s & 31; }
        if (s & 0x80) { length = byte(at + 1) & 63; if (!length) length = 64; data = at + 2; }
        else { length = s & 0x40 ? 2 : 1; data = at + 1; }
        return s & 63;
    }
    uint32_t property(uint16_t object_, int which, int& length) const {
        if (!object_) return 0;
        uint32_t a = firstProperty(object_), data;
        for (int i = 0, n; i < 64 && (n = property(a, length, data)) >= which && n; i++) { if (n == which) return data; a = data + uint32_t(length); }
        return 0;
    }

    // ------------------------------------------------ keeping it

    static void put4(std::string& s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += char(v >> i); }
    static uint32_t get4(const std::string& s, size_t a) { return uint32_t(uint8_t(s[a])) << 24 | uint32_t(uint8_t(s[a + 1])) << 16 | uint32_t(uint8_t(s[a + 2])) << 8 | uint8_t(s[a + 3]); }
    std::string quetzal(uint32_t at) const { return quetzal(at, sp); }
    std::string quetzal(uint32_t at, size_t sp) const {
        std::string s = "FORM";
        put4(s, 0); s += "IFZSIFhd"; put4(s, 13);
        s.append(m, 2, 2); s.append(m, 0x12, 6); s.append(m, 0x1C, 2);
        s += char(at >> 16); s += char(at >> 8); s += char(at); s += char(0);
        s += "CMem";
        const size_t c = s.size();
        put4(s, 0);
        for (size_t i = 0, same = 0; i < still; i++) {
            const uint8_t d = mem[i] ^ uint8_t(beginning[i]);
            if (!d) { same++; continue; }
            while (same) { const size_t n = std::min<size_t>(same, 256); s += char(0); s += char(n - 1); same -= n; }
            s += char(d);
        }
        auto length = [&](size_t a) { const uint32_t n = uint32_t(s.size() - a - 4); for (int i = 0; i < 4; i++) s[a + size_t(i)] = char(n >> (24 - i * 8)); if (n & 1) s += char(0); };
        length(c);
        s += "Stks";
        const size_t k = s.size();
        put4(s, 0);
        for (size_t i = 0; i < frames.size(); i++) {
            const Frame& f = frames[i];
            const size_t e = (i + 1 < frames.size() ? frames[i + 1].base : sp) - f.base - f.locals;
            s += char(f.pc >> 16); s += char(f.pc >> 8); s += char(f.pc);
            s += char(f.locals | (f.to < 0 && i ? 16 : 0)); s += char(f.to < 0 ? 0 : f.to); s += char((1 << f.args) - 1);
            s += char(e >> 8); s += char(e);
            for (size_t j = 0; j < f.locals + e; j++) { s += char(stack[f.base + j] >> 8); s += char(stack[f.base + j]); }
        }
        length(k);
        const uint32_t n = uint32_t(s.size() - 8);
        for (int i = 0; i < 4; i++) s[4 + size_t(i)] = char(n >> (24 - i * 8));
        return s;
    }
    // Nothing's changed unless it's all there, and it's for this game.
    bool unquetzal(const std::string& s) {
        if (s.size() < 12 || s.compare(0, 4, "FORM") || s.compare(8, 4, "IFZS")) return false;
        std::string made; std::vector<uint16_t> st; std::vector<Frame> fr;
        uint32_t at = 0; bool head = false, whole = false;
        for (size_t i = 12; i + 8 <= s.size();) {
            const uint32_t n = get4(s, i + 4);
            const size_t a = i + 8, e = a + n;
            if (n > s.size() || e > s.size()) return false;
            if (!s.compare(i, 4, "IFhd") && n >= 13) {
                if (s.compare(a, 2, beginning, 2, 2) || s.compare(a + 2, 6, beginning, 0x12, 6) || s.compare(a + 8, 2, beginning, 0x1C, 2)) return false;
                at = get4(s, a + 10) >> 8; head = true;
            } else if (!s.compare(i, 4, "CMem") && !whole) {
                made = beginning;
                size_t o = 0;
                for (size_t k = a; k < e; k++) { if (s[k]) { if (o >= made.size()) return false; made[o] = char(made[o] ^ s[k]); o++; } else { if (++k >= e) return false; o += size_t(uint8_t(s[k])) + 1; } }
                if (o > made.size()) return false;
                whole = true;
            } else if (!s.compare(i, 4, "UMem") && n == still) { made = s.substr(a, n); whole = true; }
            else if (!s.compare(i, 4, "Stks")) for (size_t k = a; k < e;) {
                if (k + 8 > e || fr.size() >= DEEPEST) return false;
                const uint8_t f = uint8_t(s[k + 3]), args = uint8_t(s[k + 5]);
                const size_t locals = f & 15, more = size_t(uint8_t(s[k + 6]) << 8 | uint8_t(s[k + 7]));
                if (k + 8 + (locals + more) * 2 > e || st.size() + locals + more > STACK) return false;
                int c = 0; while (c < 7 && args >> c & 1) c++;
                fr.push_back({get4(s, k) >> 8, uint16_t(st.size()), uint8_t(locals), uint8_t(c), int16_t(f & 16 || fr.empty() ? -1 : uint8_t(s[k + 4]))});
                if (fr.back().pc >= size) return false;
                k += 8;
                for (size_t j = 0; j < locals + more; j++, k += 2) st.push_back(uint16_t(uint8_t(s[k]) << 8 | uint8_t(s[k + 1])));
            }
            i = e + (n & 1);
        }
        if (!head || !whole || fr.empty() || at >= size) return false;
        const uint8_t was = mem[0x11] & 3;           // whether there's a transcript isn't the saved game's business
        memcpy(mem, made.data(), still);
        mem[0x11] = uint8_t((mem[0x11] & ~3) | was);
        std::copy(st.begin(), st.end(), stack.begin()); sp = st.size();
        frames = std::move(fr);
        pc = at;
        about();
        mem[0x11] = uint8_t((mem[0x11] & ~3) | was); notes = was & 1;
        tables.clear(); shows = true;
        return true;
    }

    // ------------------------------------------------ asking

    void statusLine() {
        if (version > 3) return;
        std::string place;
        const uint16_t o = word(globals);
        std::string name;
        if (o && objects + 62 + o * 9u < size) words(propertiesOf(o) + 1, &name);
        for (char c : name) wideTo(place, wide(uint8_t(c)));
        const int a = int16_t(word(globals + 2)), b = int16_t(word(globals + 4));
        std::string rest;
        if (version == 3 && mem[1] & 2) rest = std::to_string((a + 11) % 12 + 1) + (b < 10 ? ":0" : ":") + std::to_string(b) + (a < 12 ? " am" : " pm");
        else rest = "Score: " + std::to_string(a) + "  Moves: " + std::to_string(b);
        out.status(place, rest);
    }
    static void wideTo(std::string& s, uint32_t c) { if (c < 128) s += char(c); else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); } else { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); } }
    static uint32_t wideFrom(const std::string& s, size_t& i) { const uint8_t c = uint8_t(s[i++]); if (c < 0xC0 || i >= s.size()) return c; if (c < 0xE0) return uint32_t(c & 31) << 6 | (uint8_t(s[i++]) & 63); const uint32_t v = uint32_t(c & 15) << 12 | uint32_t(uint8_t(s[i]) & 63) << 6; i++; return i < s.size() ? v | (uint8_t(s[i++]) & 63) : v; }

    void read(const uint16_t* a, int n) {
        statusLine();
        const uint32_t text = a[0], parse = n > 1 ? a[1] : 0;
        const size_t most = std::min<size_t>(byte(text), 250) - (version < 5 && byte(text) ? 1 : 0);
        std::string s, ends;
        if (version >= 5) {
            for (uint32_t i = 0; i < byte(text + 1) && i < most; i++) wideTo(s, wide(byte(text + 2 + i)));
            if (const uint32_t t = word(0x2E)) for (uint32_t i = 0; i < 128 && byte(t + i); i++) { const uint8_t c = byte(t + i); if (c == 255) { for (int k = 129; k < 155; k++) ends += char(k); break; } if (c > 128 && c < 155) ends += char(c); }
        }
        const int tenths = version >= 4 && n > 3 && a[3] ? a[2] : 0;
        backs.push_back(quetzal(asked, askedSp));
        if (backs.size() > BACKS) backs.erase(backs.begin());
        int k;
        while ((k = out.line(s, most, tenths, ends)) == TIME_UP) { if (interrupt(a[3]) || stopped) { if (!stopped) s.clear(); k = 0; break; } }
        if (stopped) return;
        if (k == LEFT) { backs.pop_back(); pc = asked; sp = askedSp; stopped = true; return; }
        if (k == TOOK_BACK) {
            backs.pop_back();
            if (!backs.empty() && unquetzal(backs.back())) backs.pop_back(); else { pc = asked; sp = askedSp; }
            return;                                  // and it asks again
        }
        uint32_t o = text + (version >= 5 ? 2 : 1), i = 0;
        for (size_t j = 0; j < s.size() && i < most; i++) {
            uint32_t c = wideFrom(s, j);
            if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c < 0xDF && c != 0xD7)) c += 32;
            if (c == '\t') c = ' ';
            put(o + i, narrow(c));
        }
        if (version >= 5) put(text + 1, uint8_t(i)); else put(o + i, 0);
        if (notes) { size_t j = 0; while (j < s.size()) out.transcript(wideFrom(s, j)); out.transcript('\n'); }
        if (parse) split(text, parse, 0, false);
        if (version >= 5) store(uint16_t(k));
    }

    // ------------------------------------------------ sums

    uint16_t random(int n) {
        if (n <= 0) { predictable = n < 0 ? (n > -1000 ? -n : 0) : 0; counted = 0; luck = n ? uint32_t(-n) : out.chance(); return 0; }
        if (predictable) { counted = counted >= predictable ? 1 : counted + 1; return uint16_t((counted - 1) % n + 1); }
        luck = 0x015A4E35u * luck + 1;
        return uint16_t((luck >> 16 & 0x7FFF) % uint32_t(n) + 1);
    }
    void divide(uint16_t a, uint16_t b, bool rest) { const int x = int16_t(a), y = int16_t(b); if (!y) { fail("It divided by nothing."); return; } store(uint16_t(rest ? x % y : x / y)); }

    void step();
    void two(int op, const uint16_t* a, int n);
    void one(int op, uint16_t a);
    void none(int op);
    void many(int op, uint16_t* a, int n);
    void more(int op, const uint16_t* a, int n);
};

void Z::tell() {
    stopped = ended;
    while (!stopped) {
        for (int i = 0; i < 2000 && !stopped; i++) step();
        if (!stopped && out.leaving()) stopped = true;
    }
}

void Z::step() {
    if (pc >= size) { fail("It ran off the end."); return; }
    asked = pc; askedSp = sp;
    const uint8_t op = next();
    uint16_t a[8]; int n = 0;
    if (op < 0x80) {                                 // two, each a small number or a variable
        const uint8_t x = next(); a[0] = op & 0x40 ? get(x) : x;
        const uint8_t y = next(); a[1] = op & 0x20 ? get(y) : y;
        two(op & 31, a, 2);
        return;
    }
    if (op < 0xB0) {
        switch (op >> 4 & 3) { case 0: a[0] = word(pc); pc += 2; break; case 1: a[0] = next(); break; default: a[0] = get(next()); }
        one(op & 15, a[0]);
        return;
    }
    if (op < 0xC0 && !(op == 0xBE && version >= 5)) { none(op & 15); return; }
    const uint8_t extra = op == 0xBE ? next() : 0;
    uint16_t kinds = uint16_t(next() << 8 | 0xFF);
    if (op == 0xEC || op == 0xFA) kinds = uint16_t((kinds & 0xFF00) | next());
    for (int s = 14; s >= 0; s -= 2) {
        const int k = kinds >> s & 3;
        if (k == 3) break;
        if (!k) { a[n++] = word(pc); pc += 2; } else { const uint8_t x = next(); a[n++] = k == 1 ? x : get(x); }
    }
    for (int i = n; i < 8; i++) a[i] = 0;
    if (op == 0xBE) more(extra, a, n); else if (op < 0xE0) two(op & 31, a, n); else many(op & 31, a, n);
}

void Z::two(int op, const uint16_t* a, int n) {
    const uint16_t x = a[0], y = a[1];
    int length;
    switch (op) {
        case 1: { bool same = false; for (int i = 1; i < n; i++) same |= a[i] == x; branch(same); return; }
        case 2: branch(int16_t(x) < int16_t(y)); return;
        case 3: branch(int16_t(x) > int16_t(y)); return;
        case 4: { const uint16_t v = uint16_t(look(x) - 1); change(x, v); branch(int16_t(v) < int16_t(y)); return; }
        case 5: { const uint16_t v = uint16_t(look(x) + 1); change(x, v); branch(int16_t(v) > int16_t(y)); return; }
        case 6: branch(kin(x, PARENT) == y); return;
        case 7: branch((x & y) == y); return;
        case 8: store(x | y); return;
        case 9: store(x & y); return;
        case 10: branch(x && y < 48 && byte(object(x) + y / 8u) >> (7 - y % 8) & 1); return;
        case 11: if (x && y < 48) { const uint32_t o = object(x) + y / 8u; put(o, uint8_t(byte(o) | 0x80 >> y % 8)); } return;
        case 12: if (x && y < 48) { const uint32_t o = object(x) + y / 8u; put(o, uint8_t(byte(o) & ~(0x80 >> y % 8))); } return;
        case 13: change(x, y); return;
        case 14: if (x && y) { takeOut(x); kin(x, PARENT, y); kin(x, SIBLING, kin(y, CHILD)); kin(y, CHILD, x); } return;
        case 15: store(word(uint16_t(x + y * 2))); return;
        case 16: store(byte(uint16_t(x + y))); return;
        case 17: { const uint32_t p = property(x, y, length); store(p ? (length == 1 ? byte(p) : word(p)) : word(objects + uint32_t(y - 1) * 2)); return; }
        case 18: store(uint16_t(property(x, y, length))); return;
        case 19: {
            if (!x) { store(0); return; }
            uint32_t data = firstProperty(x);
            if (y) { data = property(x, y, length); if (!data) { fail("It asked for what comes after a property that there isn't."); return; } data += uint32_t(length); }
            uint32_t skip; int l;
            store(uint16_t(property(data, l, skip)));
            return;
        }
        case 20: store(uint16_t(x + y)); return;
        case 21: store(uint16_t(x - y)); return;
        case 22: store(uint16_t(int16_t(x) * int16_t(y))); return;
        case 23: divide(x, y, false); return;
        case 24: divide(x, y, true); return;
        case 25: { const int to = next(); call(x, a + 1, 1, to); return; }
        case 26: call(x, a + 1, 1, -1); return;
        case 27: return;                             // colours
        case 28: if (y < 1 || y > frames.size()) { fail("It threw something too far."); return; } frames.resize(y); finish(x); return;
        default: fail("There's no such instruction."); return;
    }
}

void Z::one(int op, uint16_t a) {
    switch (op) {
        case 0: branch(!a); return;
        case 1: { const uint16_t v = kin(a, SIBLING); store(v); branch(v); return; }
        case 2: { const uint16_t v = kin(a, CHILD); store(v); branch(v); return; }
        case 3: store(kin(a, PARENT)); return;
        case 4: { if (!a) { store(0); return; } const uint8_t s = byte(a - 1u); store(uint16_t(version <= 3 ? (s >> 5) + 1 : s & 0x80 ? (s & 63 ? s & 63 : 64) : s & 0x40 ? 2 : 1)); return; }
        case 5: change(a, uint16_t(look(a) + 1)); return;
        case 6: change(a, uint16_t(look(a) - 1)); return;
        case 7: words(a); return;
        case 8: { const int to = next(); call(a, nullptr, 0, to); return; }
        case 9: takeOut(a); return;
        case 10: if (a && byte(propertiesOf(a))) words(propertiesOf(a) + 1); return;
        case 11: finish(a); return;
        case 12: jump(int16_t(a)); return;
        case 13: words(string(a)); return;
        case 14: store(look(a)); return;
        default: if (version <= 4) store(uint16_t(~a)); else call(a, nullptr, 0, -1); return;
    }
}

void Z::none(int op) {
    switch (op) {
        case 0: finish(1); return;
        case 1: finish(0); return;
        case 2: pc = words(pc); return;
        case 3: pc = words(pc); print(13); finish(1); return;
        case 4: return;
        case 5: if (version > 4) { fail("There's no such instruction."); return; } { const bool good = out.save(quetzal(pc)); if (version <= 3) branch(good); else store(good); } return;
        case 6: {
            if (version > 4) { fail("There's no such instruction."); return; }
            std::string s;
            const uint8_t was = version;
            const bool good = out.restore(s) && unquetzal(s);
            if (was <= 3) branch(good); else store(good ? 2 : 0);
            return;
        }
        case 7: afresh(); out.clear(-1); return;
        case 8: finish(pop()); return;
        case 9: if (version >= 5) store(uint16_t(frames.size())); else pop(); return;
        case 10: stopped = ended = true; return;
        case 11: print(13); return;
        case 12: statusLine(); return;
        case 13: {
            const uint32_t n = std::min<uint32_t>(uint32_t(word(0x1A)) * (version <= 3 ? 2 : version <= 5 ? 4 : 8), size);
            uint16_t sum = 0;
            for (uint32_t i = 0x40; i < n; i++) sum = uint16_t(sum + (i < still ? uint8_t(beginning[i]) : mem[i]));
            branch(sum == word(0x1C));
            return;
        }
        case 15: branch(true); return;
        default: fail("There's no such instruction."); return;
    }
}

void Z::many(int op, uint16_t* a, int n) {
    switch (op) {
        case 0: case 12: { const int to = next(); call(a[0], a + 1, std::max(0, n - 1), to); return; }
        case 1: put2(uint16_t(a[0] + a[1] * 2), a[2]); return;
        case 2: put(uint16_t(a[0] + a[1]), uint8_t(a[2])); return;
        case 3: { int length; if (const uint32_t p = property(a[0], a[1], length)) { if (length == 1) put(p, uint8_t(a[2])); else put2(p, a[2]); } return; }
        case 4: read(a, n); return;
        case 5: print(a[0]); return;
        case 6: number(int16_t(a[0])); return;
        case 7: store(random(int16_t(a[0]))); return;
        case 8: push(a[0]); return;
        case 9: { const uint16_t v = pop(); if (!stopped) change(a[0], v); return; }
        case 10: out.split(a[0]); return;
        case 11: window = a[0] ? 1 : 0; out.window(window); return;
        case 13: { const int w = int16_t(a[0]); out.clear(w); if (w == -1) { window = 0; out.window(0); } return; }
        case 14: if (a[0] == 1) out.clearLine(); return;
        case 15: if (window) out.cursor(int16_t(a[0]), int16_t(a[1])); return;
        case 16: { int r, c; out.where(r, c); put2(a[0], uint16_t(r)); put2(a[0] + 2u, uint16_t(c)); return; }
        case 17: style = a[0] ? style | a[0] : 0; out.style(style & 15); return;
        case 18: return;
        case 19:
            switch (int16_t(a[0])) {
                case 1: shows = true; break;
                case -1: shows = false; break;
                case 2: put(0x11, byte(0x11) | 1); break;
                case -2: put(0x11, byte(0x11) & 0xFE); break;
                case 3: if (tables.size() < 16) tables.push_back({a[1], 0}); break;
                case -3: if (!tables.empty()) { put2(tables.back().at, tables.back().n); tables.pop_back(); } break;
            }
            return;
        case 20: return;
        case 21: if (!n || a[0] < 3) out.beep(n ? a[0] : 1); return;
        case 22: {
            const int tenths = n > 2 && a[2] ? a[1] : 0;
            int k;
            while ((k = out.key(tenths)) == TIME_UP) { if (interrupt(a[2]) || stopped) { k = 0; break; } }
            if (stopped) return;
            if (k == LEFT) { pc = asked; sp = askedSp; stopped = true; return; }
            store(k < 0 ? 0 : k >= 0xA0 ? narrow(uint32_t(k)) : uint16_t(k));
            return;
        }
        case 23: {
            const uint16_t f = n > 3 ? a[3] : 0x82;
            const uint32_t each = f & 127;
            uint16_t at = 0;
            if (each) for (uint32_t i = 0; i < a[2] && !at; i++) { const uint32_t p = a[1] + i * each; if ((f & 128 ? word(p) : byte(p)) == a[0]) at = uint16_t(p); }
            store(at); branch(at);
            return;
        }
        case 24: store(uint16_t(~a[0])); return;
        case 25: case 26: call(a[0], a + 1, std::max(0, n - 1), -1); return;
        case 27: split(a[0], a[1], n > 2 ? a[2] : 0, n > 3 && a[3]); return;
        case 28: { std::string s; for (uint32_t i = 0; i < a[1]; i++) s += char(byte(uint32_t(a[0]) + a[2] + i)); uint8_t e[6] = {}; encode(s, e); for (uint32_t i = 0; i < 6; i++) put(a[3] + i, e[i]); return; }
        case 29: {
            const int l = int16_t(a[2]); const uint32_t c = uint32_t(l < 0 ? -l : l);
            if (!a[1]) for (uint32_t i = 0; i < c; i++) put(a[0] + i, 0);
            else if (l < 0 || a[0] > a[1]) for (uint32_t i = 0; i < c; i++) put(a[1] + i, byte(a[0] + i));
            else for (uint32_t i = c; i--;) put(a[1] + i, byte(a[0] + i));
            return;
        }
        case 30: {
            int r = 1, c = 1;
            if (window) out.where(r, c);
            const int tall = n > 2 ? a[2] : 1;
            uint32_t p = a[0];
            for (int j = 0; j < tall && j < 256; j++, p += a[3]) { if (j) { if (window) out.cursor(r + j, c); else print(13); } for (int i = 0; i < a[1]; i++) print(byte(p++)); }
            return;
        }
        case 31: branch(a[0] <= top().args); return;
    }
}

void Z::more(int op, const uint16_t* a, int n) {
    switch (op) {
        case 0: if (n) { store(0); return; } store(out.save(quetzal(pc))); return;          // (a piece of memory on its own can't be)
        case 1: { std::string s; if (n) { store(0); return; } store(out.restore(s) && unquetzal(s) ? 2 : 0); return; }
        case 2: { const int s = int16_t(a[1]); store(uint16_t(s <= -16 || s >= 16 ? 0 : s < 0 ? a[0] >> -s : a[0] << s)); return; }
        case 3: { const int s = std::clamp<int>(int16_t(a[1]), -15, 15); store(uint16_t(s < 0 ? int16_t(a[0]) >> -s : a[0] << s)); return; }
        case 4: {                                    // ordinary letters, or ones that are all as wide
            static_assert(EVEN == 8);
            const int was = font;
            if (a[0] == 1 || a[0] == 4) { font = a[0]; out.style((style & 7) | (font == 4 || style & 8 ? 8 : 0)); }
            store(uint16_t(!a[0] || a[0] == 1 || a[0] == 4 ? was : 0));
            return;
        }
        case 9: undos.push_back(quetzal(pc)); if (undos.size() > 10) undos.erase(undos.begin()); store(1); return;
        case 10: { if (undos.empty()) { store(0); return; } const std::string s = std::move(undos.back()); undos.pop_back(); store(unquetzal(s) ? 2 : 0); return; }
        case 11: printWide(a[0]); return;
        case 12: store(a[0] < 32 || a[0] == 127 ? 0 : a[0] < 0x250 || (a[0] >= 0x2010 && a[0] < 0x2040) || a[0] == 0x20AC ? 3 : 0); return;
        case 13: return;
        default: fail("There's no such instruction."); return;
    }
}
}

std::unique_ptr<Teller> openZ(std::string file, Stage& s, std::string& why) {
    if (!Z::good(file, why)) return nullptr;
    return std::make_unique<Z>(std::move(file), s);
}
}
