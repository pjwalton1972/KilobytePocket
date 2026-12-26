// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Notes for the bare 5mx: after any change, its lines have to fall where they would if they were all done again.
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#define private public
#include "../pocket5mx/notes.cpp"
#undef private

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
static uint32_t seed = 3;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

int main() {
    static const char* BITS[] = {"a", "word ", "\n", " ", "longerword", "\t", "\xC2\xA3", "\xE2\x82\xAC", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "the quick brown fox ", "\n\n", "\xFF"};
    Fat none;
    ui::settings.size = 1;
    useSize();
    Notes n(none);
    n.list.push_back({"", "x", 0});
    n.chosen = 0; n.wrapAll(); n.writing = true;
    for (int i = 0; i < 60000; i++) {
        if (rnd() % 50 == 0) { ui::Event e{ui::Event::KEY}; e.key = rnd() % 2 ? ui::DO_BIGGER : ui::DO_SMALLER; n.key(e); n.show(); }
        const size_t a = rnd() % (n.text.size() + 1), b = std::min(n.text.size(), a + (rnd() % 3 ? 0 : rnd() % (rnd() % 10 ? 12 : 400)));
        std::string s;
        for (uint32_t k = rnd() % 4 ? 1 : rnd() % 9; k--;) s += BITS[rnd() % 12];
        if (n.text.size() > 5000) n.replace(a / 2, n.text.size(), s); else n.replace(a, b, s);
        const auto lines = n.lines;
        n.wrapAll();
        if (lines != n.lines) { printf("the lines are wrong after change %d\n", i); return 1; }
        static const int KEYS[] = {ui::UP, ui::DOWN, ui::LEFT, ui::RIGHT, ui::HOME, ui::END, ui::PAGEUP, ui::PAGEDOWN, ui::BACK, ui::FORWARD, 'x', ui::ENTER};
        for (int k = 0; k < 4; k++) {
            ui::Event e{ui::Event::KEY};
            e.key = KEYS[rnd() % 12]; e.shift = rnd() % 3 == 0; e.ctrl = rnd() % 5 == 0 && e.key != 'x';
            n.key(e);
            if (n.at > n.text.size() || n.from > n.text.size() || n.lineOf(n.at) < n.top || n.lineOf(n.at) >= n.top + SHOWN) { printf("the cursor's lost after change %d\n", i); return 1; }
        }
    }
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    puts("the lines always fall in the right places");
}
