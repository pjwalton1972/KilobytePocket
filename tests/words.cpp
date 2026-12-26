// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Words: after any change its lines have to fall where they would if they were all done again, the screen has to look as if it
// had all been drawn again, and undoing everything has to bring back what was there.
#include "../pocket5mx/document.h"
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#define private public
#include "../pocket5mx/words.cpp"
#undef private

namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
static uint32_t now = 851537200;
uint32_t clock() { return now; }
void setClock(uint32_t) {}
static int escape = 0;                               // presses Esc now and then, so that menus and questions don't wait for ever
void keys(uint8_t c[8]) { memset(c, 0, 8); if (++escape % 4 == 0) c[2] = 0x40; }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
uint32_t ticks() { return 0; }
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static uint32_t seed = 3;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static int bad(const char* what, int i) { printf("%s after change %d\n", what, i); return 1; }

int main(int argc, char** argv) {
    if (argc > 1) seed = uint32_t(atoi(argv[1]));
    static const char* BITS[] = {"a", "word ", "\n", " ", "longerword", "\t", "\xC2\xA3", "\xE2\x82\xAC", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "the quick brown fox ", "\n\n", "\xFF"};
    static const int KEYS[] = {ui::UP, ui::DOWN, ui::LEFT, ui::RIGHT, ui::HOME, ui::END, ui::PAGEUP, ui::PAGEDOWN, ui::BACK, ui::FORWARD, ui::ENTER, ui::TAB, 'x', ' ', '*', ' ', 'q', 'i'};
    static const int DOES[] = {'b', 'i', 'u', 'l', 'e', 'r', 'j', '0', '1', '2', '3', '4', '.', ',', 'z', 'z', 'y', 'c', 'x', 'v', 'a'};
    Fat none;
    ui::settings.size = 1;
    Words w(none);
    std::string note;
    w.open(true, note);
    w.draw();
    Document start = w.doc;
    static uint8_t was[hw::LINE * hw::HEIGHT];
    for (int i = 0; i < 60000; i++) {
        ui::Event e{ui::Event::KEY};
        const Pos old[2] = {w.at, w.from};
        const uint32_t k = rnd() % 100;
        if (k < 8) { ui::clip.clear(); for (uint32_t n = rnd() % 9; n--;) ui::clip += BITS[rnd() % 12]; w.paste(); w.show(); }
        else if (k < 30) { e.ctrl = true; e.key = DOES[rnd() % 21]; w.key(e); }
        else if (k < 32) { e.key = rnd() % 2 ? ui::DO_BIGGER : ui::DO_SMALLER; w.key(e); }
        else if (k < 36) { e.kind = rnd() % 3 ? ui::Event::MOVE : ui::Event::PEN; e.x = int(rnd() % 640); e.y = int(rnd() % 200) + 24; w.pen(e); }
        else { e.key = KEYS[rnd() % 18]; e.shift = rnd() % 3 == 0; e.ctrl = rnd() % 5 == 0 && e.key >= ui::UP; w.key(e); }
        if (w.doc.size() > 6000) { e = {ui::Event::KEY}; e.ctrl = true; e.key = 'a'; w.key(e); e = {ui::Event::KEY}; e.key = ui::BACK; w.key(e); }
        if (w.doc.paras.empty() || w.set.size() != w.doc.paras.size()) return bad("a paragraph's been lost", i);
        for (auto& p : w.doc.paras) if (p.text.size() != p.marks.size()) return bad("the marks are wrong", i);
        for (const Pos& p : {w.at, w.from}) if (p.p < 0 || p.p >= w.paras() || p.i > w.para(p.p).text.size() || (p.i < w.para(p.p).text.size() && (uint8_t(w.para(p.p).text[p.i]) & 0xC0) == 0x80)) { printf("(%d, %u; key %x %d %d; was %d, %u to %d, %u) ", p.p, p.i, unsigned(e.key), e.ctrl, e.shift, old[0].p, old[0].i, old[1].p, old[1].i); return bad("the cursor's lost", i); }
        const auto set = w.set;
        for (int n = 0; n < w.paras(); n++) w.setOne(n);
        if (set != w.set) return bad("the lines are wrong", i);
        if (i % 5 == 0) {
            memcpy(was, hw::dots, sizeof was);
            w.barAt = -1; w.forget(); w.show(false);
            for (int y = 26; y < 219; y++) if (memcmp(was + y * hw::LINE, hw::dots + y * hw::LINE, hw::LINE)) { int x = 0; while (was[y * hw::LINE + x] == hw::dots[y * hw::LINE + x]) x++; printf("(at %d, %d; key %x %d) ", x * 4, y, unsigned(e.key), e.ctrl); if (FILE* f = fopen("/tmp/w.ppm", "wb")) { fprintf(f, "P6 640 480 255\n"); for (const uint8_t* b : {was, hw::dots}) for (int d = 0; d < 640 * 240; d++) { const char c = char(255 - (b[d / 4] >> (d & 3) * 2 & 3) * 80); fputc(c, f); fputc(c, f); fputc(c, f); } fclose(f); } return bad("the screen's wrong", i); }
        }
        if (i % 31 == 0) {
            const auto now = w.doc.paras;
            size_t n = 0;
            if (w.past.size() < 200) {
                for (; !w.past.empty(); n++) w.turn(w.past, w.future);
                if (w.doc.paras != start.paras) return bad("undoing it all is wrong", i);
                while (n--) w.turn(w.future, w.past);
                if (w.doc.paras != now) return bad("doing it all again is wrong", i);
            }
            w.past.clear(); w.future.clear(); w.pastSize = 0; w.together = false;
            start = w.doc;
            w.show();
        }
    }
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    puts("words fall in the right places");
}
