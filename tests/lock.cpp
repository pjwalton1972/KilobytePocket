// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Passwords: what's locked opens with the right one and no other, and damaged files do no harm.
// lock open IN OUT PASSWORD, lock shut IN OUT PASSWORD.
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/lock.h"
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
static uint32_t seed = 13;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void some(uint8_t* p, size_t n) { while (n--) *p++ = uint8_t(rnd()); }
int main(int argc, char** argv) {
    if (argc == 5) {
        std::ifstream f(argv[2], std::ios::binary);
        const std::string s{std::istreambuf_iterator<char>(f), {}};
        Lock l; l.password = argv[4];
        std::string o;
        if (!strcmp(argv[1], "open")) { if (const char* why = locks::open(s, l, o)) { puts(why); return 1; } } else o = locks::shut(s, l, some);
        std::ofstream(argv[3], std::ios::binary) << o;
        return 0;
    }
    for (size_t n : {size_t(0), size_t(1), size_t(15), size_t(4000), size_t(4096), size_t(4089), size_t(70000), size_t(600000)}) {
        std::string s(n, ' '), o;
        some(reinterpret_cast<uint8_t*>(s.data()), n);
        Lock l; l.password = "caf\u00e9 5";
        const std::string f = locks::shut(s, l, some), g = locks::shut(s, l, some);
        if (f != g || !locks::locked(f)) { puts("it isn't locked the same way twice"); return 1; }
        Lock k; k.password = "caf\u00e9 5";
        if (const char* why = locks::open(f, k, o); why || o != s) { printf("%zu bytes: %s\n", n, why ? why : "wrong"); return 1; }
        if (locks::shut(s, k, some) != f) { puts("what's been opened isn't locked as it was"); return 1; }
        k.password = "cafe 5";
        if (!locks::open(f, k, o)) { puts("the wrong password opens it"); return 1; }
        if (n > 5000) continue;
        for (int i = 0; i < 12; i++) { std::string t = f; for (int j = 0; j < 6; j++) t[rnd() % (rnd() % 2 ? 512 : t.size())] = char(rnd()); if (rnd() % 4 == 0) t.resize(rnd() % t.size()); Lock m; m.password = "caf\u00e9 5"; locks::open(t, m, o); }
    }
    puts("the locks hold");
}
