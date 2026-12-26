// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pages: every letter of a document is on one of them, inside the paper, and each page starts where the last one stopped.
// pages IN OUT.pdf: makes one.
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/pages.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
uint32_t clock() { return 0; }
void setClock(uint32_t) {}
void keys(uint8_t c[8]) { memset(c, 0, 8); }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
uint32_t ticks() { return 0; }
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static uint32_t seed = 11;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
struct All : pages::Taker {
    std::string s; const Document* d; bool out = false; int over = 0;
    void words(const Words& w) override { for (char c : w.text) if (c != ' ') s += c; if (w.x < 0 || w.y < 0 || w.y > d->page.h + 200) out = true; if (w.x + w.wide > d->page.w) over++; }
    void box(int, int, int w, int h, int32_t) override { if (w < 0 || h < 0) out = true; }
    void picture(const std::shared_ptr<const Document::Object>&, int, int, int, int) override {}
};
int main(int argc, char** argv) {
    if (argc == 3) {
        std::ifstream f(argv[1], std::ios::binary);
        Document d;
        if (const char* why = d.read({std::istreambuf_iterator<char>(f), {}}, Document::typeOf(argv[1]))) { puts(why); return 1; }
        const std::string s = pages::pdf(d, "Caf\u00e9", "26 December 2026");
        std::ofstream(argv[2], std::ios::binary) << s;
        printf("%zu pages, %zu bytes\n", pages::starts(d).size(), s.size());
        return 0;
    }
    static const char* const BITS[] = {"word", " ", "  ", "longer words ", "\t", "\n", "caf\u00e9", "x", "the quick brown fox jumps over the lazy dog "};
    for (int k = 0; k < 300; k++) {
        Document d;
        std::string want;
        for (int n = int(1 + rnd() % 60); n--;) {
            Document::Para p;
            for (int m = int(rnd() % 30); m--;) { const char* b = BITS[rnd() % 9]; p.text += b; Document::Ink i; if (rnd() % 6 == 0) i.size = uint16_t(8 + rnd() % 60); p.marks.append(strlen(b), char16_t((rnd() % 4 ? 0 : rnd() % 16) | d.addInk(i))); }
            for (char c : p.text) if (uint8_t(c) > ' ') want += c;
            p.own.align = uint8_t(rnd() % 4); p.page = rnd() % 15 == 0; p.own.keep = uint8_t(rnd() % 4);
            if (rnd() % 4 == 0) p.own.left = int16_t(rnd() % 3000);
            if (rnd() % 6 == 0) p.kind = uint8_t(rnd() % 5);
            if (rnd() % 10 == 0) { auto o = std::make_shared<Document::Object>(); o->table.widths.assign(3, 3000); Document::Cell c; c.paras.emplace_back(); o->table.rows.assign(rnd() % 90 + 1, {c, c, c}); p.object = o; }
            d.paras.push_back(p);
        }
        All a; a.d = &d;
        const auto s = pages::starts(d);
        pages::Start at;
        for (size_t i = 0; i < s.size(); i++) { if (!(s[i] == at)) { puts("a page starts somewhere else"); return 1; } at = pages::lay(d, at, int(i + 1), int(s.size()), "", &a); }
        if (at.p != int(d.paras.size()) || a.s != want) { printf("letters are missing: %zu of %zu\n", a.s.size(), want.size()); return 1; }
        if (a.out || a.over > 5) { puts("something's off the paper"); return 1; }
        if (k < 20) { const std::string f = pages::pdf(d, "x", ""); if (f.size() < 1000) return 1; }
    }
    puts("everything's on a page");
}
