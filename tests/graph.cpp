// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Graphs: what's guessed for some tables, and that nothing drawn goes where it shouldn't, whatever's in it.
#include "../pocket5mx/graph.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/ui.h"
#include <cstdio>
#include <cstring>

namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
uint32_t clock() { return 851537200; }
void setClock(uint32_t) {}
void keys(uint8_t c[8]) { memset(c, 0, 8); }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
uint32_t ticks() { return 0; }
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static uint32_t seed = 9;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static int bad = 0;
static void is(const char* what, const std::string& got, const std::string& want) { if (got != want) { printf("%s: %s, not %s\n", what, got.c_str(), want.c_str()); bad++; } }
static Book of(std::initializer_list<std::initializer_list<const char*>> rows) { Book b; b.fresh(); int r = 0; for (auto& row : rows) { int c = 0; for (auto s : row) b.enter(0, r, c++, s); r++; } b.workOut(); return b; }
static std::string guessed(const Book& b, int way = 0) {
    int r, c;
    b.tables[0].size(r, c);
    const auto g = graph::guess(b, {0, 0, 0, r - 1, c - 1}, way);
    std::string s = std::to_string(g.kind);
    for (auto& e : g.series) for (auto& p : {e.name, e.labels, e.values}) { std::string q; for (size_t i = p.find('!') + 1; i < p.size(); i++) if (p[i] != '$') q += p[i]; s += (&p == &e.name ? " " : "") + (q.empty() ? "-" : q) + ";"; }
    return s;
}

int main() {
    is("months and shops", guessed(of({{"", "Books", "Toys"}, {"Jan", "1", "2"}, {"Feb", "3", "4"}, {"Mar", "3", "4"}})), "0B1;A2:A4;B2:B4;C1;A2:A4;C2:C4;");
    is("wider than it's deep", guessed(of({{"", "Jan", "Feb", "Mar"}, {"Books", "1", "2", "3"}})), "0A2;B1:D1;B2:D2;");
    is("the other way", guessed(of({{"", "Books", "Toys"}, {"Jan", "1", "2"}, {"Feb", "3", "4"}, {"Mar", "3", "4"}}), 2), "0A2;B1:C1;B2:C2;A3;B1:C1;B3:C3;A4;B1:C1;B4:C4;");
    is("years", guessed(of({{"Year", "Sales"}, {"2021", "5"}, {"2022", "9"}, {"2023", "7"}})), "0B1;A2:A4;B2:B4;");
    is("two lots of numbers", guessed(of({{"Weight", "Height"}, {"70", "5"}, {"62", "9"}, {"81", "7"}})), "0A1;-;A2:A4;B1;-;B2:B4;");
    is("only numbers", guessed(of({{"5"}, {"6"}, {"9"}})), "0-;-;A1:A3;");
    is("a word and numbers", guessed(of({{"Rain"}, {"6"}, {"9"}})), "0A1;-;A2:A3;");
    is("dates", guessed(of({{"Day", "Rain"}, {"1/1/2026", "6"}, {"2/1/2026", "9"}})), "2B1;A2:A3;B2:B3;");
    is("no numbers", guessed(of({{"a", "b"}, {"c", "d"}})), "0");
    for (int i = 0; i < 4000; i++) {
        static const char* const SOME[] = {"1", "2.5", "-3", "hello", "0", "1e300", "-1e300", "1e-300", "1000000", "25/12/2026", "12%", "10:30", "", "=1/0", "0.0001", "a name that goes on for rather a long time", "\xC2\xA3" "4.50", "7"};
        Book b; b.fresh();
        const uint32_t many = rnd() % 60, tame = rnd() % 2;
        for (uint32_t k = 0; k < many; k++) b.enter(0, int(rnd() % 12), int(rnd() % 5), tame && rnd() % 4 ? std::to_string(int(rnd() % 200) - 50) : SOME[rnd() % 18]);
        b.workOut();
        Book::Graph g = graph::guess(b, {0, 0, 0, int(rnd() % 12), int(rnd() % 5)}, int(rnd() % 3));
        if (rnd() % 4 == 0) for (int k = 0; k < 3; k++) g.series.push_back({"Sheet1!A" + std::to_string(1 + rnd() % 9) + ":" + "ABCDE"[rnd() % 5] + std::to_string(1 + rnd() % 300), rnd() % 2 ? "Sheet1!A1:B9" : "Nowhere!B2", "said"});
        g.kind = uint8_t(rnd() % Book::Graph::KINDS); g.heap = uint8_t(rnd() % 3); g.key = rnd() & 1; g.grid = rnd() & 1; g.marks = rnd() & 1; g.numbers = rnd() & 1; g.joined = rnd() & 1;
        if (rnd() % 4 == 0) g.least = int(rnd() % 100) - 50;
        if (rnd() % 4 == 0) g.most = int(rnd() % 100) - 20;
        if (rnd() & 1) g.title = "A title"; if (rnd() & 1) g.along = "Along"; if (rnd() & 1) g.up = "Up";
        memset(hw::dots, 0, sizeof hw::dots);
        const int h = rnd() % 8 ? 216 : int(150 + rnd() % 60);
        graph::draw(b, 0, g, 0, 0, 640, h);
        for (size_t k = size_t(h) * hw::LINE; k < sizeof hw::dots; k++) if (hw::dots[k]) { printf("graph %d (of kind %d) went under its place, at %d, %d\n", i, g.kind, int(k % hw::LINE) * 4, int(k / hw::LINE)); bad++; break; }
        if (bad > 5) return 1;
    }
    if (!bad) puts("graphs are as they should be");
    return bad != 0;
}
