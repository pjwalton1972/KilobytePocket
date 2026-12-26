// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sheet's sums and files. book: tries them. book IN OUT: turns one file into another. book show IN: what's in one. book make OUT: a sample.
#include "../pocket5mx/book.h"
#include "../pocket5mx/zip.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

static uint32_t seed = 5;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::string load(const char* n) { std::ifstream f(n, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static int bad = 0;
static void is(const char* what, const std::string& got, const std::string& want) { if (got != want) { printf("%s: %s, not %s\n", what, got.c_str(), want.c_str()); bad++; } }
static bool at(const char* s, int& r, int& c) { c = 0; while (*s >= 'A' && *s <= 'Z') c = c * 26 + *s++ - 'A' + 1; c--; r = atoi(s) - 1; return true; }
static void set(Book& b, const char* where, const char* v, int t = 0) { int r, c; at(where, r, c); b.enter(t, r, c, v); b.changed(t, r, c); }
static std::string get(const Book& b, const char* where, int t = 0) { int r, c; at(where, r, c); const Book::Cell* x = b.tables[size_t(t)].at(r, c); return x ? b.show(*x) : ""; }
static std::string raw(const Book& b, const char* where, int t = 0) { int r, c; at(where, r, c); const Book::Cell* x = b.tables[size_t(t)].at(r, c); return x ? b.typed(*x) : ""; }

static const char* const SOME[] = {"1", "2.5", "-3", "hello", "=A1+B2", "=SUM(A1:C9)", "=IF(B3>2,A2,\"no\")", "=C1*2%", "\xC2\xA3" "4.50", "25/12/2026", "12%", "=AVERAGE(B1:B20)", "=A3&\" \"&B4", "", "TRUE", "=Other!A1*2", "=$A$1+B$2", "=VLOOKUP(A1,A1:C9,2,FALSE)", "=D5", "=SUM(D1:D30)/COUNT(A1:D30)", "it's <a> & \"b\"", "  two  spaces ", "=1/0", "10:30", "1,234.5", "=ROUND(C3/3,2)"};
static Book some(int n) {
    Book b;
    b.fresh(); b.addTable("Other");
    for (int i = 0; i < n; i++) b.enter(int(rnd() % 2), int(rnd() % 30), int(rnd() % 6), SOME[rnd() % 26]);
    for (int i = 0; i < 10; i++) { Book::Cell* c = nullptr; for (auto& [k, x] : b.tables[0].cells) if (!(rnd() % 5)) c = &x; if (c) { c->look.bold = rnd() & 1; c->look.slope = rnd() & 1; c->look.align = uint8_t(rnd() % 4); c->look.under = rnd() & 1; if (rnd() & 1) c->look.shade = Book::colour(int32_t(rnd() % 3 * 0x402010 + 0x203040)); if (rnd() & 1) c->look.ink = Book::colour(0x800000); c->look.lines = uint8_t(rnd()); c->look.open = rnd() & 1; if (rnd() & 1) c->look.size = uint8_t(24 + rnd() % 30); if (rnd() & 1) c->look.face = Book::face(rnd() & 1 ? "Arial" : "Times & \"New\" Roman"); if (c->type == Book::NUMBER && rnd() & 1) { c->look.format = uint8_t(rnd() & 1 ? Book::DATE : rnd() & 1 ? Book::SCIENCE : Book::HIDDEN); c->look.places = uint8_t(c->look.format == Book::HIDDEN ? 0 : rnd() % 5); c->fresh = false; } } }
    if (rnd() & 1) b.usualFace = "Verdana"; if (rnd() & 1) b.usualSize = 21;
    if (rnd() & 1) b.names.push_back({"Rate", "Sheet1!$B$2"}); if (rnd() & 1) { b.names.push_back({"All_of.it", "Other!$A$1:$C$9"}); b.enter(0, 40, 0, "=SUM(all_of.it)+1"); }
    for (auto& t : b.tables) { Book::Paper& p = t.paper; t.locked = rnd() & 1; if (rnd() & 1) { p.wide = rnd() & 1; p.grid = rnd() & 1; p.heads = rnd() & 1; p.fit = rnd() & 1; p.left = 567; p.top = 1134; if (rnd() & 1) { p.w = 8391; p.h = 11906; } if (rnd() & 1) p.over = "&LSales && more&C&A&RTop"; if (rnd() & 1) p.under = "&CPage &P of &N"; } }
    b.tables[0].widths[1] = 155; b.tables[0].stillRows = 1;
    for (uint32_t i = rnd() % 4; i--;) {
        Book::Graph g;
        g.kind = uint8_t(rnd() % Book::Graph::KINDS); g.key = rnd() & 1; g.r = int(rnd() % 40); g.c = int(rnd() % 8);
        const bool pie = g.kind == Book::Graph::PIE, points = g.kind == Book::Graph::POINTS, marks = points || g.kind == Book::Graph::LINES;
        if (!pie && !points) g.heap = uint8_t(rnd() % 3);
        if (!pie) { g.grid = rnd() & 1; if (rnd() & 1) g.least = -5; if (rnd() & 1) g.most = 12.5; if (rnd() & 1) g.along = "Along <it>"; if (rnd() & 1) g.up = "Up & up"; } else g.grid = false;
        if (marks) g.marks = rnd() & 1;
        g.joined = points && rnd() & 1; g.numbers = rnd() & 1;
        if (points && !g.joined) g.marks = true;
        if (rnd() & 1) g.title = "Sales \"this\" year";
        const std::string t = rnd() & 1 ? "Sheet1" : "Other";
        for (uint32_t k = 1 + rnd() % 3; k--;) { Book::Series e; e.values = t + "!$B$2:$B$9"; e.labels = points || rnd() & 1 ? t + "!$A$2:$A$9" : ""; if (rnd() & 1) e.name = rnd() & 1 ? t + "!$B$1" : "just words"; if (!(points && !g.joined) && rnd() & 1) e.colour = 0x4080C0; g.series.push_back(e); }
        for (auto& e : g.series) if (!points) e.labels = g.series[0].labels;
        b.tables[rnd() & 1].graphs.push_back(g);
    }
    b.workOut();
    return b;
}
static std::string all(const Book& b, bool looks = true) {
    std::string s = b.usualFace + " " + std::to_string(b.usualSize) + "\n";
    for (auto& n : b.names) s += n.name + " is " + n.place + "\n";
    for (auto& t : b.tables) {
        s += "[" + t.name + "] " + std::to_string(t.stillRows) + "/" + std::to_string(t.stillColumns);
        for (auto& [c, w] : t.widths) s += " " + std::to_string(c) + "=" + std::to_string(w);
        auto near = [](int v) { return std::to_string((v + 7) / 15); };              // it's written in centimetres, or inches
        const Book::Paper& p = t.paper;
        s += std::string(t.locked ? " locked" : "") + t.lockedBy + " on " + std::to_string(p.w) + "x" + std::to_string(p.h) + " " + near(p.top) + "," + near(p.left) + "," + near(p.right) + "," + near(p.bottom) + (p.wide ? "w" : "") + (p.grid ? "g" : "") + (p.heads ? "h" : "") + (p.fit ? "f" : "") + " " + p.over + "|" + p.under + "\n";
        for (auto& [k, c] : t.cells) { s += Book::cellName(Book::rowOf(k), Book::columnOf(k)) + " " + b.typed(c) + " -> " + b.show(c); if (looks) s += " {" + std::to_string(c.look.format) + "." + (c.look.format ? std::to_string(c.look.places) : "") + (c.look.open ? "o" : "") + Book::faces[c.look.face] + std::to_string(c.look.size) + (c.look.bold ? "b" : "") + (c.look.slope ? "i" : "") + std::to_string(c.look.align) + (c.look.under ? "u" : "") + " " + std::to_string(Book::colours[c.look.shade]) + " " + std::to_string(Book::colours[c.look.ink]) + " " + std::to_string(c.look.lines) + "}"; s += "\n"; }
        for (auto& g : t.graphs) {
            s += "graph " + std::to_string(g.kind) + std::to_string(g.heap) + (g.key ? "k" : "") + (g.grid ? "g" : "") + (g.marks ? "m" : "") + (g.numbers ? "n" : "") + (g.joined ? "j" : "") + " " + std::to_string(g.least) + ".." + std::to_string(g.most) + " \"" + g.title + "|" + g.along + "|" + g.up + "\" at " + Book::cellName(g.r, g.c) + " " + std::to_string(g.w) + "x" + std::to_string(g.h) + "\n";
            for (auto& e : g.series) s += "  " + e.values + " by " + e.labels + " called " + e.name + " in " + std::to_string(e.colour) + "\n";
        }
    }
    return s;
}

int main(int argc, char** argv) {
    Book::today = 46381.5;
    if (argc == 3) {
        if (!strcmp(argv[1], "make")) { std::ofstream(argv[2], std::ios::binary) << some(120).write(Book::kindOf(argv[2]), 0x5D995000); return 0; }
        const bool show = !strcmp(argv[1], "show");
        const char* in = show ? argv[2] : argv[1];
        Book b;
        if (const char* why = b.read(load(in), Book::kindOf(in))) { puts(why); return 1; }
        if (show) printf("lost: %s\n%s", b.lost.c_str(), all(b).c_str()); else std::ofstream(argv[2], std::ios::binary) << b.write(Book::kindOf(argv[2]), 0x5D995000);
        return 0;
    }
    {
        Book b; b.fresh();
        set(b, "A1", "10"); set(b, "A2", "20"); set(b, "A3", "x"); set(b, "A4", "30");
        struct { const char *f, *want; } T[] = {
            {"=SUM(A1:A4)", "60"}, {"=average(a1:a4)", "20"}, {"=1+2*3^2", "19"}, {"=-2^2", "4"}, {"=2^3^2", "64"}, {"=(1+2)*3", "9"}, {"=10%", "0.1"}, {"=50%*A1", "5"}, {"=\"a\"&1+1", "a2"}, {"=A3&A1", "x10"},
            {"=VAR(A1,A2)", "50"}, {"=VARP(A1,A2)", "25"}, {"=STDEVP(1,5)", "2"}, {"=SUMSQ(3,4)", "25"}, {"=MODE(1,2,2,3)", "2"}, {"=GCD(12,18)", "6"}, {"=LCM(4,6)", "12"}, {"=ROUND(NPV(10%,-100,60,70),2)", "11.27"}, {"=ROUND(RATE(12,-10,100),5)", "0.02923"}, {"=ROUND(NPER(1%,-10,100),3)", "10.589"},
            {"=COUNTIFS(A1:A4,\">10\",A1:A4,\"<30\")", "1"}, {"=SUMIFS(A1:A4,A1:A4,\">10\")", "50"}, {"=XLOOKUP(20,A1:A4,A1:A4)", "20"}, {"=XLOOKUP(21,A1:A4,A1:A4,\"no\")", "no"}, {"=IFNA(NA(),3)", "3"}, {"=ISEVEN(4)", "TRUE"}, {"=ISODD(-3)", "TRUE"}, {"=IFS(1=2,5,TRUE,6)", "6"}, {"=SWITCH(3,1,\"a\",3,\"c\",\"z\")", "c"}, {"=SWITCH(9,1,\"a\",3,\"c\",\"z\")", "z"}, {"=TEXTJOIN(\"-\",TRUE,A1:A4)", "10-20-x-30"},
            {"=PROPER(\"it's a TEST\")", "It's A Test"}, {"=EXACT(\"a\",\"A\")", "FALSE"}, {"=REPLACE(\"abcdef\",2,3,\"X\")", "aXef"}, {"=CHAR(163)", "\u00a3"}, {"=CODE(\"\u00a3\")", "163"}, {"=FIXED(1234.567,1)", "1,234.6"}, {"=FACT(5)", "120"}, {"=COMBIN(49,6)", "13983816"}, {"=PERMUT(5,2)", "20"}, {"=CEILING(2.3,0.5)", "2.5"}, {"=FLOOR(-2.3,1)", "-3"}, {"=ODD(2)", "3"}, {"=EVEN(3)", "4"}, {"=QUOTIENT(-7,2)", "-3"}, {"=MROUND(7,3)", "6"},
            {"=DAY(EOMONTH(DATE(2024,1,31),1))", "29"}, {"=MONTH(EDATE(DATE(2024,1,31),1))", "2"}, {"=WEEKNUM(DATE(2026,12,26))", "52"}, {"=SLN(1000,100,9)", "100"}, {"=SYD(1000,100,3,1)", "450"}, {"=DDB(1000,100,5,2)", "240"}, {"=SECOND(TIME(1,2,3))", "3"}, {"=STDEV.P(1,5)", "2"}, {"=XOR(TRUE,TRUE)", "FALSE"},
            {"=1=1", "TRUE"}, {"=\"a\"<\"B\"", "TRUE"}, {"=IF(A1>5,\"big\",\"small\")", "big"}, {"=IF(A1>50,1)", "FALSE"}, {"=1/0", "#DIV/0!"}, {"=A3+1", "#VALUE!"}, {"=nothing(1)", "#NAME?"}, {"=1+", "#NAME?"}, {"=IFERROR(1/0,7)", "7"},
            {"=ROUND(2.675,2)", "2.68"}, {"=ROUND(-1.5,0)", "-2"}, {"=ROUND(1234,-2)", "1200"}, {"=ROUNDUP(1.21,1)", "1.3"}, {"=ROUNDDOWN(-1.29,1)", "-1.2"}, {"=INT(-1.5)", "-2"}, {"=MOD(-3,2)", "1"}, {"=MAX(A1:A4,99)", "99"}, {"=MIN(A1:A4)", "10"}, {"=COUNT(A1:A4)", "3"}, {"=COUNTA(A1:A9)", "4"}, {"=COUNTBLANK(A1:A9)", "5"},
            {"=MEDIAN(1,3,2)", "2"}, {"=STDEV(2,4,4,4,5,5,7,9)", "2.138089935"}, {"=SUMIF(A1:A4,\">15\")", "50"}, {"=COUNTIF(A1:A4,\"x\")", "1"}, {"=COUNTIF(A1:A4,\"<>x\")", "3"}, {"=AVERAGEIF(A1:A4,\">=20\")", "25"}, {"=LEN(\"caf\u00e9\")", "4"}, {"=LEFT(\"\u00a3hello\",2)", "\u00a3h"}, {"=RIGHT(\"hello\",3)", "llo"}, {"=MID(\"hello\",2,3)", "ell"},
            {"=UPPER(\"abc\")&LOWER(\"DEF\")", "ABCdef"}, {"=TRIM(\"  a   b \")", "a b"}, {"=FIND(\"l\",\"hello\")", "3"}, {"=SUBSTITUTE(\"a-b-c\",\"-\",\"+\")", "a+b+c"}, {"=REPT(\"ab\",3)", "ababab"}, {"=VALUE(\"12.5\")", "12.5"}, {"=YEAR(DATE(2026,12,25))", "2026"}, {"=MONTH(DATE(2026,14,1))", "2"}, {"=DATE(2026,12,25)", "25 Dec 2026"}, {"=WEEKDAY(DATE(2026,12,25))", "6"}, {"=TODAY()", "25 Dec 2026"},
            {"=MATCH(20,A1:A4,0)", "2"}, {"=MATCH(25,A1:A4)", "2"}, {"=INDEX(A1:A4,4)", "30"}, {"=CHOOSE(2,\"a\",\"b\")", "b"}, {"=LARGE(A1:A4,1)", "30"}, {"=SMALL(A1:A4,2)", "20"}, {"=RANK(20,A1:A4)", "2"}, {"=SUMPRODUCT(A1:A2,A1:A2)", "500"}, {"=ROUND(PMT(5%/12,360,200000),2)", "-1073.64"}, {"=ROUND(FV(5%,10,-100),2)", "1257.79"}, {"=0.3-0.1-0.2", "0"}, {"=0.1+0.2=0.3", "TRUE"}, {"=PI()", "3.141592654"}, {"=ISBLANK(A9)", "TRUE"},
            {"=AND(TRUE,A1=10)", "TRUE"}, {"=NOT(FALSE)", "TRUE"}, {"=\"say \"\"hi\"\"\"", "say \"hi\""}, {"=Sheet1!A1*2", "20"}, {"=SUM(A:A)", "60"}, {"=ROW(A7)", "7"}, {"=COLUMN(D1)", "4"}, {"=SQRT(-1)", "#NUM!"}, {"=1E3+1", "1001"}, {"=SUM(1,,2)", "3"}, {"=Missing!A1", "#REF!"}, {"=LOG10(1000)", "3"}, {"=ROUND(LOG(8,2),9)", "3"}};
        for (auto& t : T) { b.tables[0].cells.erase(Book::key(0, 2)); set(b, "C1", t.f); is(t.f, get(b, "C1"), t.want); }
        struct { const char *in, *show, *back; } N[] = {{"1,234.5", "1,234.5", "1234.5"}, {"\u00a312.50", "\u00a312.50", "12.5"}, {"-\u00a35", "-\u00a35", "-5"}, {"12%", "12%", "12%"}, {"25/12/2026", "25 Dec 2026", "25/12/2026"}, {"1 Feb 2024", "1 Feb 2024", "01/02/2024"}, {"10:30", "10:30", "10:30"}, {"01234 567890", "01234 567890", "01234 567890"}, {"'123", "123", "'123"}, {"1e3", "1000", "1000"}, {"12/13", "12/13", "12/13"}, {"30/2/2026", "30/2/2026", "30/2/2026"}, {"1,23", "1,23", "1,23"}, {"", "", ""}, {"true", "TRUE", "TRUE"}, {"(5)", "-5", "-5"}, {"$1,000.00", "$1,000.00", "1000"}, {"-0.001", "-0.001", "-0.001"}, {"1000000", "1000000", "1000000"}, {"0.1", "0.1", "0.1"}, {"25/12", "25 Dec 2026", "25/12/2026"}};
        for (auto& t : N) { set(b, "E1", ""); b.tables[0].cells.erase(Book::key(0, 4)); set(b, "E1", t.in); is(t.in, get(b, "E1"), t.show); is(t.in, raw(b, "E1"), t.back); }
        for (int d = 1; d < 80000; d += 7) { int y, m, k; Book::date(d, y, m, k); if (Book::days(y, m, k) != d) { printf("day %d is wrong\n", d); return 1; } }
        // Lines of sums that depend on each other, round and round, and across tables.
        Book c; c.fresh(); c.addTable("Two words");
        set(c, "A1", "1"); for (int i = 2; i < 3000; i++) c.enter(0, i - 1, 0, "=A" + std::to_string(i - 1) + "+1"); c.workOut();
        is("a long chain", get(c, "A2999"), "2999"); set(c, "A1", "5"); is("and changed", get(c, "A2999"), "3003");
        set(c, "B1", "=B2"); set(c, "B2", "=B3+1"); set(c, "B3", "=B1"); is("round and round", get(c, "B1"), "#CIRCULAR!"); set(c, "B3", "4"); is("and not any more", get(c, "B1"), "5");
        set(c, "C1", "=C1"); is("itself", get(c, "C1"), "#CIRCULAR!"); set(c, "C1", "");
        set(c, "A1", "='Two words'!A1*2", 0); set(c, "A1", "21", 1); is("another table", get(c, "A1"), "42"); is("which knock on", get(c, "A5"), "46");
        c.renameTable(1, "Plain"); is("renamed", raw(c, "A1"), "=Plain!A1*2"); set(c, "A1", "1", 1); is("and it works", get(c, "A2"), "3");
        c.removeTable(1); is("gone", get(c, "A2"), "#REF!");
        // Graphs move with what's in them.
        Book g; g.fresh(); g.addTable("My sales"); set(g, "B1", "Shop", 1);
        g.tables[0].graphs.push_back({}); auto& e = g.tables[0].graphs[0].series; e.push_back({"'My sales'!$B$2:$B$9", "'My sales'!$A$2:$A$9", "'My sales'!$B$1"}); e.push_back({"C2:C9", "", "B2B"});
        g.insert(1, true, 0, 2); is("moved", e[0].values + e[0].name + e[1].values, "'My sales'!$B$4:$B$11'My sales'!$B$3C2:C9"); is("its name", g.wordsOf(0, e[0].name) + g.wordsOf(0, e[1].name), "ShopB2B");
        g.insert(1, false, 0, -1); is("without labels", e[0].labels + e[0].values, "'My sales'!$A$4:$A$11"); g.renameTable(1, "Sales"); is("renamed too", e[0].values, "Sales!$A$4:$A$11");
        g.removeTable(1); is("gone", std::to_string(e.size()) + e[0].values, "1C2:C9");
        // Names for places.
        Book e2; e2.fresh(); set(e2, "A1", "5"); set(e2, "A2", "7"); e2.names.push_back({"Both", "Sheet1!$A$1:$A$2"}); set(e2, "C1", "=SUM(both)*2+Both2"); is("no such name", get(e2, "C1"), "#NAME?"); set(e2, "C1", "=SUM(both)*2"); is("a name", get(e2, "C1"), "24"); set(e2, "A1", "6"); is("follows it", get(e2, "C1"), "26");
        e2.insert(0, true, 0, 1); is("the name moves", e2.names[0].place + get(e2, "C2"), "Sheet1!$A$2:$A$326"); e2.rename(0, "Lot"); is("renamed", raw(e2, "C2") + get(e2, "C2"), "=SUM(Lot)*226"); e2.rename(0, ""); is("without it", get(e2, "C2"), "#NAME?");
        is("names", std::string(Book::canName("Tax") ? "y" : "n") + (Book::canName("TAX26") ? "y" : "n") + (Book::canName("a b") ? "y" : "n") + (Book::canName("Year_2026") ? "y" : "n") + (Book::canName("1st") ? "y" : "n"), "ynnyn");
        // Rows and columns.
        Book d; d.fresh();
        set(d, "A1", "1"); set(d, "A2", "2"); set(d, "A3", "3"); set(d, "B1", "=SUM(A1:A3)"); set(d, "B2", "=$A$3"); set(d, "B3", "=A2*10");
        d.insert(0, true, 1, 2); is("rows in", raw(d, "B1"), "=SUM(A1:A5)"); is("$", raw(d, "B4"), "=$A$5"); is("its answer", get(d, "B1"), "6");
        d.insert(0, true, 1, -2); is("rows out", raw(d, "B1"), "=SUM(A1:A3)"); d.insert(0, true, 1, -1); is("one with something in", raw(d, "B1"), "=SUM(A1:A2)"); is("what needed it", raw(d, "B2"), "=#REF!*10");
        d.insert(0, false, 0, 1); is("columns", raw(d, "C1"), "=SUM(B1:B2)"); is("moving", Book::moved("=A1+$A1+A$1+$A$1+\"A1\"", 1, 1), "=B2+$A2+B$1+$A$1+\"A1\""); is("off the edge", Book::moved("=A1", -1, 0), "=#REF!"); is("AA", Book::moved("=Z9:AZ9", 0, 1), "=AA9:BA9");
        is("not places", Book::moved("=LOG10(A1)+ABC1D+X_1", 1, 0), "=LOG10(A2)+ABC1D+X_1");
    }
    // What's worked out after each change has to be what working it all out gives.
    for (int i = 0; i < 60; i++) {
        Book b = some(100);
        for (int k = 0; k < 60; k++) {
            const int t = int(rnd() % 2), r = int(rnd() % 30), c = int(rnd() % 6);
            if (rnd() % 12 == 0) b.insert(t, rnd() % 2, int(rnd() % 6), rnd() % 2 ? 1 : -1); else { b.enter(t, r, c, SOME[rnd() % 26]); b.changed(t, r, c); }
            const std::string was = all(b);
            b.workOut();
            if (all(b) != was) { puts("a change wasn't followed through"); return 1; }
        }
    }
    for (int i = 0; i < 80; i++) {
        const Book b = some(int(rnd() % 150));
        for (auto k : {Book::XLSX, Book::ODS}) {
            const std::string f = b.write(k, 0x5D995000);
            Book c;
            const char* why = c.read(f, k);
            if (why || !c.lost.empty() || all(b) != all(c)) { printf("%s comes back wrong: %s, lost %s\n", k == Book::XLSX ? "xlsx" : "ods", why ? why : "", c.lost.c_str()); std::ofstream("/tmp/one") << all(b); std::ofstream("/tmp/two") << all(c); return 1; }
            for (int n = 0; n < 6; n++) { std::string g = f; for (int m = int(1 + rnd() % 8); m--;) g[rnd() % g.size()] = char(rnd()); if (!(rnd() % 4)) g.resize(rnd() % g.size()); Book().read(g, k); }
            Unzip z; z.open(f);
            for (int n = 0; n < 6; n++) {
                Zip o(0);
                for (const char* name : {"xl/workbook.xml", "xl/_rels/workbook.xml.rels", "xl/styles.xml", "xl/worksheets/sheet1.xml", "xl/worksheets/sheet2.xml", "content.xml", "styles.xml", "settings.xml", "xl/drawings/drawing1.xml", "xl/drawings/_rels/drawing1.xml.rels", "xl/worksheets/_rels/sheet1.xml.rels", "xl/charts/chart1.xml", "Object 1/content.xml"}) {
                    std::string s;
                    if (!z.get(name, s, 5000000)) continue;
                    for (int m = int(rnd() % 6); m--;) { const size_t a = rnd() % s.size(); if (rnd() % 2) s.erase(a, rnd() % 40); else s[a] = "<>/\"& x9(:$"[rnd() % 11]; if (s.empty()) s = " "; }
                    o.add(name, s);
                }
                Book().read(o.done(), k);
            }
        }
        Book c;
        c.read(b.write(Book::CSV, 0), Book::CSV);
    }
    Book b;
    b.read("name,\"a, b\",\"say \"\"hi\"\"\"\r\n1,2.50,01234\r\n", Book::CSV);
    is("commas", get(b, "B1") + "|" + get(b, "C1") + "|" + get(b, "C2") + "|" + get(b, "B2"), "a, b|say \"hi\"|01234|2.5");
    is("and back", b.write(Book::CSV, 0), "name,\"a, b\",\"say \"\"hi\"\"\"\r\n1,2.5,01234\r\n");
    // Rubbish to work out.
    for (int i = 0; i < 100000; i++) { std::string s = "="; for (int n = int(rnd() % 12); n--;) { static const char* const P[] = {"A1", "(", ")", "+", "-", "SUM(", ",", ":", "\"", "1", "%", "IF(", "$", "!", "'", "B2:C9", "^", "&", "<", "=", "INDEX(", "VLOOKUP(", "MID(", "9999", "DATE(", "."}; s += P[rnd() % 26]; } b.enter(0, 5, 5, s); b.changed(0, 5, 5); Book::moved(s, 1, 1); }
    if (!bad) puts("the sums are right, and come back as they went");
    return bad != 0;
}
