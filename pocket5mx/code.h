// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Somewhere to write a program: letters all of one width, lines that go off the side rather than wrapping, and any number of changes to undo.
#pragma once
#include "ui.h"
#include <cstdint>
#include <string>
#include <vector>

class CodeEditor {
public:
    static constexpr size_t MOST = 400000;
    std::string text;
    size_t at = 0, from = 0;                         // the cursor, and the selection's other end
    bool changed = false;
    std::vector<int> marks;                          // lines that have been marked, in order: they move as lines come and go
    int here = -1;                                   // one to show in black
    bool marked(int l) const;
    void mark(int l);                                // or takes it off again
    int size = 0;                                    // which of the terminal's four letters
    void set(std::string s, size_t cursor = 0);
    void place(int top, int bottom);                 // where on the screen, right across it
    bool key(const ui::Event& e);                    // false if it's not for this
    void pen(const ui::Event& e);
    void middle();                                   // moves so that the cursor's line has some either side of it
    void draw();                                     // only what's changed
    void again() { for (Row& r : drawn) r.check = 1; }
    int line() const { return lineOf(at); }          // both from 0
    int column() const { return columnOf(line(), at); }
    int count() const { return int(lines.size()); }
    void go(int line, int column);                   // column: in bytes
    void go(size_t p) { at = from = std::min(p, text.size()); goal = -1; }
    void undo(bool back = true);                     // or does it again
    void put(std::string_view s) { replace(std::min(at, from), std::max(at, from), s); }
    std::string chosen() const { return text.substr(std::min(at, from), std::max(at, from) - std::min(at, from)); }
    // From after the cursor, and then from the start. Chooses it if it's there.
    bool find(const std::string& what, bool fromHere = false);
private:
    struct Row { uint32_t check = 1; };
    struct Change { size_t at; std::string was, is; bool typing; };
    std::vector<uint32_t> lines{0};                  // where each begins
    std::vector<uint8_t> inside{0};                  // what each begins in the middle of: 1 for a { comment, and 2 for a (* one
    std::vector<Change> changes;
    size_t undone = 0, kept = 0;                     // how many of those are undone; and how much they come to
    int top = 0, left = 0, goal = -1, y0 = 24, y1 = 220;
    Row drawn[32];
    void cell(int& w, int& h) const;
    int lineOf(size_t p) const;
    size_t endOf(int l) const { return size_t(l) + 1 < lines.size() ? lines[size_t(l) + 1] - 1 : text.size(); }
    int columnOf(int l, size_t p) const;
    size_t nearest(int l, int column) const;
    void replace(size_t a, size_t b, std::string_view with, bool typing = false);
    void change(size_t a, size_t b, std::string_view with);
    uint8_t read(int l, uint8_t in, std::vector<uint8_t>* looks) const;
    void readFrom(int l, int to);
};
