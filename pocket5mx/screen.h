// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A terminal's screen: what xterm does that programs like vim, nano, htop, less and tmux need, in letters of four sizes.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class Screen {
public:
    static constexpr int SIZES = 4, WIDEST = 80, TALLEST = 24, KEPT = 300;
    Screen() { size(0); }
    void size(int n);                                // one of the four, keeping what fits
    int columns() const { return cols; }
    int rows() const { return lines; }
    int which() const { return kind; }
    void reset();
    void write(std::string_view s);
    std::string reply;                               // what it has to say to the other end
    bool arrowsAreApp = false, pasteIsMarked = false;
    void draw(bool cursor);                          // only what has changed
    void redraw() { fresh = true; }
    bool look(int by);                               // back at what has gone off the top: false if it was already as far as it goes
    void now() { if (back) { back = 0; } }
    bool looking() const { return back != 0; }
    std::string text() const;
    // One letter on its own, in one of the four sizes, for anything else that needs them all the same width.
    enum { BOLD = 1, DIM = 2, UNDER = 4, REVERSE = 8, TINT = 16, HIDDEN = 32, BLACK = 64 };
    static void letterSize(int size, int& w, int& h);
    static void drawLetter(int size, int px, int py, uint16_t c, uint8_t a, bool cursor = false) { drawCell(size, px, py, {c, a}, cursor); }

private:
    struct Cell { uint16_t c = ' '; uint8_t a = 0; bool operator==(const Cell& o) const { return c == o.c && a == o.a; } };
    int kind = 0, cols = 80, lines = 24;
    std::vector<Cell> cells, other, shown, gone;     // now; the one that full-screen programs leave be; what's drawn; what went off the top
    size_t goneAt = 0, goneRows = 0;
    int x = 0, y = 0, top = 0, bottom = 23, savedX = 0, savedY = 0, back = 0;
    int drawnX = -1, drawnY = -1;
    uint8_t a = 0, savedA = 0;
    bool full = false, wrap = true, waiting = false, insert = false, visible = true, fresh = true, origin = false, lineDrawing[2] = {}, savedLines = false;
    int charset = 0;
    std::vector<bool> tabs;
    int state = 0; char mark = 0, between = 0;
    std::vector<int> args; bool some = false;
    uint32_t code = 0; int more = 0;
    uint32_t last = ' ';
    Cell* row(int n) { return &cells[size_t(n * cols)]; }
    Cell blank() const { Cell c; c.a = a & TINT; return c; }
    void put(uint32_t c);
    void control(uint8_t c);
    void escape(uint8_t c);
    void command(uint8_t c);
    void modes(bool on);
    void colours();
    void feedLine();
    void up(int from, int to, int n);
    void down(int from, int to, int n);
    void clear(int from, int to);
    void swap(bool alternate);
    int arg(size_t n, int usual) const { return n < args.size() && args[n] ? args[n] : usual; }
    static void drawCell(int kind, int px, int py, Cell c, bool cursor);
};
