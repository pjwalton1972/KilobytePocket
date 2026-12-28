// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The bare 5mx's BBC Micro: starts it, uses its BASIC and a disc, sees that a picture drawn a bit at a time is the same as one drawn
// all at once, and does all sorts of strange things to its chips. Best with -fsanitize=address,undefined.
#include "../pocket5mx/beeb/machine.h"
#include "../pocket5mx/beeb/painter.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
using namespace beeb;

static std::unique_ptr<Machine> m;
static Painter painter, other;
alignas(4) static uint8_t shown[Painter::LINE * Painter::TALL + 64], fresh[Painter::LINE * Painter::TALL + 64];
static uint32_t seed = 7;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void need(bool b, const char* what) { if (!b) { printf("wrong: %s\n", what); if (m) for (int i = 0; i < 1000; i++) { const int c = m->memory[0x7C00 + i] & 127; putchar(c < 32 ? 32 : c); if (i % 40 == 39) putchar(10); } exit(1); } }

static void run(int n) {
    while (n--) {
        m->field();
        if (m->fields % 3) continue;
        painter.show(*m, shown);
        if (m->fields % 21) continue;
        other.light = painter.light;
        other.show(*m, fresh, true);
        need(!memcmp(shown, fresh, sizeof shown), "the picture, a bit at a time");
        for (int i = 0; i < 64; i++) need(!shown[Painter::LINE * Painter::TALL + i], "it drew off the screen");
    }
}
static void type(const char* s) {
    for (; *s; s++) {
        int k = Machine::RETURN; bool shift = false;
        if (*s != '\n') need(Machine::keyFor(uint8_t(*s), k, shift), "a key for that");
        if (*s >= 'A' && *s <= 'Z') shift = false;   // Caps Lock's on
        if (shift) m->key(Machine::SHIFT, true);
        m->key(k, true); run(3);
        m->key(k, false); m->key(Machine::SHIFT, false); run(3);
    }
}
static std::string words() {                         // mode 7's
    std::string s;
    const uint32_t start = m->shown.nRows ? m->shown.rows[0].start : 0;
    for (uint32_t i = 0; i < 1000; i++) { const uint8_t c = m->memory[0x7C00 | ((start + i) & 0x3FF)] & 127; s += c < 32 ? ' ' : char(c); if (i % 40 == 39) { while (!s.empty() && s.back() == ' ') s.pop_back(); s += '\n'; } }
    return s;
}
static bool says(const char* w) { return words().find(w) != std::string::npos; }

int main() {
    m = std::make_unique<Machine>();
    run(100);
    need(says("BBC Computer 32K\n\nAcorn 1770 DFS\n\nBASIC\n\n>"), "starting");
    type("PRINT 1/3;\" \";6*7;\" \";~&BEEB\n"); run(20);
    need(says("0.333333333 42 BEEB"), "sums");
    // The cursor's where the next letter goes: just after the > at the start of its line.
    type("*FX9\nMODE 7\n");
    int r = -1;
    for (int i = 0; i < 40 && r < 0; i++) { m->field(); for (int k = 0; k < m->shown.nRows; k++) if (m->shown.rows[k].cursor != 0xFFFF) r = k; }
    need(r >= 0, "a cursor");
    memcpy(fresh, shown, sizeof shown);
    painter.show(*m, shown, true);
    { int first = 160, last = -1; const uint8_t none = shown[239 * 160]; for (int y = r * 48 / 5; y < r * 48 / 5 + 10; y++) for (int x = 4; x < 160; x++) if (shown[y * 160 + x] != none) { first = std::min(first, x); last = std::max(last, x); } need(first == 4 && last == 7, "where the cursor is"); }
    // Its clock, by its own reckoning: fifty fields to a second.
    type("T%=TIME:REPEAT UNTIL TIME>T%+100:P.\"DONE\"\n");
    run(40); need(!says("\nDONE"), "a second's too short"); run(10); need(says("\nDONE"), "a second's too long");
    type("*FX19\n"); run(5);

    // A disc.
    m->discs[0].data.assign(204800, 0); m->discs[0].data[262] = 3; m->discs[0].data[263] = 0x20;
    type("CLS\n10 PRINT \"IT CAME BACK\"\nSAVE \"ONE\"\n"); run(200);
    need(m->discs[0].changed && m->discs[0].which[0] & 1 && !memcmp(&m->discs[0].data[8], "ONE    $", 8), "saving");
    m->powerOn(); run(100);
    type("*CAT\n"); run(150); need(says("ONE"), "the catalogue");
    type("CHAIN \"ONE\"\n"); run(150); need(says("\nIT CAME BACK"), "loading");
    m->discs[0].locked = true;
    type("SAVE \"TWO\"\n"); run(150); need(says("read only") || says("protected"), "a locked disc");
    type("*DRIVE 1\n*CAT\n"); run(300); need(says("rive"), "no disc");
    need(!m->discRunning(), "the motor stops");

    // Carrying on from later comes to the same as not having stopped.
    type("MODE 2\nREPEAT GCOL0,RND(7):DRAW RND(1279),RND(1023):SOUND1,-15,RND(200),1:UNTIL0\n"); run(60);
    need(m->hertz() > 0, "a sound");
    const std::string s = m->save();
    run(50);
    const std::string memory(reinterpret_cast<char*>(m->memory), 0x8000);
    need(m->load(s), "carrying on");
    run(50);
    need(!memcmp(memory.data() + 0x3000, m->memory + 0x3000, 0x5000), "it's the same");
    need(!m->load(s.substr(1)) && !m->load(""), "it isn't one");

    // All the modes, and the arrangement that Elite has: two of them at once, by the timer.
    m->breakKey(); run(60);
    for (const char* t : {"MODE 0\n*HELP\n", "MODE 1\n*HELP\n", "MODE 3\n*HELP\n", "MODE 4\n*HELP\n", "MODE 5\n*HELP\n", "MODE 6\n*HELP\n", "MODE 7\nVDU130,157,132,141:P.\"BIG\":VDU130,157,132,141:P.\"BIG\":VDU136,145,154,158,255,146:P.\"AB\"\n"}) { painter.light = !painter.light; type(t); run(70); }

    // Anything at all.
    for (int k = 0; k < 3000; k++) {
        if (k % 100 == 0) { if (k % 300 == 0) { m->powerOn(); run(30); } for (int i = 0; i < 400; i++) { const uint32_t a = 0x3000 + rnd() % 0x5000; m->memory[a] = uint8_t(rnd()); m->touched[a >> 3] = 0; } }
        for (uint32_t i = rnd() % 6; i; i--) {
            m->cpu.left = 0;
            const uint32_t a = 0xFC00 + rnd() % 0x300;
            if (rnd() & 1) m->outside(a, uint8_t(rnd())); else m->outside(a);
            if (rnd() % 3 == 0) { m->outside(0xFE00, uint8_t(rnd() % 18)); m->outside(0xFE01, uint8_t(rnd())); }
            if (rnd() % 3 == 0) m->outside(0xFE20 + rnd() % 2, uint8_t(rnd()));
        }
        if (rnd() % 4 == 0) m->key(int(rnd() % 128), rnd() & 1);
        m->field();
        painter.show(*m, shown);
        if (k % 7 == 0) { other.light = painter.light; other.show(*m, fresh, true); }
        if (k % 50 == 0) { std::string b = m->save(); for (int i = 0; i < 6; i++) b[8 + rnd() % (b.size() - 8)] = char(rnd()); (void)m->load(b); }
    }
    puts("right");
}
