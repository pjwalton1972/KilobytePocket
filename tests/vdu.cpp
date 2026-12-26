// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// BBC BASIC's screen: whether things are where they should be, and that nothing at random does any harm.
#include "../pocket5mx/vdu.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int bad = 0;
static uint8_t out[160 * 240 + 64];
static void is(const char* what, long got, long want) { if (got != want) { printf("%s: %ld, not %ld\n", what, got, want); bad++; } }
static void vdu(Vdu& v, std::initializer_list<int> l) { for (int c : l) v.write(uint8_t(c)); }
static void say(Vdu& v, const char* s) { v.write(s, strlen(s)); }
static int at(Vdu& v, int x, int y) { int c, t; v.point(x, y, c, t); return c; }
static int shade(int x, int y) { return out[y * 160 + x / 4] >> (x & 3) * 2 & 3; }

int main() {
    Vdu v;
    v.mode(1);
    say(v, "Hello\r\nAgain");
    if (v.words() != "Hello\nAgain\n") { printf("it has %s\n", v.words().c_str()); bad++; }
    is("the row", v.row(), 1); is("the column", v.column(), 5);
    vdu(v, {31, 0, 31}); say(v, "\r\n"); is("scrolling", v.words().compare(0, 5, "Again"), 0);
    vdu(v, {12, 18, 0, 2}); v.plot(4, 100, 100); v.plot(101, 300, 300);
    is("inside a rectangle", at(v, 200, 200), 2); is("its corner", at(v, 300, 300), 2); is("beyond it", at(v, 308, 200), 0);
    vdu(v, {18, 3, 3}); v.plot(4, 100, 100); v.plot(101, 300, 300); is("exclusive or", at(v, 200, 200), 1);
    v.plot(4, 100, 100); v.plot(101, 300, 300); is("and again", at(v, 200, 200), 2);
    vdu(v, {16, 18, 0, 1}); v.plot(4, 640, 512); v.plot(0x95, 840, 512); is("a circle's edge", at(v, 840, 512), 1); is("the top of it", at(v, 640, 712), 1); is("its middle", at(v, 640, 512), 0);
    vdu(v, {18, 0, 3}); v.plot(0x85, 640, 512); is("filled", at(v, 700, 600), 3); is("and not outside", at(v, 900, 512), 0);
    is("off the screen", at(v, 1300, 0), -1);
    v.plot(4, 640, 512); v.plot(4, 648, 512); is("a place in the window", at(v, 640, 512), 3);
    vdu(v, {29, 0x80, 2, 0, 2}); is("the origin", at(v, 0, 0), 3);
    // Four colours are four greys, and black's the paper unless it's asked not to be.
    v.mode(1); for (int c = 0; c < 4; c++) { vdu(v, {18, 0, c}); v.plot(4, c * 200, 400); v.plot(101, c * 200 + 180, 600); }
    v.show(out);
    for (int c = 0; c < 4; c++) is("a grey", shade(c * 100 + 40, 120), c);
    v.paper(false); v.show(out); is("the other way", shade(40, 120), 3);
    v.mode(7); vdu(v, {129, 'A', 10, 13, 141, 'B'}); is("teletext", v.words().find('A') != std::string::npos, 1); is("what's there", (vdu(v, {8}), v.charAt()), 'B');
    v.mode(27); is("columns", v.columns(), 80); is("rows", v.rowsOfText(), 26); is("a mode there isn't", v.mode(99), 0);
    vdu(v, {28, 10, 9, 19, 5}); is("a window", v.columns(), 10); say(v, "0123456789ab"); is("goes round in it", v.row(), 1);

    srand(3);
    for (int i = 0; i < 150000; i++) {
        const int r = rand() % 100;
        if (r < 70) v.write(uint8_t(r < 60 ? rand() : rand() % 32));
        else if (r < 97) v.plot(rand() % 256, rand() % 2000 - 300, rand() % 1600 - 300);
        else if (r == 97) v.plot(rand() % 256, rand() ^ rand() << 1, rand() << 1);
        else if (r == 98) { int c, t; v.point(rand(), rand(), c, t); v.bank(rand() % 3); v.showBank(rand() % 3); v.moveCursor(rand() % 9 - 4); (void)v.charAt(); (void)v.variable(rand() % 300); }
        else v.show(out, rand() % 9 == 0);
    }
    for (int i = 160 * 240; i < 160 * 240 + 64; i++) if (out[i]) { puts("it drew off the screen"); return 1; }
    if (!bad) puts("the screen's as it should be");
    return bad != 0;
}
