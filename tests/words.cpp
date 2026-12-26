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

// One of the things that the pages for choosing looks do.
static void some(Words& w) {
    static const char* const FONTS[] = {"Arial", "Times New Roman", "Courier New", "Calibri"};
    static const int32_t COLOURS[] = {D::AUTO, 0xFF0000, 0xFFFFFF, 0xFFFF00, 0x000000, 0x808080, 0xD9D9D9};
    const int16_t n = int16_t(rnd() % 1200);
    switch (rnd() % 19) {
        case 0: { const uint8_t f = w.doc.addFont(FONTS[rnd() % 4]); w.ink([&](D::Ink& k) { k.font = f; }); break; }
        case 1: w.ink([&](D::Ink& k) { k.size = uint16_t(16 + rnd() % (rnd() % 8 ? 30 : 128)); }); break;
        case 2: { const int32_t c = COLOURS[rnd() % 7]; const bool b = rnd() % 2; w.ink([&](D::Ink& k) { (b ? k.behind : k.colour) = c; }); break; }
        case 3: w.mark(rnd() % 2 ? D::RAISED : D::LOWERED); break;
        case 4: w.shape([&](D::Para& p) { p.own.left = n; }); break;
        case 5: w.shape([&](D::Para& p) { p.own.first = int16_t(n - 600); p.own.right = int16_t(n / 2); }); break;
        case 6: w.shape([&](D::Para& p) { p.own.before = int16_t(n / 4); p.own.after = int16_t(n / 7); }); break;
        case 7: { const uint8_t r = uint8_t(rnd() % 3); w.shape([&](D::Para& p) { p.own.line = r ? int16_t(n / 2 + 40) : int16_t(240 + n / 5); p.own.rule = r; }); break; }
        case 8: { const uint8_t t = w.doc.addTabs(n % 5 ? std::vector<D::Tab>{{int16_t(n + 500), uint8_t(rnd() % 4), n % 2 ? '.' : char(0)}, {int16_t(n + 2500), uint8_t(rnd() % 4), 0}} : std::vector<D::Tab>{}); w.shape([&](D::Para& p) { p.own.tabs = t; }); break; }
        case 9: { D::Border b; for (auto& s : b.side) if (rnd() % 3) s = {uint8_t(1 + rnd() % 4), uint8_t(4 + rnd() % 20), 1, D::AUTO}; const uint8_t k = w.doc.addBorder(b); w.shape([&](D::Para& p) { p.own.border = k; }); break; }
        case 10: { const int32_t c = COLOURS[rnd() % 7]; w.shape([&](D::Para& p) { p.own.shade = c; }); break; }
        case 16: case 17: {                          // a table or a picture
            auto o = std::make_shared<D::Object>();
            if (rnd() % 2) {
                const int c = int(1 + rnd() % 4), rows = int(1 + rnd() % (rnd() % 4 ? 5 : 40));
                for (int i = 0; i < c; i++) o->table.widths.push_back(uint16_t(400 + rnd() % 3000));
                D::Cell e; e.paras.emplace_back();
                if (w.paras() < 40 && rnd() % 2) e.paras = {w.para(int(rnd()) & 0 ? 0 : 0)};
                e.paras[0].object = nullptr; if (e.paras[0].text.size() > 200) { e.paras[0].text.clear(); e.paras[0].marks.clear(); }
                o->table.rows.assign(size_t(rows), std::vector<D::Cell>(size_t(c), e));
                o->table.lines = rnd() % 3;
                for (int i = 0; i < 6; i++) { if (rnd() % 3 == 0) Words::addColumn(o->table, int(rnd() % (o->table.widths.size() + 1))); else if (rnd() % 2) Words::addRow(o->table, int(rnd() % o->table.rows.size())); else if (o->table.widths.size() > 1) Words::dropColumn(o->table, int(rnd() % o->table.widths.size())); }
                for (auto& row : o->table.rows) { size_t k = 0; for (auto& q : row) k += q.span; if (k != o->table.widths.size()) { puts("a table's come apart"); exit(1); } }
            } else {
                const int a = int(4 + rnd() % 300), b = int(1 + rnd() % 300);
                std::vector<uint8_t> d(size_t((a + 3) / 4 * b), 0x1B);
                o->picture = {rnd() % 5 ? picture::png(d.data(), a, b, (a + 3) / 4) : "no", "png", int(100 + rnd() % 9000), int(100 + rnd() % 9000)};
            }
            w.place(o, w.para(w.at.p).object && rnd() % 2);
            break;
        }
        case 18: if (w.para(w.at.p).object) w.openObject(); break;
        case 13: {                                   // changing some words everywhere
            static const char* const W[] = {"word", "a", "quick", "WW", "colour"};
            w.sought = W[rnd() % 5]; w.instead = rnd() % 3 ? W[rnd() % 5] : ""; w.whole = rnd() % 2; w.same = rnd() % 2;
            const Pos f = w.low();
            if (!w.seek(f, false)) break;
            const int p = w.at.p, many = w.paras() - p;
            w.begin(p, many);
            do w.swapFor(w.instead); while (w.seek(w.at, false));
            w.ended(many); w.from = w.at;
            break;
        }
        case 14: if (w.mistake(w.low())) { const std::string x = w.para(w.at.p).text.substr(w.low().i, w.high().i - w.low().i); if (rnd() % 4 == 0) { spell::ignore(x); w.forget(); } } break;
        case 15: { ui::settings.spelling = rnd() % 4 != 0; w.forget(); break; }
        case 11: if (w.doc.styles.size() < 12) { w.beginStyles(); D::Style s; s.name = "S" + std::to_string(w.doc.styles.size()); s.based = uint8_t(rnd() % w.doc.styles.size()); s.own.on = uint8_t(rnd() % 8); s.own.ink.size = uint16_t(18 + rnd() % 20); w.doc.styles.push_back(s); w.restyled(); } w.kind(int(rnd() % w.doc.styles.size())); break;
        default: { w.beginStyles(); D::Style& s = w.doc.styles[rnd() % w.doc.styles.size()]; s.own.on ^= uint8_t(1 << rnd() % 3); s.own.shape.left = int16_t(n / 3); w.restyled(); }
    }
    w.goal = -1;
    w.show();
}

int main(int argc, char** argv) {
    if (argc > 1) seed = uint32_t(atoi(argv[1]));
    static const char* BITS[] = {"a", "word ", "\n", " ", "longerword", "\t", "\xC2\xA3", "\xE2\x82\xAC", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "the quick brown fox ", "\n\n", "\xFF"};
    static const int KEYS[] = {ui::UP, ui::DOWN, ui::LEFT, ui::RIGHT, ui::HOME, ui::END, ui::PAGEUP, ui::PAGEDOWN, ui::BACK, ui::FORWARD, ui::ENTER, ui::TAB, 'x', ' ', '*', ' ', 'q', 'i'};
    static const int DOES[] = {'b', 'i', 'u', 'l', 'e', 'r', 'j', '0', '1', '2', '3', '4', '.', ',', 'z', 'z', 'y', 'c', 'x', 'v', 'a'};
    Fat none;
    ui::settings.size = ui::settings.spelling = 1;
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
        else if (k < 31) some(w);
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
            w.barAt = -1; w.forget(); w.refit(); w.show(false);
            for (int y = 26; y < 219; y++) if (memcmp(was + y * hw::LINE, hw::dots + y * hw::LINE, hw::LINE)) { int x = 0; while (was[y * hw::LINE + x] == hw::dots[y * hw::LINE + x]) x++; printf("(at %d, %d; key %x %d) ", x * 4, y, unsigned(e.key), e.ctrl); if (FILE* f = fopen("/tmp/w.ppm", "wb")) { fprintf(f, "P6 640 480 255\n"); for (const uint8_t* b : {was, hw::dots}) for (int d = 0; d < 640 * 240; d++) { const char c = char(255 - (b[d / 4] >> (d & 3) * 2 & 3) * 80); fputc(c, f); fputc(c, f); fputc(c, f); } fclose(f); } return bad("the screen's wrong", i); }
        }
        if (i % 31 == 0) {
            const auto now = w.doc.paras;
            const auto styles = w.doc.styles;
            size_t n = 0;
            if (w.past.size() < 200) {
                for (; !w.past.empty(); n++) w.turn(w.past, w.future);
                if (w.doc.paras != start.paras || !(w.doc.styles == start.styles)) return bad("undoing it all is wrong", i);
                while (n--) w.turn(w.future, w.past);
                if (w.doc.paras != now || !(w.doc.styles == styles)) return bad("doing it all again is wrong", i);
            }
            w.past.clear(); w.future.clear(); w.pastSize = 0; w.together = false;
            start = w.doc;
            w.show();
        }
    }
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    puts("words fall in the right places");
}
