// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Adventures: story ZORK1.Z3 v4.z4 v5.z5 JEWELS1.DAT. Plays a little of each, leaves and comes back in the middle, and then has a lot of damaged ones,
// which may do anything but come to harm. Best with -fsanitize=address,undefined.
#include "../pocket5mx/story/level9art.h"
#include "../pocket5mx/story/story.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

struct Script : story::Stage {
    std::vector<std::string> says; size_t n = 0;     // "/undo" takes one back, and "/leave" goes and comes again
    std::string heard, place, saved;
    bool top = false; int thinking = 0, most = 1 << 30;
    void print(uint32_t c) override { if (!top && heard.size() < 1000000) { if (c < 128) heard += char(c); else heard += '~'; } }
    void style(int) override {}
    void status(const std::string& a, const std::string& b) override { place = a + "|" + b; }
    void window(int w) override { top = w; }
    int line(std::string& s, size_t m, int tenths, const std::string&) override {
        if (tenths) return story::TIME_UP;
        if (n >= says.size()) return story::LEFT;
        const std::string& x = says[n++];
        if (x == "/undo") return story::TOOK_BACK;
        if (x == "/leave") return story::LEFT;
        s = x.substr(0, m);
        return story::K_ENTER;
    }
    int key(int tenths) override { if (tenths) return story::TIME_UP; return n >= says.size() || says[n] == "/leave" ? (n++, int(story::LEFT)) : (n++, 'x'); }
    bool save(const std::string& s) override { saved = s; return true; }
    bool restore(std::string& s) override { s = saved; return !s.empty(); }
    bool leaving() override { return ++thinking > most; }
};

static void need(bool b, const char* what) { if (!b) { printf("wrong: %s\n", what); exit(1); } }
static std::string slurp(const char* f) { std::ifstream i(f, std::ios::binary); return {std::istreambuf_iterator<char>(i), {}}; }

static std::string play(const std::string& file, Script& s) {
    std::string why;
    auto t = story::open(file, s, why);
    need(t != nullptr, "opening it");
    for (;;) {
        t->tell();
        if (t->over() || s.n >= s.says.size()) break;
        const std::string k = t->keep();             // somewhere else altogether
        t = story::open(file, s, why);
        need(!t->resume(k.substr(0, k.size() / 2)) && t->resume(k), "carrying on");
    }
    need(!t->wrong(), "nothing's the matter with it");
    return s.heard;
}

int main(int, char** argv) {
    const std::string zork = slurp(argv[1]), four = slurp(argv[2]), five = slurp(argv[3]), nine = slurp(argv[4]);
    auto has = [](const std::string& s, const char* w) { need(s.find(w) != std::string::npos, w); };
    {
        Script s;
        s.says = {"open mailbox", "read leaflet", "/leave", "n", "/undo", "n", "e", "save", "open window", "in", "take all", "/undo", "restore", "/leave", "i", "quit", "y"};
        const std::string h = play(zork, s);
        for (const char* w : {"Opening the small mailbox reveals a leaflet.", "WELCOME TO ZORK!", "North of House", "Behind House", "Kitchen\nYou are in the kitchen", "You are carrying:\n  A leaflet", "This gives you the rank of Beginner."}) has(h, w);
        need(s.place == "Behind House|Score: 0  Moves: 5", "the score");
    }
    {
        Script s;
        s.says = {"lamp, encyclopaedia", "/leave", "quitting"};
        const std::string h = play(four, s);
        has(h, "stack 6\n3 words: 1/4/1 5/1/0 7/13/0 3 3 6\n"); has(h, "saved 1\n>stack 7\n1 words: 1/8/1");
    }
    {
        Script s;
        s.says = {"LAMP", "/leave", "menu", "/leave", "k", "time", "undo", "nonsense", "quit"};
        const std::string h = play(five, s);
        for (const char* w : {"Table 5 w\nsloping even ~", "Key 120", "Time 0 3", "undo 1\nundo 2\n", "What?", "Goodbye."}) has(h, w);
    }
    {
        Script s;
        s.says = {"east", "/leave", "take lamp", "/undo", "take lamp", "inventory"};
        const std::string h = play(nine, s);
        for (const char* w : {"Colossal Adventure", "building", "brass lamp"}) has(h, w);
    }
    // A small one like Scott Adams's: two rooms, a lamp and a treasure.
    const std::string scott = R"(0 2 2 3 2 5 1 1 3 100 1 2
150 0 0 0 0 0 8850 0
0 0 0 0 0 0 0 0
450 0 0 0 0 0 150 0
"AUT" "ANY" "GO" "NOR" "RUB" "SOU" "DRO" "EAS"
0 0 0 0 0 0 ""
2 0 0 0 0 0 "small room"
0 1 0 0 0 0 "*I'm in a cave"
"" "It glows."
"lamp/LAM/" 1 "*GOLD*/GOL/" 2 "rock" 1
"" "" ""
100 1 0
)";
    {
        Script s;
        s.says = {"rub lamp", "take lamp", "/undo", "take lamp", "n", "/leave", "get gold", "s", "drop gold", "score"};
        const std::string h = play(scott, s);
        for (const char* w : {"small room", "I'm in a cave", "GOLD"}) has(h, w);
    }
    // And one for Magnetic Scrolls's: it says back what's said to it. nop; nop, where each line starts; getkey; char_out(D1); and round again, until Enter.
    std::string scrolls = "MaSc";
    auto four4 = [&](uint32_t v) { for (int i = 24; i >= 0; i -= 8) scrolls += char(v >> i); };
    four4(42 + 1200 + 600); four4(42); scrolls += '\0'; scrolls += '\1';
    for (uint32_t v : {1200u, 600u, 0u, 0u, 0u, 1200u, 2u}) four4(v);
    scrolls += std::string("\x4E\x71\x4E\x71\xA0\x00\xA0\xF3\x0C\x01\x00\x0A\x66\xF6\x60\xF2", 16); scrolls.resize(42 + 1800);
    {
        Script s;
        s.says = {"first words", "/leave", "second", "/undo", "save", "third", "restore", "last"};
        const std::string h = play(scrolls, s);
        for (const char* w : {"first words\n", "Second\n", "Saved.", "Third\n", "Restored.", "Last\n"}) has(h, w);
    }
    uint32_t seed = 11;
    auto rnd = [&] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    // Level 9's pictures. A drawing: from the middle, a box that's filled, by way of a piece that's used twice, once turned over.
    {
        std::string d;
        auto part = [&](int n, std::string what) { what += '\xFF'; const size_t l = what.size() + 3; d += char(n >> 4); d += char(n << 4 | int(l >> 8)); d += char(l); d += what; };
        part(0, std::string("\xF9\x00\xF9\x0F\xD0", 5));                                        // colours 0 and 1
        part(5, std::string("\xD3\xF9\x1C\xC1\xE0\xC0\x08\xC6\x00\xC0\x18", 11));
        part(9, std::string("\xFB\x40\x40\x85\xF2\x85", 6));
        for (int i = 20; i < 40; i++) part(i, "aa");
        uint32_t at = 9, size = 0;
        const story::Greys g = story::drawing(reinterpret_cast<const uint8_t*>(d.data()), uint32_t(d.size()), 9, false);
        need(!(!story::findDrawings("nothing" + d + "....", at, size) || at != 7), "a drawing");
        need(!(g.w != 256 || g.h != 96 || std::count(g.dots.begin(), g.dots.end(), 0) == 256 * 96 || story::drawing(reinterpret_cast<const uint8_t*>(d.data()), uint32_t(d.size()), 10, false).w), "a drawing");
        // A painting: four dots, which are colours 1, 2, 1, 15, all spelt out.
        std::string p(570, '\0');
        p[37] = 4; p[39] = 1;
        for (int i = 0; i < 256; i++) p[size_t(42 + i)] = char(i & 15);
        p[4 + 2] = 7; p[5 + 2] = 0x77; p[4 + 30] = 3; p[5 + 30] = 0x33;                              // colour 1's white, and 15's in between
        p += std::string("\xFF\xF1\x2F\xFF\xF1\xFF", 6) + std::string(30, '\0');
        const story::Greys q = story::painting(p);
        need(!(q.w != 4 || q.h != 1 || q.dots[0] != 255 || q.dots[1] != 0 || q.dots[2] != 255 || q.dots[3] < 90 || q.dots[3] > 120), "a painting");
        for (int i = 0; i < 6000; i++) {
            std::string e = i & 1 ? d : p;
            for (int k = 1 + int(rnd() % 12); k--;) e[rnd() % e.size()] = char(rnd());
            if (rnd() % 4 == 0) e.resize(rnd() % e.size() + 1);
            if (i & 1) { story::drawing(reinterpret_cast<const uint8_t*>(e.data()), uint32_t(e.size()), 9, i & 2, 64, 24); story::findDrawings(e, at, size); } else story::painting(e);
        }
    }
    // One inside something else.
    std::string b = "FORM....IFRSZCOD", why;
    for (int i = 24; i >= 0; i -= 8) b += char(five.size() >> i);
    { Script s; need(story::open(b + five, s, why) != nullptr && !story::open(b, s, why) && !story::open("", s, why) && !story::open(std::string(100, 'x'), s, why), "a Blorb, and what isn't anything"); }

    for (int i = 0; i < 2400; i++) {
        std::string f = i % 6 == 0 ? zork : i % 6 == 1 ? four : i % 6 == 2 ? five : i % 6 == 3 ? nine : i % 6 == 4 ? scott : scrolls;
        const uint32_t still = uint32_t(uint8_t(f[14])) << 8 | uint8_t(f[15]);
        for (uint32_t k = 1 + rnd() % 60; k; k--) f[rnd() % 4 == 0 ? rnd() % 64 : still && rnd() % 2 ? rnd() % still % f.size() : rnd() % f.size()] = char(rnd());
        if (i % 50 == 0) f.resize(rnd() % f.size());
        Script s;
        s.most = 60;
        s.says = {"open mailbox", "take all from everything, and look", "/undo", "lamp menu", "x", "/leave", "save", "restore", "time", "n", "/undo", "/undo", "undo"};
        auto t = story::open(f, s, why);
        if (!t) continue;
        for (int k = 0; k < 3 && !t->over(); k++) { t->tell(); std::string q = t->keep(); if (k) q[rnd() % q.size()] = char(rnd()); (void)t->resume(q); }
        t->afresh();
    }
    puts("right");
}
