// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Somewhere on the screen to write plain words, over as many lines as they take.
#pragma once
#include "ui.h"
#include <cstdint>
#include <string>
#include <vector>

class Editor {
public:
    std::string text;
    int x = 0, y = 0, w = ui::W, h = 100;            // where it is
    size_t most = 60000;
    void set(std::string s, size_t cursor = 0);
    void place(int x, int y, int w, int h);          // and it all needs drawing
    // False if it's not for this: Esc, say, or up from the first line.
    bool key(const ui::Event& e);
    void pen(const ui::Event& e);
    void draw(bool on);                              // only what has changed
    void again();                                    // or all of it, next time
    bool changed = false;
private:
    static constexpr int MOST_LINES = 14;
    std::vector<uint32_t> lines;                     // where each begins
    size_t at = 0, from = 0;                         // the cursor, and the selection's other end
    int goal = -1, top = 0;
    uint32_t drawn[MOST_LINES] = {}; int cursors[MOST_LINES] = {};
    int line() const;
    int shown() const;
    static const Font& font();
    static int advance(uint32_t c, int x);
    uint32_t wrap(uint32_t i) const;
    void wrapAll();
    int lineOf(size_t p) const;
    size_t endOf(int l) const;
    size_t lastOn(int l) const;
    int xOf(int l, size_t p) const;
    size_t nearest(int l, int px) const;
    void replace(size_t a, size_t b, std::string_view with);
};
