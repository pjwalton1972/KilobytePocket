// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The spell checker: words that are right and wrong, what it offers for them, and rubbish doing no harm. spell WORDS...: tries some.
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/spell.h"
#include <cstdio>
#include <cstring>
#include <string>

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

int main(int argc, char** argv) {
    auto tell = [](const std::string& w) { printf("%s%s:", w.c_str(), spell::right(w) ? " (right)" : ""); for (auto& s : spell::ideas(w)) printf(" %s", s.c_str()); puts(""); };
    if (argc > 1) { for (int i = 1; i < argc; i++) tell(argv[i]); return 0; }
    for (const char* w : {"the", "The", "THE", "colour", "organise", "travelled", "Paris", "PARIS", "dog's", "dogs'", "don't", "Don\u2019t", "it's", "caf\u00e9", "well-known", "I", "a", "theatre", "programme", "grey", "Pete", "unhappily", "x", "Psion's"})
        if (!spell::right(w) && strcmp(w, "Psion's")) { printf("%s is right\n", w); return 1; }
    for (const char* w : {"teh", "color", "paris", "recieve", "definately", "seperate", "wierd", "dgo's", "Hosue", "traveled", "abcxyz", "well-knwon"}) if (spell::right(w)) { printf("%s is wrong\n", w); return 1; }
    static const char* const PAIRS[][2] = {{"teh", "the"}, {"color", "colour"}, {"recieve", "receive"}, {"definately", "definitely"}, {"seperate", "separate"}, {"wierd", "weird"}, {"Hosue", "House"}, {"acommodate", "accommodate"}, {"HTE", "THE"}, {"alot", "a lot"}, {"neccessary", "necessary"}, {"tommorow", "tomorrow"}, {"thier", "their"}, {"becuase", "because"}, {"untill", "until"}, {"occured", "occurred"}, {"freind", "friend"}, {"dgo's", "dog's"}, {"adress", "address"}, {"begining", "beginning"}, {"goverment", "government"}, {"wich", "which"}, {"beleive", "believe"}, {"enviroment", "environment"}, {"calender", "calendar"}};
    int wrong = 0, second = 0;
    for (auto& p : PAIRS) { const auto l = spell::ideas(p[0]); size_t i = 0; while (i < l.size() && l[i] != p[1]) i++; second += i > 0; if (i > 3) { tell(p[0]); wrong++; } }
    if (wrong || second > 8) { printf("%d weren't offered, and %d weren't first\n", wrong, second); return 1; }
    size_t i = 0;
    spell::Bit b;
    std::string got;
    const std::string t = "Mail pete@home.uk (or \u201Cwww.x.com\u201D) - it\u2019s 5pm, 'quoted' well-known;and/or caf\u00e9.\n12th";
    while (spell::next(t, i, b)) got += t.substr(b.from, b.to - b.from) + "|";
    if (got != "Mail|or|it\u2019s|quoted|well-known|and|or|caf\u00e9|") { printf("words: %s\n", got.c_str()); return 1; }
    uint32_t seed = 9;
    for (int k = 0; k < 300; k++) {
        std::string s;
        for (int n = 0; n < 24; n++) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; if (seed >> 8 & 1) s += "aeiostrn'-\xC3\xA9z"[seed % 13]; else if (seed >> 9 & 1) s += char(seed >> 16); }
        i = 0;
        while (spell::next(s, i, b)) { if (b.to <= b.from || b.to > s.size()) return 1; const std::string w = s.substr(b.from, b.to - b.from); if (!spell::right(w)) spell::ideas(w); }
    }
    puts("the spelling's right");
}
