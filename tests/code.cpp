// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Changes a program at random in the editor that Pascal has, and checks that it, its lines, and undoing it all are right.
#include "../pocket5mx/code.h"
#include "../pocket5mx/hardware.h"
#include <algorithm>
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
static uint32_t seed = 7;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

int main() {
    using namespace ui;
    static uint8_t whole[sizeof hw::dots];
    for (int turn = 0; turn < 60; turn++) {
        CodeEditor e, other;
        e.size = other.size = turn & 3;
        const std::string start = "program P;\n{ one\ntwo }\nbegin\n  x := 'a';\n\tif (* c *) x then\n    y;\n  long line of something that goes right off the side of the screen and well past where that is\nend.\n";
        e.set(start);
        e.place(24, 221);
        int done = 0;
        for (int i = 0; i < 400; i++) {
            static const int KEYS[] = {UP, DOWN, LEFT, RIGHT, HOME, END, PAGEUP, PAGEDOWN, BACK, BACK, FORWARD, ENTER, ENTER, TAB, ' ', '{', '}', '\'', 'e', 'n', 'd', 0xA3, '(', '*', ')'};
            Event k{Event::KEY, KEYS[rnd() % (sizeof KEYS / sizeof *KEYS)], rnd() % 4 == 0, false};
            if (rnd() % 12 == 0) { static const int C[] = {'c', 'x', 'v', 'v', 'z', 'y'}; k = {Event::KEY, C[rnd() % 6], false, true}; }
            const std::string was = e.text;
            const bool undoing = k.ctrl && (k.key == 'z' || k.key == 'y');
            e.key(k);
            if (undoing) done = -1000000;
            done += was != e.text;
            if (e.at > e.text.size() || e.from > e.text.size() || (e.at < e.text.size() && (uint8_t(e.text[e.at]) & 0xC0) == 0x80)) { puts("the cursor's nowhere"); return 1; }
            if (e.count() != 1 + int(std::count(e.text.begin(), e.text.end(), '\n'))) { printf("it has %d lines\n", e.count()); return 1; }
            e.draw();
            if (i % 7 == 0) {                        // as it would be if it were all drawn afresh
                memcpy(whole, hw::dots, sizeof whole);
                e.again(); e.draw();
                if (memcmp(whole, hw::dots, sizeof whole)) { puts("not everything that changed was drawn"); return 1; }
                other.set(e.text); other.place(24, 221);
            }
        }
        const std::string end = e.text;
        if (done > 0) {
            for (int i = 0; i < 2000; i++) e.undo();
            if (e.text != start) { puts("it can't all be undone"); return 1; }
            for (int i = 0; i < 2000; i++) e.undo(false);
            if (e.text != end) { puts("it can't be done again"); return 1; }
        }
    }
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    CodeEditor e;
    e.set("one two\nOne three\n");
    if (!e.find("ONE", true) || e.from != 0 || e.at != 3 || !e.find("one") || e.from != 8 || !e.find("one") || e.from != 0 || e.find("four")) { puts("it can't find things"); return 1; }
    e.set("  begin\n    x"); e.go(1, 5); e.key({Event::KEY, ENTER}); if (e.text != "  begin\n    x\n    ") { puts("a new line isn't under the last"); return 1; }
    e.key({Event::KEY, BACK}); if (e.text != "  begin\n    x\n  ") { puts("it doesn't come back out"); return 1; }
    puts("fine");
}
