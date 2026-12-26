// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A BBC's screen, for BBC BASIC: the VDU codes, PLOT and the modes, drawn in a memory of its own, and from there in four greys.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

class Vdu {
public:
    Vdu();
    bool mode(int n);                                // false if there isn't room, or there isn't one
    bool select(int width, int height, int depth);   // the nearest there is. depth: 0 to 3, for 2 to 256 colours
    int modeNow() const { return number; }
    void write(uint8_t c);
    void write(const char* s, size_t n) { while (n--) write(uint8_t(*s++)); }
    void plot(int code, int x, int y);
    bool point(int x, int y, int& colour, int& tint) const;      // false if it's off the screen
    uint32_t variable(int n) const;
    void bank(int n);                                // which is drawn on
    void showBank(int n);
    void setColour(int c, int action, bool text, bool back);     // as OS_SetColour has it
    void palette(int logical, uint32_t rgb);         // red in the lowest byte
    uint32_t paletteOf(int logical) const { return colours[logical & 255]; }
    int nearest(uint32_t rgb) const;                 // a colour number for that

    // Puts what's changed on the screen: LINE bytes to a row, two bits a dot, 240 rows. everything: all of it.
    void show(uint8_t* out, bool everything = false);
    bool changed() const { return dirty; }
    void paper(bool light) { if (light != isLight) { isLight = light; greys(); } }           // whether black is the paper's colour
    bool light() const { return isLight; }

    // The text cursor.
    int column() const { return cx - left; }
    int row() const { return cy - top; }
    int columns() const { return right - left + 1; }
    int rowsOfText() const { return bottom - top + 1; }
    bool cursorOn = true, flashOff = false;          // flashOff: it's between flashes
    bool atGraphics() const { return vdu5; }
    void moveCursor(int by);                         // along the text, for editing a line: only where it's been written
    uint8_t charAt() const;                          // what's under the cursor, or 0
    std::string words();                             // all that's on the screen, as lines of UTF-8
    bool paged = false;                              // VDU 14
    int since = 0;                                   // lines gone by since anything was asked for
    bool (*waitForShift)() = nullptr;                // for paged mode: false if it isn't to wait
    void (*bell)() = nullptr;
    void (*printed)(uint8_t) = nullptr;              // everything that's written, for *SPOOL

    static constexpr int WIDEST = 640, TALLEST = 256;

private:
    struct Mode { short w, h; uint8_t cols, rows, depth, xeig, yeig, spacing, kind; };       // kind: 0 all of 256 lines, 1 all of 240, 2 with gaps, 3 teletext
    enum { SQUEEZED, FULL, GAPS, TELETEXT };
    static const Mode MODES[];
    static int kindOf(int n);
    Mode m{};
    int number = -1;
    std::unique_ptr<uint8_t[]> memory[2];
    uint8_t* line[2][TALLEST];                       // where each is: scrolling only moves these about
    int drawing = 0, showing = 0;
    bool touched[TALLEST];
    bool dirty = false, isLight = true, margins = true;

    uint32_t colours[256];
    uint8_t shades[2][4][256];                       // for even and odd rows, and by place in a byte: ready to be put together

    // Text
    uint8_t font[256][8];
    int cx = 0, cy = 0, left = 0, right = 79, top = 0, bottom = 29;
    uint8_t fore = 7, behind = 0, foreTint = 3, behindTint = 0;
    bool vdu5 = false, off = false, cursorShape = true;
    int wasCursorRow = -1, wasCursorX = -1; bool wasCursor = false;
    uint8_t queue[10]; int queued = 0, need = 0; uint8_t code = 0;
    uint8_t letters[25][40];                         // in mode 7
    bool wide[25] = {};

    // Graphics
    int gl = 0, gr = 1279, gb = 0, gt = 1023;        // the window, in dots from the bottom left
    int ox = 0, oy = 0;
    int px[3] = {}, py[3] = {};                      // the last places, in dots, newest first
    int ex[3] = {}, ey[3] = {};                      // and as they were given, from the origin
    int gx = 0, gy = 0;
    uint8_t gFore = 7, gBehind = 0, gForeTint = 3, gBehindTint = 0, gForeHow = 0, gBehindHow = 0;
    uint8_t dots[8] = {0xAA, 0, 0, 0, 0, 0, 0, 0}; int dotAt = 0, dotLength = 8;
    int ink = 7, how = 0;                            // for what's being drawn now

    void fresh();
    void greys();
    void usualColours();
    void usualFont();
    uint8_t textInk(bool back) const;
    uint8_t graphicsInk(bool back) const;
    int most() const { return m.depth == 3 ? 255 : (1 << (1 << m.depth)) - 1; }
    uint8_t* at(int y) const { return line[drawing][y]; }
    void touch(int y) { touched[y] = true; dirty = true; }

    void put(uint8_t c);
    void cell(int col, int row, const uint8_t* bits, uint8_t f, uint8_t b);
    void newLine();
    void scroll(int l, int t, int r, int b, int dx, int dy, bool gap);
    void clearText(int l, int t, int r, int b);
    void teletext(int row);
    void back();
    void onwards();
    void run();                                      // a code with everything it needs
    void define(const uint8_t* q);
    void windows();
    void textWindow(int l, int b, int r, int t);
    void graphicsLetter(uint8_t c);

    void dot(int x, int y);
    void across(int x0, int x1, int y);
    void lineTo(int x0, int y0, int x1, int y1, int style);
    void triangle(int x0, int y0, int x1, int y1, int x2, int y2);
    void parallelogram(int x0, int y0, int x1, int y1, int x2, int y2);
    void ellipse(int x, int y, int64_t a, int b, int shear, bool filled);
    void arc(int kind, const int* x, const int* y);
    void flood(int x, int y, bool untilFore);
    void copy(int x0, int y0, int x1, int y1, int x, int y, bool move);
    void clearGraphics();
    int raw(int x, int y) const { return x < 0 || y < 0 || x >= m.w || y >= m.h ? -1 : line[drawing][m.h - 1 - y][x] & (m.depth == 2 ? 15 : 255); }
};
