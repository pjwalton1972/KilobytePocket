// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sheet: after any change the screen has to look as if it had all been drawn again, everything has to be worked out as it would be
// from the start, and undoing it all has to bring back what was there.
#include "../pocket5mx/book.h"
#include "../pocket5mx/document.h"
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#define private public
#include "../pocket5mx/sheet.cpp"
#undef private

namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
uint32_t clock() { return 851537200; }
void setClock(uint32_t) {}
static uint32_t count = 0;                           // Esc or Enter now and then, so that menus and questions don't wait for ever
void keys(uint8_t c[8]) { memset(c, 0, 8); if (++count % 4 == 0) c[count % 5 ? 2 : 3] = count % 5 ? 0x40 : 0x01; }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
uint32_t ticks() { return 0; }
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static uint32_t seed = 3;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::string all(const Book& b) { std::string s; for (auto& n : b.names) s += n.name + "=" + n.place + "\n"; for (auto& t : b.tables) { s += "[" + t.name + "]"; for (auto& [k, c] : t.cells) s += Book::cellName(Book::rowOf(k), Book::columnOf(k)) + " " + b.typed(c) + "=" + b.show(c) + "," + std::to_string(c.look.format * 1000 + c.look.places * 100 + c.look.align * 4 + c.look.bold * 2 + c.look.slope) + "/" + std::to_string(c.look.shade + c.look.ink * 256 + c.look.under * 65536) + "/" + std::to_string(c.look.size * 256 + c.look.face * 2 + c.look.open) + "/" + std::to_string(c.look.lines) + "\n"; for (auto& g : t.graphs) { s += "graph " + std::to_string(g.kind * 100 + g.heap * 10 + g.key) + g.title + g.up; for (auto& e : g.series) s += "|" + e.values + "|" + e.labels + "|" + e.name; s += "\n"; } } return s; }

int main(int argc, char** argv) {
    if (argc > 1) seed = uint32_t(atoi(argv[1]));
    static const char* SOME[] = {"1", "2.5", "hello", "a long piece of text that goes over", "=A1+B2", "=sum(a1:b9)", "=IF(B3>2,A2,\"no", "\u00a3" "4.50", "25/12/2026", "12%", "=$A$1+B$2", "=1/0", "123456789012", "0.123456789", "=nope(", "'5", ""};
    static const int KEYS[] = {ui::UP, ui::DOWN, ui::LEFT, ui::RIGHT, ui::HOME, ui::END, ui::PAGEUP, ui::PAGEDOWN, ui::BACK, ui::ENTER, ui::TAB, ui::ESC, '=', '3', ',', '+', 'x'};
    Fat none;
    ui::settings.size = 1;
    Sheet w(none);
    std::string note;
    w.load(true, note);
    w.draw();
    std::string start = all(w.book);
    static uint8_t was[hw::LINE * hw::HEIGHT];
    for (int i = 0; i < 25000; i++) {
        ui::Event e{ui::Event::KEY};
        const uint32_t k = rnd() % 100;
        auto bad = [&](const char* what) {
            printf("%s after change %d, key %x %d%d\n", what, i, unsigned(e.key), e.ctrl, e.shift);
            if (FILE* f = fopen("/tmp/w.ppm", "wb")) { fprintf(f, "P6 640 480 255\n"); for (const uint8_t* b : {was, hw::dots}) for (int d = 0; d < 640 * 240; d++) { const char c = char(255 - (b[d / 4] >> (d & 3) * 2 & 3) * 80); fputc(c, f); fputc(c, f); fputc(c, f); } fclose(f); }
            return 1;
        };
        if (k < 25) { for (const char* s = SOME[rnd() % 17]; *s;) { const std::string_view v(s); size_t n = 0; e.key = int(ui::next(v, n)); w.key(e); s += n; } e.key = rnd() % 2 ? ui::ENTER : ui::TAB; w.key(e); }
        else if (k < 40) { e.ctrl = true; static const char C[] = "bilerzzy01234.,tdcxva"; e.key = C[rnd() % 21]; w.key(e); }
        else if (k < 43) { e.key = rnd() % 2 ? ui::DO_BIGGER : ui::DO_SMALLER; w.key(e); }
        else if (k < 50) { static const int D[] = {Sheet::ROWS_IN, Sheet::ROWS_OUT, Sheet::COLS_IN, Sheet::COLS_OUT, Sheet::WIDER, Sheet::NARROWER, Sheet::FIT, Sheet::STILL, Sheet::SORT_UP, Sheet::SORT_DOWN, Sheet::ACROSS, Sheet::NEXT_TABLE, Sheet::NEW_TABLE, Sheet::DELETE_TABLE}; if (w.typing) w.stop(); e.key = D[rnd() % 14]; w.key(e); }
        else if (k < 54) { if (w.typing) w.stop(); const uint32_t q = rnd() % 11; if (q > 9) Book::sized = true; e.key = q == 5 ? Sheet::DATES + int(rnd() % 5) : q == 6 ? Sheet::FORMAT + int(rnd() % 10) : q == 7 ? int(Sheet::SORT_BY) : q == 8 ? int(rnd() % 2 ? Sheet::LOCK : Sheet::LET_OUT) : q == 9 ? int(Sheet::NAMES) : q == 10 ? int(rnd() % 2 ? Sheet::SIZE_ : Sheet::FONT_) : q == 0 ? int(Sheet::GRAPH) : q == 1 ? int(Sheet::UNDER) : q == 2 ? Sheet::SHADES + int(rnd() % 8) : q == 3 ? Sheet::INKS + int(rnd() % 3) : Sheet::EDGE + int(rnd() % 8); if (e.key == Sheet::GRAPH && w.allGraphs().size() > 5) for (auto& t : w.book.tables) { t.graphs.clear(); w.past.clear(); w.future.clear(); w.forgotten = true; } w.key(e); }
        else if (k < 58) { e.kind = rnd() % 3 ? ui::Event::MOVE : rnd() % 4 ? ui::Event::PEN : ui::Event::UP; e.x = int(rnd() % 640); e.y = int(rnd() % 240); w.pen(e); }
        else { e.key = KEYS[rnd() % 17]; e.shift = rnd() % 3 == 0; e.ctrl = rnd() % 5 == 0 && e.key >= ui::UP; w.key(e); }
        w.done = false;
        if (w.book.count() > 400) { if (w.typing) w.stop(); for (auto& t : w.book.tables) t.locked = false; w.at = {0, 0}; w.from = {Book::ROWS - 1, Book::COLUMNS - 1}; w.clear(); while (w.book.tables.size() > 3) { w.book.removeTable(int(w.book.tables.size()) - 1); w.tab = 0; } w.past.clear(); w.future.clear(); w.forgotten = true; w.draw(); }
        if (i % 50 == 0) for (auto& t : w.book.tables) t.locked = false;       // or it'd stay so for nearly all of it
        if (w.tab < 0 || w.tab >= int(w.book.tables.size()) || w.at.r < 0 || w.at.c < 0 || w.at.r >= Book::ROWS || w.at.c >= Book::COLUMNS) return bad("it's off the edge");
        const std::string now = all(w.book);
        w.book.workOut();
        if (all(w.book) != now && now.find("#CIRCULAR") == std::string::npos) { for (int q = 0; q < 2; q++) if (FILE* f = fopen(q ? "/tmp/two" : "/tmp/one", "w")) { fputs((q ? all(w.book) : now).c_str(), f); fclose(f); } return bad("it wasn't all worked out"); }
        if (all(w.book) != now) w.draw();            // (which of the cells in a ring says so depends on where it began)
        if (i % 3 == 0) {
            memcpy(was, hw::dots, sizeof was);
            w.draw();
            for (int y = 0; y < 240; y++) if (memcmp(was + y * hw::LINE, hw::dots + y * hw::LINE, hw::LINE)) { int x = 0; while (was[y * hw::LINE + x] == hw::dots[y * hw::LINE + x]) x++; printf("(at %d, %d) ", x * 4, y); return bad("the screen's wrong"); }
        }
        if (i % 13 == 0) {
            if (w.typing) w.stop();
            const std::string n = all(w.book);
            size_t d = 0;
            for (; !w.past.empty(); d++) w.turn(w.past, w.future);
            if (!w.forgotten && all(w.book) != start && start.find("#CIRCULAR") == std::string::npos) { if (FILE* f = fopen("/tmp/one", "w")) { fputs(start.c_str(), f); fclose(f); } if (FILE* f = fopen("/tmp/two", "w")) { fputs(all(w.book).c_str(), f); fclose(f); } return bad("undoing it all is wrong"); }
            while (d--) w.turn(w.future, w.past);
            if (all(w.book) != n) return bad("doing it all again is wrong");
            w.past.clear(); w.future.clear(); w.forgotten = false;
            start = n;
        }
    }
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    puts("sheets hold together");
}
