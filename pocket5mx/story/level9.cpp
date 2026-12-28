// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Level 9's adventures, versions 2, 3 and 4 of their A-code. 3 and 4, which are the same but for those, are from Level 9's own interpreter, copyright 1986-1988 Level 9 Computing (Apache License
// 2.0), and 2, with how to find a game inside something else, from the Level 9 interpreter by Glen Summers and others (GPL v2 or later).
#include "level9art.h"
#include "story.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace story {
namespace {
constexpr uint32_t LISTS = 0x800, DEEPEST = 1024, SLOTS = 9, BACKS = 24;
constexpr int NONSPECIFIC = 31;

class Level9 : public Teller {
public:
    explicit Level9(Stage& s) : out(s) {}

    bool load(std::string f, bool anywhere = true) {
        all = std::move(f);
        bytes = reinterpret_cast<uint8_t*>(all.data());
        const uint32_t n = uint32_t(all.size());
        if (n < 1000) return false;
        std::vector<uint8_t> sum(n + 1);
        for (uint32_t i = 0; i < n; i++) sum[i + 1] = uint8_t(sum[i] + bytes[i]);
        auto w = [&](uint32_t a) { return uint32_t(bytes[a] | bytes[a + 1] << 8); };
        // The pointers in it have to go somewhere, the ninth list has to be one that can change, and what it runs has to be in the file.
        auto pointers = [&](uint32_t base, uint32_t at) {
            for (int j = 0; j < 12; j++) { const uint32_t p = w(base + at + uint32_t(j) * 2); if (j != 11 && p >= 0x8000 && p < 0x9000) { if (p >= 0x8000 + LISTS) return false; } else if (base + p > n) return false; }
            const uint32_t nine = w(base + at + 20);
            return nine >= 0x8000 && nine < 0x8000 + LISTS - 64;
        };
        uint32_t best = 0;
        for (uint32_t i = 0; i + 64 < (anywhere ? n : 65); i++) {
            const uint32_t size = w(i) + 1;
            if (size <= 0x1800 || size <= best || i + size > n || sum[i + size] != sum[i]) continue;
            const uint32_t md = w(i + 2), ml = w(i + 4), dd = w(i + 10), dl = w(i + 12);
            if (!md || !ml || !dd || !dl || i + md + ml > n || i + dd + dl * 4 > n || !pointers(i, 18)) continue;
            best = size; start = i; version = 3;
        }
        if (!best) for (uint32_t i = 0; i + 64 < (anywhere ? n : 65); i++) {
            const uint32_t size = w(i + 28) + 1;
            if (size <= 0x1800 || size <= best || i + size > n || uint8_t(sum[i + size] - sum[i + 32]) != bytes[i + 30] || !pointers(i, 4) || i + w(i) >= n || i + w(i + 2) >= n) continue;
            best = size; start = i; version = 2;
        }
        if (!best) return false;
        end = n;
        const uint32_t at = start + (version == 2 ? 4 : 18);
        for (uint32_t j = 0; j < 12; j++) { const uint32_t p = w(at + j * 2); tables[j] = j != 11 && p >= 0x8000 && p < 0x9000 ? LIST | (p - 0x8000) : start + p; }
        code = tables[11];
        if (version == 2) {
            words1 = start + w(start); words2 = start + w(start + 2);
            old = !sensible(false);
            if (old && !sensible(true)) return false;
        } else {
            messages = start + w(start + 2); messagesEnd = messages + w(start + 4);
            dictionary = start + w(start + 6); dictionaryEnd = dictionary + 5 + w(start + 8);
            index = start + w(start + 10); segments = w(start + 12); common = start + w(start + 14);
        }
        return true;
    }
    bool wholesome() { return code + 64 < end; }

    bool over() const override { return ended; }
    const char* wrong() const override { return trouble; }
    bool typed() const override { return false; }
    void afresh() override {
        if (part != first) { std::string f; if (out.part(first, f)) { load(std::move(f)); part = first; } }
        memset(vars, 0, sizeof vars); memset(lists, 0, sizeof lists); depth = 0; pc = code; seed = uint16_t(out.chance());
        ended = stopped = false; trouble = nullptr; typed_.clear(); typedAt = 0; asking = false; last = lastShown = '.'; spaced = 0; looks = 0;
        found = object = searchDepth = firstHigh = 0; stackAt = 0; memset(scratch, 0, sizeof scratch); backs.clear();
        slots.assign(SLOTS, ""); show(0);
    }
    void begin(int n) { first = part = n; afresh(); }

    void tell() override {
        stopped = ended;
        while (!stopped) {
            for (int i = 0; i < 3000 && !stopped; i++) step();
            if (!stopped && out.leaving()) { asked = pc; stopped = true; }
        }
    }

    std::string keep() const override {
        std::string s = "KPLA";
        auto two = [&](uint32_t v) { s += char(v); s += char(v >> 8); };
        s += char(version); s += char(part);
        two(uint32_t(asked - code)); two(depth); two(seed); s += char(last); s += char(lastShown); s += char(spaced);
        two(found); two(object); two(searchDepth); two(firstHigh); two(stackAt); two(shown); two(uint32_t(all.size())); s.append(reinterpret_cast<const char*>(scratch), 32);
        for (uint16_t v : vars) two(v);
        s.append(reinterpret_cast<const char*>(lists), LISTS);
        for (uint32_t i = 0; i < depth; i++) two(calls[i]);
        for (uint32_t i = 0; i < stackAt; i++) two(search[i]);
        return s;
    }
    bool resume(const std::string& s) override {
        if (s.size() < 6 + 23 + 32 + 512 + LISTS || s.compare(0, 4, "KPLA")) return false;
        const int was = uint8_t(s[5]);
        if (was != part) {
            std::string f, mine = all; const int minePart = part;
            if (!out.part(was, f) || !load(std::move(f))) { load(std::move(mine)); part = minePart; return false; }
            part = was;
        }
        if (s[4] != char(version)) return false;
        return take(s, true);
    }

private:
    static constexpr uint32_t LIST = 0x40000000;     // a table that's among the lists, and not in the file
    Stage& out;
    std::string all;
    uint8_t* bytes = nullptr;
    uint32_t start = 0, end = 0, tables[12] = {}, code = 0, pc = 0, asked = 0;
    uint32_t messages = 0, messagesEnd = 0, dictionary = 0, dictionaryEnd = 0, index = 0, segments = 0, common = 0, words1 = 0, words2 = 0;
    int version = 3, first = 1, part = 1;
    bool old = false;                                // version 2 with version 1's messages
    uint16_t vars[256] = {}; uint8_t lists[LISTS] = {};
    uint16_t calls[DEEPEST] = {}; uint32_t depth = 0;
    uint16_t seed = 1;
    bool ended = false, stopped = false; const char* trouble = nullptr;
    std::vector<std::string> backs, slots;           // before each line; and where the game keeps places itself

    void fail(const char* why) { if (!trouble) trouble = why; ended = stopped = true; }
    uint8_t byte(uint32_t a) const { return a < end ? bytes[a] : 0; }
    uint32_t word(uint32_t a) const { return byte(a) | uint32_t(byte(a + 1)) << 8; }
    uint8_t get(uint32_t table, uint32_t i) const { if (table & LIST) { i += table & ~LIST; return i < LISTS ? lists[i] : 0; } return byte(table + i); }
    void put(uint32_t table, uint32_t i, uint8_t v) { if (table & LIST) { i += table & ~LIST; if (i < LISTS) lists[i] = v; } else if (table + i < end && table + i >= start) bytes[table + i] = v; }

    uint8_t next() { if (pc >= end) { fail("It ran off the end."); return 0; } return bytes[pc++]; }
    uint32_t next2() { const uint32_t v = next(); return v | uint32_t(next()) << 8; }
    uint16_t& var() { return vars[next()]; }
    uint16_t constant(uint8_t op) { return uint16_t(op & 0x40 ? next() : next2()); }
    uint32_t address(uint8_t op) { if (op & 0x20) { const int8_t by = int8_t(next()); return pc + uint32_t(int32_t(by)) - 1; } return code + next2(); }

    bool take(const std::string& s, bool everything) {
        size_t a = 6;
        auto two = [&] { const uint32_t v = uint32_t(uint8_t(s[a]) | uint8_t(s[a + 1]) << 8); a += 2; return v; };
        const uint32_t at = two(), deep = two(), sd = two();
        const uint8_t l = uint8_t(s[a++]), ls = uint8_t(s[a++]), sp = uint8_t(s[a++]);
        const uint32_t f = two(), o = two(), d = two(), h = two(), st = two(), pic = two();
        if (two() != (all.size() & 0xFFFF) || s.size() != 6 + 23 + 32 + 512 + LISTS + (size_t(deep) + st) * 2 || deep >= DEEPEST || st > 126 || code + at >= end) return false;
        const size_t tail = a;
        a += 32;
        for (uint16_t& v : vars) v = uint16_t(two());
        memcpy(lists, s.data() + a, LISTS); a += LISTS;
        if (!everything) return true;
        for (uint32_t i = 0; i < deep; i++) calls[i] = uint16_t(two());
        for (uint32_t i = 0; i < st; i++) search[i] = uint16_t(two());
        memcpy(scratch, s.data() + tail, 32);
        pc = code + at; depth = deep; seed = uint16_t(sd); last = l; lastShown = ls; spaced = sp; found = uint16_t(f); object = uint16_t(o); searchDepth = uint16_t(d); firstHigh = uint16_t(h); stackAt = st;
        typed_.clear(); typedAt = 0; asking = false; ended = stopped = false; trouble = nullptr;
        show(pic);
        return true;
    }

    // ------------------------------------------------ what it says

    uint8_t last = '.', lastShown = '.', spaced = 0; // spaced: whether a word was last, and wants a space after it
    bool upper = false; int kind = 0, looks = 0;
    void print(uint8_t c) {
        looks = 0;
        if (c & 0x80) last = c &= 0x7F;
        else if (c != ' ' && c != 13 && c != 126 && (c <= '!' || c > (version == 2 ? '-' : ')'))) {
            if ((last == '!' || last == '?' || last == '.') && c >= 'a' && c <= 'z') c -= 32;
            last = c;
        }
        if (c == 13) { if (lastShown != 13) out.print('\n'); } else if (c >= 32) out.print(c);
        lastShown = c;
    }
    void print(const char* s) { while (*s) print(uint8_t(*s++)); }
    void number(uint32_t n) { print(std::to_string(n).c_str()); }
    void cased(uint8_t c) {
        if (!(c & 0x80) && c >= 'a' && c <= 'z' && (upper || kind >= 6)) c -= 32;
        if (!(c & 0x80) && kind >= 6) upper = false;
        print(c);
    }

    // The dictionary's in fives of bits.
    uint32_t packed = 0; int bit = 0;
    void unpackFrom(uint32_t a) { packed = a; bit = 0; }
    uint8_t five() { const uint32_t v = uint32_t(byte(packed)) << 8 | byte(packed + 1); const uint8_t c = v >> (11 - bit) & 31; bit += 5; if (bit > 7) { bit -= 8; packed++; } return c; }
    uint8_t letter(uint8_t c) {
        if (c < 0x1A) return uint8_t('a' + c);
        const uint8_t a = five();
        if (a == 0x10) { upper = true; return packed < end ? letter(five()) : uint8_t('?'); }
        return uint8_t(0x80 | ((a << 5) & 0xE0) | five());
    }
    char three[40];                                  // the word being unpacked: each begins with some of the one before

    uint32_t length(uint32_t& a) const { uint32_t n = 0; for (;;) { const uint32_t c = ((byte(a++) & 63) - 1) & 63; n += c; if (c != 63 || a >= end) return n; } }

    void wordAt(uint32_t ref) {
        upper = false;
        kind = ref >> 12 & 7;
        ref &= 0xFFF;
        if (ref >= 0xF80) {                          // just a letter, or something like one
            if (kind & 2) print(' ');
            spaced = 2;
            const uint8_t c = ref & 0x7F;
            if (c != 126) print(c);
            if (kind & 1) print(' ');
            return;
        }
        if (spaced == 1) print(' ');
        spaced = 1;
        uint32_t i = 0;
        while (i < segments && word(index + i * 4 + 2) <= ref) i++;
        uint32_t from = dictionary;
        if (i) { from = start + word(index + (i - 1) * 4); ref -= word(index + (i - 1) * 4 + 2); }
        unpackFrom(from);
        size_t n = 0;
        for (ref++;;) {
            const uint8_t c = five();
            if (packed >= end) return;
            if (c >= 0x1C) { n = c & 3; if (!--ref) break; }
            else { const uint8_t l = letter5(c); if (n < sizeof three) three[n++] = char(l); }
        }
        upper = false;
        for (size_t k = 0; k < n; k++) cased(uint8_t(three[k]));
        for (;;) { const uint8_t c = five(); if (c >= 0x1B || packed >= end) return; const uint8_t l = letter(c); cased(l); }
    }
    uint8_t letter5(uint8_t c) { return c >= 0x1A ? letter(c) : uint8_t('a' + c); }

    void message(uint16_t n) {
        if (version == 2) { if (old) older(words1, n, 0); else if (n) old2(words1, n, 0); return; }
        int left = int16_t(n);
        uint32_t a = messages;
        while (left > 0 && a <= messagesEnd) {
            const uint8_t c = byte(a);
            if (c & 0x80) { a++; left -= (c & 0x7F) + 1; if (left < 0) return; }
            else { const uint32_t l = length(a); a += l; left--; }
        }
        if (left || byte(a) & 0x80) return;
        uint32_t l = length(a);
        while (l && l < 0x10000) {
            uint32_t c = byte(a++);
            l--;
            if (c & 0x80) { c = c << 8 | byte(a++); l--; } else c = uint32_t(byte(common + c * 2)) << 8 | byte(common + c * 2 + 1);
            if (c == 0x8F80) return;
            wordAt(c);
        }
    }

    // Version 2's are letters, with numbers for the commonest pieces.
    uint32_t length2(uint32_t& a) const { uint32_t n = 0; while (a < end && !byte(a)) { a++; n += 255; } return a < end ? n + byte(a) : 0; }
    uint32_t length1(uint32_t a) const { uint32_t b = a; while (b < end && byte(b++) != 1) {} return b - a; }
    void letter2(uint8_t c) { c += 0x1D; kind = 0; upper = false; print(c == 0x25 ? uint8_t(13) : c == 0x5F ? uint8_t(' ') : c); }
    void old2(uint32_t a, uint32_t n, int deep) {
        while (--n && a < end) a += length2(a);
        const uint32_t l = length2(a);
        for (uint32_t i = 1; i < l; i++) { const uint8_t c = byte(++a); if (c < 3) return; if (c >= 0x5E) { if (deep < 10) old2(words2 - 1, uint32_t(c - 0x5D), deep + 1); } else letter2(c); }
    }
    void older(uint32_t a, uint32_t n, int deep) {
        while (n-- && a < end) a += length1(a);
        const uint32_t l = length1(a);
        for (uint32_t i = 1; i < l; i++) { const uint8_t c = byte(a++); if (c < 3) return; if (c >= 0x5E) { if (deep < 10) older(words2, uint32_t(c - 0x5E), deep + 1); } else letter2(c); }
    }
    // Whether the words that come out are about as long as words are.
    bool counted(uint32_t a, uint32_t n, bool v1, int deep, long& spaces, long& letters) const {
        if (v1) { while (n-- && a < end) a += length1(a); } else { if (!n) return false; while (--n && a < end) a += length2(a); }
        if (a >= end) return false;
        const uint32_t l = v1 ? length1(a) : length2(a);
        for (uint32_t i = 1; i < l; i++) {
            const uint8_t c = v1 ? byte(a++) : byte(++a);
            if (c < 3) return true;
            if (c >= 0x5E) { if (deep > 9 || !counted(v1 ? words2 : words2 - 1, uint32_t(c - (v1 ? 0x5E : 0x5D)), v1, deep + 1, spaces, letters)) return false; }
            else if (c + 0x1D == 0x5F || c + 0x1D == ' ') spaces++; else letters++;
        }
        return true;
    }
    bool sensible(bool v1) const { long s = 0, l = 0; for (uint32_t i = v1 ? 0 : 1; i < 256; i++) if (!counted(words1, i, v1, 0, s, l)) return false; return s && l > s * 2 && l < s * 10; }

    // ------------------------------------------------ what's said to it

    std::string typed_, word_; size_t typedAt = 0; bool asking = false;           // what was typed, and how much of it has been taken
    // False if there's nothing yet, and it's to be asked for again.
    bool ask() {
        backs.push_back(keep());
        if (backs.size() > BACKS) backs.erase(backs.begin());
        std::string s;
        const int k = out.line(s, 200, 0, "");
        if (k == ELSEWHERE) return false;
        if (k < 0) {
            backs.pop_back();
            pc = asked;
            if (k == LEFT) stopped = true;
            else if (k == TOOK_BACK && !backs.empty()) { const std::string b = backs.back(); backs.pop_back(); resume(b); }
            return false;
        }
        for (char& c : s) { const uint8_t x = uint8_t(c); if (!(x == '-' || x == '\'' || (version > 2 && (x == '.' || x == ',')) || (x >= '0' && x <= '9') || ((x | 32) >= 'a' && (x | 32) <= 'z'))) c = ' '; }
        typed_ = s; typedAt = 0; asking = true;
        last = '.'; lastShown = 13; spaced = 0;
        return true;
    }
    static bool partOf(uint8_t c) { return c == '\'' || c == '-' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }

    uint32_t nine = 0;                               // where in the ninth list
    void tellIt(uint8_t v) { put(tables[10], nine++, v); }

    // The next word, as every message that it could be a word of.
    bool input3() {
        if (!asking && !ask()) return false;
        nine = 0;
        while (typedAt < typed_.size() && typed_[typedAt] == ' ') typedAt++;
        if (typedAt >= typed_.size()) { asking = false; tellIt(0); tellIt(0); return true; }
        const uint8_t c = uint8_t(typed_[typedAt]);
        if (!partOf(c)) { typedAt++; tellIt(0); tellIt(c); tellIt(0); tellIt(0); word_.clear(); return true; }
        word_.clear();
        while (typedAt < typed_.size() && partOf(uint8_t(typed_[typedAt])) && word_.size() < 31) { const char x = typed_[typedAt++]; word_ += x >= 'A' && x <= 'Z' ? char(x + 32) : x; }
        // Which piece of the dictionary it'd be in.
        uint32_t from = dictionary, n = 0; bool there = true;
        const int a = word_[0] - 'a';
        if (a >= 0) {
            uint32_t seg = 103;
            if (a < 26) { seg = uint32_t(a) << 2; if (word_.size() > 1) seg += uint32_t((word_[1] - 'a') >> 3) & 3; }
            if (seg >= segments) there = false; else { from = start + word(index + seg * 4); n = word(index + seg * 4 + 2); }
        }
        if (there) {
            uint8_t header = 0x1C;
            unpackFrom(from);
            auto unpack = [&] {
                if (header == 0x1B) return false;
                size_t k = header & 3;
                for (;;) { const uint8_t x = five(); if (packed >= dictionaryEnd || packed >= end) return false; if (x >= 0x1B) { header = x; three[k] = 0; return true; } const uint8_t l = letter5(x); if (k + 1 < sizeof three) three[k++] = char(l); }
            };
            unpack();
            int32_t shorter = -1;                    // one that it could be the start of
            for (;; n++) {
                int32_t hit = -1;
                bool ended_ = false;
                if (!unpack()) { if (shorter < 0) break; hit = shorter; ended_ = true; }
                else {
                    size_t k = 0;
                    auto low = [](char x) { x &= 0x7F; return x >= 'A' && x <= 'Z' ? char(x + 32) : x; };
                    while (k < word_.size() && low(three[k]) == word_[k]) k++;
                    if (k < word_.size()) { shorter = -1; continue; }        // it wasn't one of those after all
                    else if (!three[k]) hit = int32_t(n);
                    else if (shorter >= 0) break;
                    else if (k >= 4) hit = int32_t(n);
                    else { shorter = int32_t(n); continue; }
                }
                meanings(uint32_t(hit));
                shorter = -1;
                if (nine) { tellIt(0); tellIt(0); return true; }
                if (ended_) break;
            }
        }
        if (word_[0] >= '0' && word_[0] <= '9') {
            const uint32_t v = uint32_t(strtoul(word_.c_str(), nullptr, 10));
            for (uint32_t x : {uint32_t(1), v, v >> 8, v >> 16, uint32_t(0), uint32_t(0), uint32_t(0)}) tellIt(uint8_t(x));
        } else { tellIt(0); tellIt(0x80); tellIt(0); tellIt(0); }
        return true;
    }
    void meanings(uint32_t n) {
        uint32_t a = messages, m = 0xFFFF;
        while (a <= messagesEnd && a < end) {
            m = (m + 1) & 0xFFFF;
            const uint8_t c = byte(a);
            if (c & 0x80) { a++; m += c & 0x7F; continue; }
            uint32_t l = length(a);
            if (!(c & 0x40)) { a += l; continue; }
            while (l && l < 0x10000) {
                const uint32_t x = byte(a++);
                l--;
                if (!(x & 0x80)) continue;
                const uint32_t y = x << 8 | byte(a++);
                l -= l != 0;
                if (x >= 0x90 && (y & 0xFFF) == n) { const uint32_t v = ((y << 1) & 0xE000) | m; tellIt(uint8_t(v >> 8)); tellIt(uint8_t(v)); if (nine >= 32) return; }
            }
        }
    }

    // Version 2 has all of it at once: a number for each of three words, and how many there were.
    bool input2(uint8_t (&codes)[3], int& count) {
        if (!ask()) return false;
        asking = false;
        std::vector<std::string> l;
        for (size_t i = 0; i < typed_.size();) { if (typed_[i] == ' ') { i++; continue; } std::string w; while (i < typed_.size() && typed_[i] != ' ') { const char x = typed_[i++]; w += x >= 'a' && x <= 'z' ? char(x - 32) : x; } l.push_back(w); }
        count = int(l.size());
        int n = 0;
        for (auto& w : l) {
            for (uint32_t a = tables[1] & LIST ? end : tables[1]; a < end;) {
                size_t k = 0;
                bool whole = true;
                uint8_t c;
                do { c = byte(a++); const char x = char(c & 0x7F); if (!c) break; if (k < w.size() && (x >= 'a' && x <= 'z' ? char(x - 32) : x) != w[k]) whole = false; k++; } while (c < 0x7F && a < end);
                if (!c || a >= end) break;
                if (whole && k >= w.size()) { if (n < 3) codes[n++] = byte(a); break; }
                a++;
            }
        }
        return true;
    }

    // ------------------------------------------------ rooms and things

    void way(uint8_t from, uint8_t direction, uint8_t& status, uint8_t& to) {
        uint32_t a = 0;
        auto at = [&](uint32_t i) { return get(tables[0], i); };
        const uint32_t MOST = 0x10000;
        if (from) {
            for (int left = from - 1; left && a < MOST;) { const uint8_t s = at(a); if (!s) break; a += 2; if (s & 0x80) left--; }
            if (at(a)) for (; a < MOST;) { status = at(a); to = at(a + 1); a += 2; if ((status & 15) == direction) return; if (status & 0x80) break; }
        }
        // The other way through one that goes both ways.
        static const uint8_t BACK[16] = {0, 4, 6, 7, 1, 8, 2, 3, 5, 10, 9, 12, 11, 13, 14, 15};
        const int back = direction < 16 ? BACK[direction] : 255;
        to = 1;
        for (a = 0; a < MOST; a += 2) { status = at(a); if (status & 0x10 && at(a + 1) == from && (status & 15) == back) return; if (status & 0x80) to++; if (!status) break; }
        status = to = 0;
    }

    // Everything that's in somewhere, and in that, and so on, one at a time.
    uint16_t found = 0, object = 0, searchDepth = 0, firstHigh = 0, search[128] = {}; uint32_t stackAt = 0; uint8_t scratch[32] = {};
    void nextObject() {
        const uint16_t most = var();
        uint16_t &highVar = var(), &placeVar = var();
        uint16_t high = highVar, place = placeVar;
        auto push = [&](uint16_t a, uint16_t b) { if (stackAt < 126) { search[stackAt++] = a; search[stackAt++] = b; } };
        auto clear = [&] { found = object = 0; memset(scratch, 0, sizeof scratch); };
        bool any = false;
        if (!high && !place) { stackAt = 0; searchDepth = 0; clear(); }
        else for (int guard = 0; !any && guard < 1000; guard++) {
            if (!found) firstHigh = high;
            do {
                object++;
                if (get(tables[3], object) != place) continue;
                const uint16_t h = get(tables[4], object) & 31;
                if (h != high) { if (!h || !high) continue; if (high != NONSPECIFIC) { scratch[h] = uint8_t(h); continue; } high = h; }
                found++;
                push(object, NONSPECIFIC);
                any = true;
            } while (!any && object <= most);
            if (any) break;
            if (firstHigh == NONSPECIFIC) { scratch[high & 31] = 0; for (high = 0; high < NONSPECIFIC; high++) if (scratch[high]) push(place, high); }
            if (stackAt) { high = search[--stackAt]; place = search[--stackAt]; } else high = place = 0;
            found = 0;
            if (high == NONSPECIFIC) searchDepth++;
            clear();
            if (!place) break;
        }
        if (any) { highVar = high; placeVar = place; } else { highVar = placeVar = 0; object = 0; }
        var() = object; var() = found; var() = searchDepth;
    }

    // ------------------------------------------------ pictures

    // They're in a file that goes with it, or for some older ones in the same one. All of a game's parts can share theirs.
    static constexpr uint32_t PAINTED = 0x8000;
    uint32_t shown = 0, hung = 0; std::string art; int artOf = 0; uint32_t drawings = 0, drawingsSize = 0;            // the picture; and the file of them, or the list at the start of it if they're painted
    void show(uint32_t n) {
        shown = n;
        if (!n && hung) { hung = 0; out.picture(0, 0, {}); }
        else if (!hung) paint();                     // so that the words go beside it from the start
    }
public:
    // After the words, as it can take longer than they do.
    void paint() override {
        const uint32_t n = shown;
        if (n == hung) return;
        if (artOf != part) {
            artOf = part;
            if (!out.beside(".pic", 0, 5, art, part)) art.clear();
            else if (!art.compare(0, 4, "KP9P")) { const uint32_t k = uint8_t(art[4]); if (!out.beside(".pic", 0, 5 + 9 * k, art, part)) art.clear(); }
            else if (!out.beside(".pic", 0, 60000, art, part)) art.clear();
            if (art.compare(0, 4, "KP9P") && !findDrawings(art.empty() ? all : art, drawings, drawingsSize)) drawingsSize = 0;
        }
        const bool painted = !art.compare(0, 4, "KP9P");
        Greys g;
        if (n & PAINTED) {
            for (size_t a = 5; painted && a + 9 <= art.size(); a += 9) if (uint8_t(art[a]) == (n & 0xFF)) {
                auto four = [&](size_t i) { return uint32_t(uint8_t(art[i])) | uint32_t(uint8_t(art[i + 1])) << 8 | uint32_t(uint8_t(art[i + 2])) << 16 | uint32_t(uint8_t(art[i + 3])) << 24; };
                std::string f;
                if (four(a + 5) < 100000 && out.beside(".pic", four(a + 1), four(a + 5), f, part)) g = painting(f);
                break;
            }
        } else if (!painted && drawingsSize) g = drawing(reinterpret_cast<const uint8_t*>((art.empty() ? all : art).data()) + drawings, drawingsSize, n, version == 2);
        // They ask for some that were never made for one computer or another. Then the last one stays.
        if (g.w) { hung = n; out.picture(g.w, g.h, std::move(g.dots)); } else shown = hung;
    }
private:

    // ------------------------------------------------ what it asks of the computer

    void call() {
        const uint32_t t = tables[10];
        const uint8_t what = get(t, 0);
        switch (what) {
            case 2: print(get(t, 1)); break;
            case 3: {                                // whether a key's been pressed. If that's all it's doing, there's no hurry
                const int k = looks++ < 4 ? out.pressed() : out.key(2);
                if (k == LEFT) { pc = asked; stopped = true; } else put(t, 1, uint8_t(k < 0 ? 0 : k)); break; }
            case 9: ended = stopped = true; break;
            case 0x0B: {
                std::string f;
                const int to = get(t, 1) ? get(t, 1) : part + 1;
                if (!out.part(to, f)) { print("\rThe next part of this isn't on the card.\r"); break; }
                std::string mine = all;
                if (!load(std::move(f)) || !wholesome()) { load(std::move(mine)); print("\rThe next part of this is damaged.\r"); break; }
                part = to; pc = code; asking = false; art.clear(); artOf = 0; if (hung) hung = 0xFFFFFFFF; seed = uint16_t(out.chance());
                break;
            }
            case 0x0C: { const uint32_t r = out.chance(); put(t, 1, uint8_t(r)); put(t, 2, uint8_t(r >> 8)); break; }
            case 0x0E: put(t, 1, 0); break;
            case 0x16: case 0x17: {                  // somewhere to go back to, without the card
                const uint8_t n = get(t, 1);
                uint8_t r = 0;
                if (n > 0xFA) r = 1; else if (n >= SLOTS) r = 0xFF;
                else if (what == 0x16) slots[n] = keep();
                else if (slots[n].empty()) { memset(vars, 0, sizeof vars); memset(lists, 0, sizeof lists); }     // which the game can tell
                else take(slots[n], false);
                put(t, 1, r); put(t, 0, r);
                break;
            }
            case 0x19: print("\rThe Lenslok code is "); print(get(t, 1)); print(get(t, 2)); print("\r"); break;
            case 0x20: show(get(t, 2) | PAINTED); break;
            case 0x22: put(t, 1, 0); put(t, 2, 0); break;
            default: break;                          // what there's no need of
        }
    }

    void step() {
        asked = pc;
        const uint8_t op = next();
        if (stopped) return;
        if (op & 0x80) {
            const uint32_t n = (op & 31) + 1;
            if (n > 11) { fail("It used a list that there isn't."); return; }
            const uint32_t t = tables[n];
            const bool byVar = op & 0x20;
            const uint32_t i = byVar ? uint32_t(var()) : uint32_t(next());
            uint16_t& v = var();
            if ((op & 0x60) == 0 || (op & 0x60) == 0x60) put(t, i, uint8_t(v)); else v = get(t, i);
            return;
        }
        switch (op & 31) {
            case 0: { const uint32_t to = address(op); if (to == asked) { ended = stopped = true; return; } pc = to; return; }
            case 1: { const uint32_t to = address(op); if (depth + 1 >= DEEPEST) { fail("It went too deep."); return; } calls[depth++] = uint16_t(pc - code); pc = to; return; }
            case 2: if (!depth) { fail("It finished something that hadn't begun."); return; } pc = code + calls[--depth]; return;
            case 3: number(var()); return;
            case 4: message(var()); return;
            case 5: message(constant(op)); return;
            case 6:
                switch (const uint8_t f = next(); f) {
                    case 1: call(); return;
                    case 2: seed = uint16_t(((((uint32_t(seed) << 8) + 10 - seed) << 2) + seed + 1)); var() = seed & 255; return;
                    case 3: { const uint32_t was = asked; asked = pc; print(out.save(keep()) ? "\rGame saved.\r" : "\rIt wasn't saved.\r"); asked = was; return; }
                    case 4: { std::string s; if (out.restore(s) && s.size() > 6 + 19 + 32 + 512 + LISTS - 1 && !s.compare(0, 4, "KPL9") && uint8_t(s[4]) == version && uint8_t(s[5]) == part && take(s, false)) print("\rGame restored.\r"); else print("\rNothing was restored.\r"); return; }
                    case 5: memset(vars, 0, sizeof vars); return;
                    case 6: depth = 0; return;
                    case 250: while (const uint8_t c = next()) print(c); return;
                    default: fail("There's no such instruction."); return;
                }
            case 7:
                if (version == 2) { uint8_t c[3] = {}; int n = 0; if (!input2(c, n)) return; for (uint8_t x : c) var() = x; var() = uint16_t(n); }
                else if (input3()) pc += 4;
                return;
            case 8: { const uint16_t v = constant(op); var() = v; return; }
            case 9: { const uint16_t v = var(); var() = v; return; }
            case 10: { const uint16_t v = var(); uint16_t& to = var(); to = uint16_t(to + v); return; }
            case 11: { const uint16_t v = var(); uint16_t& to = var(); to = uint16_t(to - v); return; }
            case 14: { const uint32_t t = code + next2(); pc = code + word(t + uint32_t(var()) * 2); return; }
            case 15: { const uint8_t from = uint8_t(var()), d = uint8_t(var()); uint8_t s = 0, to = 0; way(from, d, s, to); var() = (s & 0x70) >> 4; var() = to; return; }
            case 16: case 17: case 18: case 19: { const uint16_t x = var(), y = var(); jumpIf(op, x, y); return; }
            case 24: case 25: case 26: case 27: { const uint16_t x = var(), y = constant(op); jumpIf(op, x, y); return; }
            case 20: if (next()) next(); else show(0); return;         // words and pictures, or just words
            case 21: next(); return;
            case 22: show(var() & 0x7FFF); return;
            case 23: nextObject(); return;
            case 28: print_typed(); return;
            default: fail("There's no such instruction."); return;
        }
    }
    void jumpIf(uint8_t op, uint16_t x, uint16_t y) { const uint32_t to = address(op); switch (op & 3) { case 0: if (x == y) pc = to; break; case 1: if (x != y) pc = to; break; case 2: if (x < y) pc = to; break; default: if (x > y) pc = to; } }
    void print_typed() { for (char c : word_) print(uint8_t(c)); }
};
}

std::unique_ptr<Teller> openLevel9(std::string file, Stage& s, bool anywhere) {
    auto t = std::make_unique<Level9>(s);
    if (!t->load(std::move(file), anywhere) || !t->wholesome()) return nullptr;
    t->begin(std::max(1, s.whichPart()));
    return t;
}
}
