// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A spreadsheet for Sheet: its cells, working them out, and reading and writing it as Excel does (.xlsx), as OpenOffice does (.ods),
// or as commas between things (.csv). Only what depends on a change is worked out again.
#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct Book {
    static constexpr int ROWS = 9999, COLUMNS = 256;
    static constexpr size_t MOST = 15000;            // cells
    enum Type : uint8_t { EMPTY, NUMBER, WORDS, TRUTH, WRONG };
    enum Wrong { DIVIDE = 1, VALUE, REFERENCE, NAME, NUMERIC, MISSING, ROUND_AND_ROUND };
    enum Format : uint8_t { PLAIN, FIXED, POUNDS, DOLLARS, EUROS, PERCENT, DATE, TIME, SCIENCE, HIDDEN };        // FIXED has commas in its thousands. A DATE's places are which way it's written
    enum Align : uint8_t { USUAL, LEFT, CENTRE, RIGHT };

    struct Look {
        uint8_t format = PLAIN, places = 2, align = USUAL; bool bold = false, slope = false, under = false;
        uint8_t shade = 0, ink = 0;                  // in colours: 0 for none, and for black
        uint8_t face = 0, size = 0;                  // in faces, and in half points. 0: the usual
        bool open = false;                           // it can be changed even when the table's locked
        uint8_t lines = 0;                           // round it. Two bits each for the top, left, bottom and right: none, thin, thick, double
        bool operator==(const Look&) const = default;
    };
    struct Area { int16_t table; uint16_t r0, r1; uint8_t c0, c1; bool one; };
    struct Op { uint8_t what, count; uint16_t at; double n; };
    struct Formula { std::vector<Op> ops; std::vector<Area> areas; std::vector<std::string> words; bool today = false; };
    struct Cell {
        std::string text;                            // words, or a formula from its = on
        double n = 0;                                // a number, a truth, or which Wrong
        Type type = EMPTY;
        Look look;
        uint8_t state = 0;                           // 0: worked out. 1: not yet. 2: being
        bool kept = false;                           // a formula with something in it that isn't known here, so its answer's the one that came with it
        std::unique_ptr<Formula> formula;
        std::string answer;                          // of a formula, if it's words
        mutable std::string shown; mutable bool fresh = false;
        bool isFormula() const { return !text.empty() && text[0] == '=' && (formula || kept); }
        const std::string& words() const { return isFormula() ? answer : text; }
        Cell copy() const;
        bool plain() const { return type == EMPTY && text.empty() && look == Look(); }
    };
    static uint32_t key(int r, int c) { return uint32_t(c) << 16 | uint32_t(r); }
    static int rowOf(uint32_t k) { return int(k & 0xFFFF); }
    static int columnOf(uint32_t k) { return int(k >> 16); }
    // A graph's numbers and words are where they are in the tables: 'Sheet 1'!$B$2:$B$9.
    struct Series { std::string values, labels, name; int32_t colour = -1; bool operator==(const Series&) const = default; };          // name: a place too, or if it isn't one, just words
    struct Graph {
        enum Kind : uint8_t { UPRIGHT, SIDEWAYS, LINES, AREAS, PIE, POINTS, KINDS };
        enum Heap : uint8_t { APART, PILED, SHARES };
        uint8_t kind = UPRIGHT, heap = APART;
        bool key = true, grid = true, marks = true, numbers = false, joined = false;                // joined: with lines, for POINTS
        double least = NAN, most = NAN;              // up the side, if it isn't for the graph to say
        std::string title, along, up;                // along: under it, whichever way it lies. up: up the side
        std::vector<Series> series;
        int r = 1, c = 1, w = 480, h = 288;          // where it is on the table elsewhere, in 96ths of an inch
        bool operator==(const Graph& g) const { return kind == g.kind && heap == g.heap && key == g.key && grid == g.grid && marks == g.marks && numbers == g.numbers && joined == g.joined && (least == g.least || (least != least && g.least != g.least)) && (most == g.most || (most != most && g.most != g.most)) && title == g.title && along == g.along && up == g.up && series == g.series && r == g.r && c == g.c && w == g.w && h == g.h; }
    };
    static constexpr size_t GRAPHS = 30, SERIES = 24;
    struct Range { int t = 0, r0 = 0, c0 = 0, r1 = 0, c1 = 0; int size() const { return (r1 - r0 + 1) * (c1 - c0 + 1); } int row(int i) const { return r0 + i / (c1 - c0 + 1); } int column(int i) const { return c0 + i % (c1 - c0 + 1); } };
    static std::vector<int32_t> colours;             // the ones that there are looks with. The first's none
    static uint8_t colour(int32_t c);
    static std::vector<std::string> faces;           // fonts, in the same way
    static uint8_t face(const std::string& name);
    static bool sized;                               // whether anything might have letters of another size
    std::string usualFace = "Calibri"; uint8_t usualSize = 22;
    // How it goes on paper. Sizes are in 20ths of a point, and the paper's the right way up whichever way the table goes on it.
    struct Paper {
        int w = 11906, h = 16838, top = 1080, right = 1008, bottom = 1080, left = 1008;
        bool wide = false, grid = false, heads = false, fit = false;            // turned round; the lines between cells; A, B, C and 1, 2, 3; all its columns on one page
        std::string over, under;                     // the top and bottom of each page, as Excel has them: &L, &C and &R, then &P, &N, &D, &A, &F
        bool operator==(const Paper&) const = default;
    };
    struct Name { std::string name, place; };
    std::vector<Name> names;                         // for places
    int named(std::string_view name) const;          // which, or -1
    static bool canName(std::string_view name);
    void rename(int which, const std::string& name); // the sums that use it too. "" takes it away
    void readAgain();                                // every formula, and works it all out
    struct Table {
        std::string name;
        std::map<uint32_t, Cell> cells;              // down each column in turn
        std::map<int, uint16_t> widths;              // in letters, times ten, where they aren't the usual
        int stillRows = 0, stillColumns = 0;         // that stay in sight
        std::vector<Graph> graphs;
        Paper paper;
        bool locked = false; std::string lockedBy;   // lockedBy: what the file says of its password, if it has one, and what it's from
        const Cell* at(int r, int c) const { auto i = cells.find(key(r, c)); return i == cells.end() ? nullptr : &i->second; }
        void size(int& rows, int& columns) const;
    };
    static constexpr int USUAL_WIDTH = 96;
    std::vector<Table> tables;                       // always at least one
    std::string lost;                                // what was in the file that can't be here
    static double today;                             // and the time, as a number of days
    static void (*breathe)();

    void fresh();                                    // one empty table
    size_t count() const;

    // What someone types, or what's in a file. Its look changes if it's a date, say, and had none.
    void enter(int t, int r, int c, std::string_view typed);
    void put(int t, int r, int c, Cell&& cell);      // as it is: a formula's been prepared. Then:
    void changed(int t, int r, int c);               // works out what depends on it
    void changedArea(int t, int r0, int c0, int r1, int c1);
    void workOut();                                  // everything
    std::string typed(const Cell& c) const;          // as it would be typed
    const std::string& show(const Cell& c) const;
    static std::string showNumber(double n, const Look& l);

    void insert(int t, bool rows, int at, int n);    // rows or columns; and n below 0 takes them away
    void addTable(const std::string& name);
    void removeTable(int t);
    void renameTable(int t, const std::string& name);
    int tableOf(std::string_view name) const;

    static int order(const Cell& a, const Cell& b);                        // for sorting: numbers, then words
    bool range(int t, std::string_view place, Range& to) const;            // t: the table it's in, if it doesn't say. False if it isn't one
    std::string placeOf(const Range& a) const;
    const Cell* in(const Range& a, int i) const { return tables[size_t(a.t)].at(a.row(i), a.column(i)); }
    std::string wordsOf(int t, const std::string& name) const;             // a series' name
    static std::string columnName(int c);
    static std::string cellName(int r, int c) { return columnName(c) + std::to_string(r + 1); }
    static std::string quoted(const std::string& name);                     // a table's, as formulas have it
    // A formula with its places moved, as when it's copied to somewhere else. Those with $ stay.
    static std::string moved(std::string_view formula, int rows, int columns);
    bool reads(int t, std::string_view formula) const;                     // whether it makes sense
    void prepare(int t, Cell& c) const;              // reads its formula, from its text

    static std::string partOf(const std::string& paper, char side);        // what a Paper has at the left, the middle or the right
    enum Kind { XLSX, ODS, CSV, OTHER };
    static Kind kindOf(const std::string& name);
    const char* read(const std::string& file, Kind kind);
    std::string write(Kind kind, uint32_t when) const;
    static double days(int y, int m, int d);         // since the end of 1899. m and d from 1
    static void date(double n, int& y, int& m, int& d);
    static bool number(std::string_view s, double& n, Look* look);         // whether it's one, or a date or a time or so on

private:
    template <class F> void everyPlace(F f);         // changes each formula and graph
    void spread(std::vector<std::pair<int, uint32_t>>& queue);
    void settleAll();
    void settle(int t, uint32_t k);
    void work(int t, Cell& c, uint32_t k);
    void tidyNames();
    const char* readXlsx(const std::string& file);
    const char* readOds(const std::string& file);
    std::string writeXlsx(uint32_t when) const;
    std::string writeOds(uint32_t when) const;
};

// The names of what can go in formulas, for the menu.
extern const char* const SHEET_FUNCTIONS;
