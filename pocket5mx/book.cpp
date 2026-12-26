// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "book.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

double Book::today = 0;
static void nothing() {}
void (*Book::breathe)() = nothing;

namespace {
using B = Book;
char upper(char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; }
bool isLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
int compare(std::string_view a, std::string_view b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; i++) if (const int d = int(uint8_t(upper(a[i]))) - int(uint8_t(upper(b[i])))) return d;
    return a.size() < b.size() ? -1 : a.size() > b.size();
}

// ------------------------------------------------------------ places in formulas

// A place, or a corner of an area, as it's written: $A$1. Or only a column, for A:A.
struct Corner { int r = -1, c = -1; bool fixedR = false, fixedC = false; };
bool corner(std::string_view s, size_t& i, Corner& k, bool columnOnly = false) {
    size_t p = i;
    k = {};
    if (p < s.size() && s[p] == '$') { k.fixedC = true; p++; }
    int c = 0, n = 0;
    while (p < s.size() && isLetter(s[p]) && n < 4) { c = c * 26 + (upper(s[p]) - 'A' + 1); p++; n++; }
    if (!n || n > 3) return false;
    k.c = c - 1;
    if (columnOnly) { if (p < s.size() && (isDigit(s[p]) || isLetter(s[p]) || s[p] == '(' || s[p] == '$' || s[p] == '_')) return false; i = p; return true; }
    if (p < s.size() && s[p] == '$') { k.fixedR = true; p++; }
    int r = 0; n = 0;
    while (p < s.size() && isDigit(s[p]) && n < 8) { r = r * 10 + (s[p] - '0'); p++; n++; }
    if (!n || !r || (p < s.size() && (isLetter(s[p]) || isDigit(s[p]) || s[p] == '(' || s[p] == '_' || s[p] == '!' || (s[p] == '.' && p + 1 < s.size() && isLetter(s[p + 1]))))) return false;
    k.r = r - 1;
    i = p;
    return true;
}
void put(std::string& o, const Corner& k) { if (k.fixedC) o += '$'; o += B::columnName(k.c); if (k.r >= 0) { if (k.fixedR) o += '$'; o += std::to_string(k.r + 1); } }

struct Place { std::string table; bool hasTable = false, area = false; Corner a, b; };
// A whole one: Sheet2!$A$1:B7. False, and i's where it was, if that isn't what's there.
bool place(std::string_view s, size_t& i, Place& p) {
    size_t k = i;
    p = {};
    if (k < s.size() && s[k] == '\'') {
        for (k++; k < s.size(); k++) { if (s[k] == '\'') { if (k + 1 < s.size() && s[k + 1] == '\'') k++; else break; } p.table += s[k]; }
        if (k + 1 >= s.size() || s[k + 1] != '!') return false;
        k += 2; p.hasTable = true;
    } else {
        size_t e = k;
        while (e < s.size() && (isLetter(s[e]) || isDigit(s[e]) || s[e] == '_' || s[e] == '.' || uint8_t(s[e]) >= 0x80)) e++;
        if (e > k && e < s.size() && s[e] == '!') { p.table = std::string(s.substr(k, e - k)); p.hasTable = true; k = e + 1; }
    }
    if (corner(s, k, p.a)) {
        p.b = p.a;
        size_t e = k;
        if (e < s.size() && s[e] == ':' && (e++, corner(s, e, p.b))) { p.area = true; k = e; }
    } else {
        if (!corner(s, k, p.a, true) || k >= s.size() || s[k] != ':') return false;
        if (!corner(s, ++k, p.b, true)) return false;
        p.area = true;
    }
    i = k;
    return true;
}

// Goes through a formula, giving each place in it to f, which may change it or have it made into #REF!.
template <class F> std::string rewrite(std::string_view s, F f) {
    std::string o;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '"') { const size_t e = std::min(s.find('"', i + 1), s.size() - 1); o += s.substr(i, e - i + 1); i = e + 1; continue; }
        const bool start = !i || !(isLetter(s[i - 1]) || isDigit(s[i - 1]) || s[i - 1] == '_' || s[i - 1] == '.' || s[i - 1] == '$' || s[i - 1] == '#');
        Place p;
        if (start && (isLetter(s[i]) || s[i] == '$' || s[i] == '\'' || s[i] == '_' || uint8_t(s[i]) >= 0x80) && place(s, i, p)) {
            if (!f(p)) { o += "#REF!"; continue; }
            if (p.hasTable) { o += B::quoted(p.table); o += '!'; }
            put(o, p.a);
            if (p.area) { o += ':'; put(o, p.b); }
            continue;
        }
        o += s[i++];
    }
    return o;
}

// ------------------------------------------------------------ reading a formula

enum What : uint8_t { NUM, STR, BOOL, ERR, AREA, NONE_, CALL, NEG, PCT, ADD, SUB, MUL, DIV, POW, JOIN, EQ, NE, LT, GT, LE, GE };
#define FUNCTIONS(F) F(SUM) F(AVERAGE) F(MIN) F(MAX) F(COUNT) F(COUNTA) F(COUNTBLANK) F(PRODUCT) F(MEDIAN) F(STDEV) F(IF) F(IFERROR) F(AND) F(OR) F(NOT) F(ROUND) F(ROUNDUP) F(ROUNDDOWN) F(INT) F(TRUNC) F(ABS) F(SIGN) F(SQRT) F(MOD) F(POWER) F(PI) F(EXP) F(LN) F(LOG) F(LOG10) \
    F(SIN) F(COS) F(TAN) F(ASIN) F(ACOS) F(ATAN) F(RADIANS) F(DEGREES) F(RAND) F(LEN) F(LEFT) F(RIGHT) F(MID) F(UPPER) F(LOWER) F(TRIM) F(CONCATENATE) F(CONCAT) F(FIND) F(SEARCH) F(SUBSTITUTE) F(REPT) F(VALUE) F(TODAY) F(NOW) F(DATE) F(TIME) F(YEAR) F(MONTH) F(DAY) F(WEEKDAY) F(HOUR) F(MINUTE) \
    F(SUMIF) F(COUNTIF) F(AVERAGEIF) F(VLOOKUP) F(HLOOKUP) F(INDEX) F(MATCH) F(CHOOSE) F(ROW) F(COLUMN) F(ROWS) F(COLUMNS) F(ISBLANK) F(ISNUMBER) F(ISTEXT) F(ISERROR) F(PMT) F(FV) F(PV) F(LARGE) F(SMALL) F(RANK) F(SUMPRODUCT) F(TRUE) F(FALSE) F(NA) \
    F(VAR) F(VARP) F(STDEVP) F(SUMSQ) F(GEOMEAN) F(MODE) F(NPV) F(IRR) F(COUNTIFS) F(SUMIFS) F(AVERAGEIFS) F(XLOOKUP) F(IFNA) F(ISNA) F(ISEVEN) F(ISODD) F(XOR) F(SWITCH) F(IFS) F(TEXTJOIN) F(PROPER) F(EXACT) F(REPLACE) F(CHAR) F(CODE) F(FIXED) F(DATEVALUE) \
    F(ATAN2) F(SINH) F(COSH) F(TANH) F(FACT) F(COMBIN) F(PERMUT) F(GCD) F(LCM) F(CEILING) F(FLOOR) F(MROUND) F(ODD) F(EVEN) F(QUOTIENT) F(RANDBETWEEN) F(SECOND) F(DAYS) F(EDATE) F(EOMONTH) F(WEEKNUM) F(NPER) F(RATE) F(SLN) F(SYD) F(DDB)
enum Function : uint16_t {
#define F(n) F_##n,
    FUNCTIONS(F)
#undef F
    FUNCTION_COUNT };
const char* const NAMES[] = {
#define F(n) #n,
    FUNCTIONS(F)
#undef F
};
// How many things each takes: the fewest, and the most.
struct Takes { uint8_t least, most; };
Takes takes(int f) {
    switch (f) {
        case F_PI: case F_RAND: case F_TODAY: case F_NOW: case F_TRUE: case F_FALSE: case F_NA: return {0, 0};
        case F_ROW: case F_COLUMN: return {0, 1};
        case F_NOT: case F_INT: case F_ABS: case F_SIGN: case F_SQRT: case F_EXP: case F_LN: case F_LOG10: case F_SIN: case F_COS: case F_TAN: case F_ASIN: case F_ACOS: case F_ATAN: case F_RADIANS: case F_DEGREES: case F_LEN: case F_UPPER: case F_LOWER: case F_TRIM: case F_VALUE:
        case F_YEAR: case F_MONTH: case F_DAY: case F_HOUR: case F_MINUTE: case F_ROWS: case F_COLUMNS: case F_ISBLANK: case F_ISNUMBER: case F_ISTEXT: case F_ISERROR: case F_COUNTBLANK: return {1, 1};
        case F_ROUND: case F_ROUNDUP: case F_ROUNDDOWN: case F_TRUNC: case F_LOG: case F_LEFT: case F_RIGHT: case F_WEEKDAY: return {1, 2};
        case F_MOD: case F_POWER: case F_IFERROR: case F_REPT: case F_COUNTIF: case F_LARGE: case F_SMALL: return {2, 2};
        case F_IF: return {1, 3};
        case F_FIND: case F_SEARCH: case F_SUMIF: case F_AVERAGEIF: case F_INDEX: case F_MATCH: case F_RANK: return {2, 3};
        case F_MID: case F_DATE: case F_TIME: return {3, 3};
        case F_VLOOKUP: case F_HLOOKUP: case F_SUBSTITUTE: return {3, 4};
        case F_PMT: case F_FV: case F_PV: return {3, 5};
        case F_ISNA: case F_ISEVEN: case F_ISODD: case F_PROPER: case F_CHAR: case F_CODE: case F_DATEVALUE: case F_SINH: case F_COSH: case F_TANH: case F_FACT: case F_ODD: case F_EVEN: case F_SECOND: return {1, 1};
        case F_IFNA: case F_EXACT: case F_ATAN2: case F_COMBIN: case F_PERMUT: case F_MROUND: case F_QUOTIENT: case F_RANDBETWEEN: case F_DAYS: case F_EDATE: case F_EOMONTH: case F_IFS: return {2, uint8_t(f == F_IFS ? 200 : 2)};
        case F_CEILING: case F_FLOOR: case F_WEEKNUM: case F_IRR: case F_FIXED: return {1, uint8_t(f == F_FIXED ? 3 : 2)};
        case F_COUNTIFS: case F_NPV: return {2, 200};
        case F_SUMIFS: case F_AVERAGEIFS: case F_SWITCH: case F_TEXTJOIN: return {3, 200};
        case F_XLOOKUP: return {3, 4};
        case F_REPLACE: case F_SYD: return {4, 4};
        case F_NPER: return {3, 5};
        case F_RATE: return {3, 6};
        case F_SLN: return {3, 3};
        case F_DDB: return {4, 5};
        default: return {1, 200};
    }
}
const char* const WRONGS[] = {"", "#DIV/0!", "#VALUE!", "#REF!", "#NAME?", "#NUM!", "#N/A", "#CIRCULAR!"};

struct Reader {
    const B& book;
    int table;
    std::string_view s;
    B::Formula& f;
    size_t i = 1;
    int deep = 0;
    bool bad = false;

    void skip() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r')) i++; }
    char look() { skip(); return i < s.size() ? s[i] : 0; }
    bool take(char c) { if (look() != c) return false; i++; return true; }
    void op(What w, double n = 0, uint16_t at = 0, uint8_t count = 0) { if (f.ops.size() > 2000) bad = true; else f.ops.push_back({w, count, at, n}); }

    void all() { compared(); if (look()) bad = true; }
    void compared() {
        if (++deep > 40) { bad = true; return; }
        joined();
        while (!bad) {
            const char c = look();
            What w;
            if (c == '=') { i++; w = EQ; } else if (c == '<') { i++; w = i < s.size() && s[i] == '=' ? (i++, LE) : i < s.size() && s[i] == '>' ? (i++, NE) : LT; } else if (c == '>') { i++; w = i < s.size() && s[i] == '=' ? (i++, GE) : GT; } else break;
            joined(); op(w);
        }
        deep--;
    }
    void joined() { sum(); while (!bad && take('&')) { sum(); op(JOIN); } }
    void sum() { product(); while (!bad) { if (take('+')) { product(); op(ADD); } else if (take('-')) { product(); op(SUB); } else break; } }
    void product() { power(); while (!bad) { if (take('*')) { power(); op(MUL); } else if (take('/')) { power(); op(DIV); } else break; } }
    void power() { sign(); while (!bad && take('^')) { sign(); op(POW); } }
    void sign() {
        int minus = 0;
        for (;;) { if (take('-')) minus++; else if (!take('+')) break; }
        one();
        while (!bad && take('%')) op(PCT);
        if (minus & 1) op(NEG);
    }
    void one() {
        const char c = look();
        if (c == '(') { i++; compared(); if (!take(')')) bad = true; return; }
        if (c == '"') {
            std::string t;
            for (i++; ; i++) { if (i >= s.size()) { bad = true; return; } if (s[i] == '"') { if (i + 1 < s.size() && s[i + 1] == '"') i++; else break; } t += s[i]; }
            i++;
            op(STR, 0, uint16_t(f.words.size()));
            f.words.push_back(std::move(t));
            return;
        }
        if (isDigit(c) || c == '.') {
            char t[48]; int n = 0;
            bool e = false;
            for (; i < s.size() && n < 46; i++) { const char d = s[i]; if (isDigit(d) || d == '.') t[n++] = d; else if ((d == 'e' || d == 'E') && !e && i + 1 < s.size() && (isDigit(s[i + 1]) || s[i + 1] == '-' || s[i + 1] == '+')) { e = true; t[n++] = d; t[n++] = s[++i]; } else break; }
            t[n] = 0;
            op(NUM, strtod(t, nullptr));
            return;
        }
        if (c == '#') { for (int k = 1; k < 7; k++) { const size_t n = strlen(WRONGS[k]); if (s.substr(i, n) == WRONGS[k]) { i += n; op(ERR, k); return; } } bad = true; return; }
        Place p;
        if (place(s, i, p)) {
            const int t = p.hasTable ? book.tableOf(p.table) : table;
            int r0 = p.a.r, r1 = p.b.r, c0 = p.a.c, c1 = p.b.c;
            if (r0 < 0) { r0 = 0; r1 = B::ROWS - 1; }
            if (r0 > r1) std::swap(r0, r1);
            if (c0 > c1) std::swap(c0, c1);
            if (t < 0 || r0 >= B::ROWS || c0 >= B::COLUMNS) { op(ERR, B::REFERENCE); return; }
            r1 = std::min(r1, B::ROWS - 1); c1 = std::min(c1, B::COLUMNS - 1);
            op(AREA, 0, uint16_t(f.areas.size()));
            f.areas.push_back({int16_t(t), uint16_t(r0), uint16_t(r1), uint8_t(c0), uint8_t(c1), !p.area});
            return;
        }
        std::string n;
        while (i < s.size() && (isLetter(s[i]) || isDigit(s[i]) || s[i] == '.' || s[i] == '_')) n += upper(s[i++]);
        if (n.empty()) { bad = true; return; }
        if (n.compare(0, 6, "_XLFN.") == 0) n.erase(0, 6);
        static const char* const SAME[][2] = {{"STDEV.S", "STDEV"}, {"RANK.EQ", "RANK"}, {"STDEV.P", "STDEVP"}, {"VAR.S", "VAR"}, {"VAR.P", "VARP"}, {"MODE.SNGL", "MODE"}, {"CEILING.MATH", "CEILING"}, {"FLOOR.MATH", "FLOOR"}};
        for (auto& k : SAME) if (n == k[0]) n = k[1];
        if (look() != '(') {
            if (n == "TRUE" || n == "FALSE") { op(BOOL, n == "TRUE"); return; }
            const int k = book.named(n);
            B::Range q;
            if (k < 0 || !book.range(table, book.names[size_t(k)].place, q)) { bad = true; return; }
            op(AREA, 0, uint16_t(f.areas.size()));
            f.areas.push_back({int16_t(q.t), uint16_t(q.r0), uint16_t(q.r1), uint8_t(q.c0), uint8_t(q.c1), q.size() == 1});
            return;
        }
        i++;
        int id = 0;
        while (id < FUNCTION_COUNT && n != NAMES[id]) id++;
        if (id == FUNCTION_COUNT) { bad = true; return; }
        int count = 0;
        if (!take(')')) for (;;) {
            const char d = look();
            if (d == ',' || d == ';' || d == ')') op(NONE_); else compared();
            count++;
            if (bad) return;
            if (take(',') || take(';')) continue;
            if (!take(')')) { bad = true; return; }
            break;
        }
        const Takes k = takes(id);
        if (count < k.least || count > k.most) { bad = true; return; }
        if (id == F_TODAY || id == F_NOW || id == F_RAND || id == F_RANDBETWEEN) f.today = true;
        op(CALL, 0, uint16_t(id), uint8_t(count));
    }
};

// ------------------------------------------------------------ working one out

struct V { B::Type type = B::EMPTY; double n = 0; std::string s; int area = -1; };
V num(double n) { V v; v.type = std::isfinite(n) ? B::NUMBER : B::WRONG; v.n = std::isfinite(n) ? n : double(B::NUMERIC); return v; }
V wrong(int w) { V v; v.type = B::WRONG; v.n = w; return v; }
V truth(bool b) { V v; v.type = B::TRUTH; v.n = b; return v; }
V words(std::string s) { V v; v.type = B::WORDS; v.s = std::move(s); return v; }

double roundTo(double x, int places) {
    if (places > 15 || places < -15) return x;
    double k = 1;
    for (int i = std::abs(places); i--;) k *= 10;
    double y = places < 0 ? x / k : x * k;
    y = std::floor(std::fabs(y) + 0.5 + std::fabs(y) * 1e-15);
    if (x < 0) y = -y;
    return places < 0 ? y * k : y / k;
}

// While it's all being worked out: the areas in which everything has been, and what the biggest have come to. A column of shares of
// a total, or of running totals, would otherwise add up the same numbers again for each of them.
struct Known { B::Area a; double sum = 0, least = 0, most = 0; int count = 0; };
constexpr size_t KNOWN = 8;
std::vector<B::Area> seen;
std::vector<Known> known;
size_t seenAt = 0, knownAt = 0;
void forget() { seen.clear(); known.clear(); seenAt = knownAt = 0; }
template <class T> void put(std::vector<T>& v, size_t& at, const T& x) { if (v.size() < KNOWN) v.push_back(x); else v[at++ % KNOWN] = x; }
bool starts(const B::Area& a, const B::Area& b) { return a.table == b.table && a.r0 == b.r0 && a.c0 == b.c0 && a.c1 == b.c1; }

struct Worker {
    const B& book;
    const B::Formula& f;
    int row, column;

    static V of(const B::Cell* c) { V v; if (!c) return v; v.type = c->type; v.n = c->n; if (c->type == B::WORDS) v.s = c->words(); return v; }
    const B::Area& area(const V& v) const { return f.areas[size_t(v.area)]; }
    const B::Cell* cell(const B::Area& a, int r, int c) const { return book.tables[size_t(a.table)].at(a.r0 + r, a.c0 + c); }
    V one(const V& v) const {                        // what's in the place, if it's one
        if (v.area < 0) return v;
        const B::Area& a = area(v);
        if (a.r0 == a.r1 && a.c0 == a.c1) return of(cell(a, 0, 0));
        // One from a whole column or row is the one level with this.
        if (a.c0 == a.c1 && row >= a.r0 && row <= a.r1) return of(cell(a, row - a.r0, 0));
        if (a.r0 == a.r1 && column >= a.c0 && column <= a.c1) return of(cell(a, 0, column - a.c0));
        return wrong(B::VALUE);
    }
    V number(const V& x) const {
        V v = one(x);
        if (v.type == B::NUMBER || v.type == B::WRONG) return v;
        if (v.type == B::EMPTY) return num(0);
        if (v.type == B::TRUTH) { v.type = B::NUMBER; return v; }
        double n;
        return B::number(v.s, n, nullptr) ? num(n) : wrong(B::VALUE);
    }
    static std::string asWords(const V& v) { return v.type == B::WORDS ? v.s : v.type == B::NUMBER ? B::showNumber(v.n, B::Look()) : v.type == B::TRUTH ? v.n ? "TRUE" : "FALSE" : ""; }
    static int order(const V& a, const V& b) {       // numbers, then words, then truths. Nothing's the same as 0 or ""
        auto rank = [](const V& v) { return v.type == B::WORDS ? 1 : v.type == B::TRUTH ? 2 : 0; };
        if (a.type == B::EMPTY && b.type == B::WORDS) return b.s.empty() ? 0 : -1;
        if (b.type == B::EMPTY && a.type == B::WORDS) return a.s.empty() ? 0 : 1;
        if (a.type != B::EMPTY && b.type != B::EMPTY && rank(a) != rank(b)) return rank(a) - rank(b);
        if (a.type == B::WORDS) return compare(a.s, b.s);
        const double d = a.n - b.n;                  // the last digit or so of a sum is nobody's business
        return std::fabs(d) <= 1e-15 * std::max(std::fabs(a.n), std::fabs(b.n)) ? 0 : d < 0 ? -1 : 1;
    }

    // Every cell with something in it that's in an area. g says whether to go on.
    template <class G> void each(const B::Area& a, G g) const {
        auto& cells = book.tables[size_t(a.table)].cells;
        for (int c = a.c0; c <= a.c1; c++) {
            auto i = cells.lower_bound(B::key(a.r0, c));
            if (i == cells.end()) return;
            if (B::columnOf(i->first) > c) { c = B::columnOf(i->first) - 1; continue; }
            for (const uint32_t e = B::key(a.r1, c); i != cells.end() && i->first <= e; ++i) if (!g(i->second, i->first)) return;
        }
    }
    // All the numbers that a function's been given. False if there's something wrong, which goes in w.
    template <class G> bool numbers(const V* v, int n, V& w, G g) const {
        for (; n--; v++) {
            if (v->area >= 0) {
                bool good = true;
                each(area(*v), [&](const B::Cell& c, uint32_t) { if (c.type == B::WRONG) { w = of(&c); return good = false; } if (c.type == B::NUMBER) g(c.n); return true; });
                if (!good) return false;
            } else if (v->type != B::EMPTY) { const V x = number(*v); if (x.type == B::WRONG) { w = x; return false; } g(x.n); }
        }
        return true;
    }

    // The same for one big area, from what's known already. (Added up in the same order, so it comes to the same.)
    bool big(const V* v, int n) const { if (n != 1 || v->area < 0) return false; const B::Area& a = area(*v); return (a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1) >= 12; }
    bool totals(const B::Area& a, Known& k, V& w) const {
        Known* from = nullptr;
        for (Known& x : known) if (starts(x.a, a) && (x.a.r1 == a.r1 || (a.c0 == a.c1 && x.a.r1 < a.r1)) && (!from || x.a.r1 > from->a.r1)) from = &x;
        k = from ? *from : Known{a};
        if (from && from->a.r1 == a.r1) return true;
        B::Area rest = a;
        if (from) rest.r0 = uint16_t(from->a.r1 + 1);
        bool good = true;
        each(rest, [&](const B::Cell& c, uint32_t) {
            if (c.type == B::WRONG) { w = of(&c); return good = false; }
            if (c.type == B::NUMBER) { k.sum += c.n; if (!k.count || c.n < k.least) k.least = c.n; if (!k.count || c.n > k.most) k.most = c.n; k.count++; }
            return true;
        });
        k.a = a;
        if (good) { if (from) *from = k; else put(known, knownAt, k); }
        return good;
    }

    // ">10", "<>x", "app*"
    struct Test { int way = 0; V what; };            // 0 =, 1 <>, 2 <, 3 >, 4 <=, 5 >=
    static bool like(std::string_view s, std::string_view p) {
        size_t i = 0, k = 0, star = p.npos, from = 0;
        while (i < s.size()) {
            if (k < p.size() && p[k] == '*') { star = k++; from = i; }
            else if (k < p.size() && (p[k] == '?' || upper(p[k]) == upper(s[i]))) { i++; k++; }
            else if (star != p.npos) { k = star + 1; i = ++from; }
            else return false;
        }
        while (k < p.size() && p[k] == '*') k++;
        return k == p.size();
    }
    static Test test(const V& v) {
        Test t;
        if (v.type != B::WORDS) { t.what = v; return t; }
        std::string_view s = v.s;
        if (s.substr(0, 2) == "<>") { t.way = 1; s.remove_prefix(2); } else if (s.substr(0, 2) == "<=") { t.way = 4; s.remove_prefix(2); } else if (s.substr(0, 2) == ">=") { t.way = 5; s.remove_prefix(2); }
        else if (!s.empty() && s[0] == '<') { t.way = 2; s.remove_prefix(1); } else if (!s.empty() && s[0] == '>') { t.way = 3; s.remove_prefix(1); } else if (!s.empty() && s[0] == '=') s.remove_prefix(1);
        double n;
        t.what = B::number(s, n, nullptr) ? num(n) : words(std::string(s));
        return t;
    }
    static bool passes(const Test& t, const V& v) {
        if (t.what.type == B::WORDS) {
            if (t.way < 2) { const bool same = (v.type == B::WORDS || v.type == B::EMPTY) && like(v.s, t.what.s); return same != (t.way == 1); }
            if (v.type != B::WORDS) return false;
        } else if (v.type != t.what.type) return t.way == 1;
        const int o = order(v, t.what);
        switch (t.way) { case 0: return !o; case 1: return o; case 2: return o < 0; case 3: return o > 0; case 4: return o <= 0; default: return o >= 0; }
    }

    V call(int id, const V* a, int n) {
        // Those that want to see what they've been given as it is.
        V w;
        if (id <= F_MAX && big(a, n)) {
            Known k;
            if (!totals(area(*a), k, w)) return w;
            return id == F_SUM ? num(k.sum) : id == F_AVERAGE ? k.count ? num(k.sum / k.count) : wrong(B::DIVIDE) : num(id == F_MIN ? k.least : k.most);
        }
        switch (id) {
            case F_SUM: { double t = 0; return numbers(a, n, w, [&](double x) { t += x; }) ? num(t) : w; }
            case F_AVERAGE: { double t = 0; int k = 0; if (!numbers(a, n, w, [&](double x) { t += x; k++; })) return w; return k ? num(t / k) : wrong(B::DIVIDE); }
            case F_MIN: case F_MAX: { double t = 0; bool any = false; return numbers(a, n, w, [&](double x) { if (!any || (id == F_MIN ? x < t : x > t)) t = x; any = true; }) ? num(t) : w; }
            case F_PRODUCT: { double t = 1; bool any = false; return numbers(a, n, w, [&](double x) { t *= x; any = true; }) ? num(any ? t : 0) : w; }
            case F_MEDIAN: case F_LARGE: case F_SMALL: {
                std::vector<double> l;
                if (!numbers(a, id == F_MEDIAN ? n : 1, w, [&](double x) { l.push_back(x); })) return w;
                if (l.empty()) return wrong(B::NUMERIC);
                std::sort(l.begin(), l.end());
                if (id == F_MEDIAN) return num(l.size() & 1 ? l[l.size() / 2] : (l[l.size() / 2 - 1] + l[l.size() / 2]) / 2);
                const V k = number(a[1]);
                if (k.type == B::WRONG) return k;
                if (k.n < 1 || k.n > double(l.size())) return wrong(B::NUMERIC);
                return num(id == F_SMALL ? l[size_t(k.n) - 1] : l[l.size() - size_t(k.n)]);
            }
            case F_STDEV: case F_STDEVP: case F_VAR: case F_VARP: { double t = 0, q = 0; int k = 0; if (!numbers(a, n, w, [&](double x) { k++; const double d = x - t; t += d / k; q += d * (x - t); })) return w; const int by = id == F_STDEV || id == F_VAR ? k - 1 : k; return by > 0 ? num(id == F_STDEV || id == F_STDEVP ? std::sqrt(q / by) : q / by) : wrong(B::DIVIDE); }
            case F_SUMSQ: { double t = 0; return numbers(a, n, w, [&](double x) { t += x * x; }) ? num(t) : w; }
            case F_GEOMEAN: { double t = 0; int k = 0; bool low = false; if (!numbers(a, n, w, [&](double x) { if (x <= 0) low = true; else t += std::log(x); k++; })) return w; return low || !k ? wrong(B::NUMERIC) : num(std::exp(t / k)); }
            case F_GCD: case F_LCM: { double t = id == F_GCD ? 0 : 1; bool low = false; auto gcd = [](double x, double y) { while (y > 0) { const double z = std::fmod(x, y); x = y; y = z; } return x; }; if (!numbers(a, n, w, [&](double x) { x = std::floor(x); if (x < 0 || x > 9e15) { low = true; return; } if (id == F_GCD) t = gcd(t, x); else t = x > 0 && t > 0 ? t / gcd(t, x) * x : 0; })) return w; return low || t > 9e15 ? wrong(B::NUMERIC) : num(t); }
            case F_MODE: {
                std::vector<double> l;
                if (!numbers(a, n, w, [&](double x) { l.push_back(x); })) return w;
                int most = 1; double is = 0;
                std::vector<double> o = l;
                std::sort(o.begin(), o.end());
                for (double x : l) if (const int k = int(std::upper_bound(o.begin(), o.end(), x) - std::lower_bound(o.begin(), o.end(), x)); k > most) { most = k; is = x; }
                return most > 1 ? num(is) : wrong(B::MISSING);
            }
            case F_NPV: { const V p = number(a[0]); if (p.type == B::WRONG) return p; if (p.n == -1) return wrong(B::DIVIDE); double t = 0, by = 1; return numbers(a + 1, n - 1, w, [&](double x) { by *= 1 + p.n; t += x / by; }) ? num(t) : w; }
            case F_IRR: {
                std::vector<double> l;
                if (!numbers(a, 1, w, [&](double x) { l.push_back(x); })) return w;
                auto worth = [&](double p) { double t = 0; for (size_t i = l.size(); i--;) t = t / (1 + p) + l[i]; return t; };
                // Where it crosses nothing, looked for outwards from none, then closed in on.
                double lo = 0, hi = 0;
                bool found = false;
                for (double s = 0.01; s < 100 && !found; s *= 1.6) { if (worth(hi) * worth(s) <= 0) { lo = hi; hi = s; found = true; } else if (s < 0.98 && worth(lo) * worth(-s) <= 0) { hi = lo; lo = -s; found = true; } else { hi = s; if (s < 0.98) lo = -s; } }
                if (!found || l.size() < 2) return wrong(B::NUMERIC);
                for (int i = 0; i < 60; i++) { const double m = (lo + hi) / 2; if (worth(lo) * worth(m) <= 0) hi = m; else lo = m; }
                return num((lo + hi) / 2);
            }
            case F_COUNTIFS: case F_SUMIFS: case F_AVERAGEIFS: {
                const int first = id == F_COUNTIFS ? 0 : 1;
                if ((n - first) & 1) return wrong(B::VALUE);
                std::vector<Test> t;
                const B::Area* r = nullptr;
                for (int i = 0; i < n; i += i < first ? 1 : 2) { if (a[i].area < 0) return wrong(B::VALUE); const B::Area& q = area(a[i]); if (!r) r = &q; else if (q.r1 - q.r0 != r->r1 - r->r0 || q.c1 - q.c0 != r->c1 - r->c0) return wrong(B::VALUE); if (i >= first) { const V c = one(a[i + 1]); if (c.type == B::WRONG) return c; t.push_back(test(c)); } }
                double total = 0; int k = 0;
                each(area(a[0]), [&](const B::Cell& c, uint32_t at) {
                    const int down = B::rowOf(at) - r->r0, along = B::columnOf(at) - r->c0;
                    for (size_t i = 0; i < t.size(); i++) if (!passes(t[i], of(first + int(i) * 2 ? cell(area(a[first + int(i) * 2]), down, along) : &c))) return true;
                    if (!first) k++; else if (c.type == B::NUMBER) { total += c.n; k++; }
                    return true;
                });
                return id == F_COUNTIFS ? num(k) : id == F_SUMIFS ? num(total) : k ? num(total / k) : wrong(B::DIVIDE);
            }
            case F_XLOOKUP: {
                const V x = one(a[0]);
                if (x.type == B::WRONG) return x;
                if (a[1].area < 0 || a[2].area < 0) return wrong(B::VALUE);
                const B::Area &r = area(a[1]), &q = area(a[2]);
                const bool down = r.c0 == r.c1;
                int found = -1;
                each(r, [&](const B::Cell& c, uint32_t at) { const V v = of(&c); if (v.type != x.type || (x.type == B::WORDS ? compare(v.s, x.s) != 0 : v.n != x.n)) return true; found = down ? B::rowOf(at) - r.r0 : B::columnOf(at) - r.c0; return false; });
                if (found < 0) return n > 3 ? filled(one(a[3])) : wrong(B::MISSING);
                return found > (down ? q.r1 - q.r0 : q.c1 - q.c0) ? wrong(B::VALUE) : filled(of(down ? cell(q, found, 0) : cell(q, 0, found)));
            }
            case F_IFNA: { const V v = one(a[0]); return filled(v.type == B::WRONG && int(v.n) == B::MISSING ? one(a[1]) : v); }
            case F_ISNA: { const V v = one(a[0]); return truth(v.type == B::WRONG && int(v.n) == B::MISSING); }
            case F_XOR: { int k = 0; auto see = [&](const V& v) { if (v.type == B::NUMBER || v.type == B::TRUTH) k += v.n != 0; else if (v.type == B::WRONG) w = v; }; for (int i = 0; i < n; i++) if (a[i].area >= 0) each(area(a[i]), [&](const B::Cell& c, uint32_t) { see(of(&c)); return true; }); else see(a[i]); return w.type == B::WRONG ? w : truth(k & 1); }
            case F_IFS: for (int i = 0; i + 1 < n; i += 2) { const V c = one(a[i]); if (c.type == B::WRONG) return c; if (c.type != B::WORDS && c.n != 0) return filled(one(a[i + 1])); } return wrong(B::MISSING);
            case F_SWITCH: { const V x = one(a[0]); if (x.type == B::WRONG) return x; for (int i = 1; i + 1 < n; i += 2) if (!order(x, one(a[i]))) return filled(one(a[i + 1])); return n & 1 ? wrong(B::MISSING) : filled(one(a[n - 1])); }
            case F_TEXTJOIN: {
                const std::string by = asWords(one(a[0])); const V skip = one(a[1]);
                std::string s; bool any = false;
                auto put = [&](const V& v) { if (v.type == B::WRONG) { w = v; return false; } const std::string t = asWords(v); if (t.empty() && skip.n != 0) return true; if (any) s += by; any = true; s += t; return s.size() < 2000; };
                for (int i = 2; i < n; i++) if (a[i].area >= 0) { const B::Area& r = area(a[i]); for (int k = 0; k <= r.r1 - r.r0; k++) for (int m = 0; m <= r.c1 - r.c0; m++) { const B::Cell* c = cell(r, k, m); if (!c) { if (skip.n != 0) continue; } if (!put(of(c))) return w.type == B::WRONG ? w : words(s); } } else if (!put(a[i])) break;
                return w.type == B::WRONG ? w : words(s.substr(0, 2000));
            }
            case F_EXACT: { const V x = one(a[0]), y = one(a[1]); if (x.type == B::WRONG) return x; if (y.type == B::WRONG) return y; return truth(asWords(x) == asWords(y)); }
            case F_COUNT: case F_COUNTA: case F_COUNTBLANK: {
                int k = 0;
                for (int i = 0; i < n; i++) {
                    if (a[i].area >= 0) each(area(a[i]), [&](const B::Cell& c, uint32_t) { k += id == F_COUNT ? c.type == B::NUMBER : c.type != B::EMPTY; return true; });
                    else k += id == F_COUNT ? a[i].type == B::NUMBER : a[i].type != B::EMPTY;
                }
                if (id == F_COUNTBLANK && a[0].area >= 0) { const B::Area& r = area(a[0]); k = (r.r1 - r.r0 + 1) * (r.c1 - r.c0 + 1) - k; }
                return num(k);
            }
            case F_AND: case F_OR: {
                bool all = true, any = false;
                auto see = [&](const V& v) { if (v.type == B::NUMBER || v.type == B::TRUTH) { all &= v.n != 0; any |= v.n != 0; } else if (v.type == B::WRONG) w = v; };
                for (int i = 0; i < n; i++) if (a[i].area >= 0) each(area(a[i]), [&](const B::Cell& c, uint32_t) { see(of(&c)); return true; }); else see(a[i]);
                return w.type == B::WRONG ? w : truth(id == F_AND ? all : any);
            }
            case F_IF: { const V c = one(a[0]); if (c.type == B::WRONG) return c; if (c.type == B::WORDS) return wrong(B::VALUE); if (c.n != 0) return n > 1 ? filled(one(a[1])) : truth(true); return n > 2 ? filled(one(a[2])) : truth(false); }
            case F_IFERROR: { const V v = one(a[0]); return filled(v.type == B::WRONG ? one(a[1]) : v); }
            case F_ISERROR: return truth(one(a[0]).type == B::WRONG);
            case F_ISBLANK: return truth(one(a[0]).type == B::EMPTY);
            case F_ISNUMBER: return truth(one(a[0]).type == B::NUMBER);
            case F_ISTEXT: return truth(one(a[0]).type == B::WORDS);
            case F_ROW: return num((n && a[0].area >= 0 ? area(a[0]).r0 : row) + 1);
            case F_COLUMN: return num((n && a[0].area >= 0 ? area(a[0]).c0 : column) + 1);
            case F_ROWS: return a[0].area < 0 ? num(1) : num(area(a[0]).r1 - area(a[0]).r0 + 1);
            case F_COLUMNS: return a[0].area < 0 ? num(1) : num(area(a[0]).c1 - area(a[0]).c0 + 1);
            case F_SUMIF: case F_COUNTIF: case F_AVERAGEIF: {
                if (a[0].area < 0) return wrong(B::VALUE);
                const V c = one(a[1]);
                if (c.type == B::WRONG) return c;
                const Test t = test(c);
                const B::Area& r = area(a[0]);
                const B::Area& q = n > 2 && a[2].area >= 0 ? area(a[2]) : r;
                double total = 0; int k = 0;
                each(r, [&](const B::Cell& x, uint32_t at) {
                    if (!passes(t, of(&x))) return true;
                    if (id == F_COUNTIF) { k++; return true; }
                    const B::Cell* y = &q == &r ? &x : cell(q, B::rowOf(at) - r.r0, B::columnOf(at) - r.c0);
                    if (y && y->type == B::NUMBER) { total += y->n; k++; }
                    return true;
                });
                return id == F_COUNTIF ? num(k) : id == F_SUMIF ? num(total) : k ? num(total / k) : wrong(B::DIVIDE);
            }
            case F_VLOOKUP: case F_HLOOKUP: case F_MATCH: {
                const V x = one(a[0]);
                if (x.type == B::WRONG) return x;
                if (a[1].area < 0) return wrong(B::VALUE);
                const B::Area& r = area(a[1]);
                const bool down = id == F_VLOOKUP || (id == F_MATCH && r.c0 == r.c1);
                const V m = id == F_MATCH ? n > 2 ? number(a[2]) : num(1) : n > 3 ? number(a[3]) : num(1);
                const int count = down ? r.r1 - r.r0 + 1 : r.c1 - r.c0 + 1;
                int found = -1;
                auto see = [&](const B::Cell& c, int k) {
                    const V v = of(&c);
                    if (v.type == B::EMPTY || v.type == B::WRONG) return true;
                    if (m.n == 0) { if (v.type != x.type) return true; if (x.type == B::WORDS ? like(v.s, x.s) : v.n == x.n) { found = k; return false; } return true; }
                    if (v.type != x.type) return true;
                    const int o = order(v, x);
                    if (m.n > 0 ? o <= 0 : o >= 0) { found = k; return true; }
                    return false;
                };
                if (down) { B::Area l = r; l.c1 = l.c0; each(l, [&](const B::Cell& c, uint32_t at) { return see(c, B::rowOf(at) - r.r0); }); }
                else for (int k = 0; k < count; k++) if (const B::Cell* c = cell(r, 0, k); c && !see(*c, k)) break;
                if (found < 0) return wrong(B::MISSING);
                if (id == F_MATCH) return num(found + 1);
                const V k = number(a[2]);
                if (k.type == B::WRONG) return k;
                if (k.n < 1) return wrong(B::VALUE);
                if (k.n > (down ? r.c1 - r.c0 + 1 : r.r1 - r.r0 + 1)) return wrong(B::REFERENCE);
                return filled(of(down ? cell(r, found, int(k.n) - 1) : cell(r, int(k.n) - 1, found)));
            }
            case F_INDEX: {
                if (a[0].area < 0) return wrong(B::VALUE);
                const B::Area& r = area(a[0]);
                const V i = number(a[1]), k = n > 2 ? number(a[2]) : V();
                if (i.type == B::WRONG) return i;
                if (k.type == B::WRONG) return k;
                int down = int(i.n), along = n > 2 ? int(k.n) : 1;
                if (n < 3 && r.r0 == r.r1) { along = down; down = 1; }
                if (down < 1 || along < 1 || down > r.r1 - r.r0 + 1 || along > r.c1 - r.c0 + 1) return wrong(B::REFERENCE);
                return filled(of(cell(r, down - 1, along - 1)));
            }
            case F_CHOOSE: { const V k = number(a[0]); if (k.type == B::WRONG) return k; return k.n < 1 || int(k.n) >= n ? wrong(B::VALUE) : filled(one(a[int(k.n)])); }
            case F_RANK: {
                const V x = number(a[0]), up = n > 2 ? number(a[2]) : num(0);
                if (x.type == B::WRONG) return x;
                int k = 1; bool there = false;
                if (!numbers(a + 1, 1, w, [&](double y) { there |= y == x.n; k += up.n != 0 ? y < x.n : y > x.n; })) return w;
                return there ? num(k) : wrong(B::MISSING);
            }
            case F_SUMPRODUCT: {
                if (a[0].area < 0) return n == 1 ? number(a[0]) : wrong(B::VALUE);
                const B::Area& r = area(a[0]);
                for (int i = 1; i < n; i++) if (a[i].area < 0 || area(a[i]).r1 - area(a[i]).r0 != r.r1 - r.r0 || area(a[i]).c1 - area(a[i]).c0 != r.c1 - r.c0) return wrong(B::VALUE);
                double t = 0;
                each(r, [&](const B::Cell& c, uint32_t at) {
                    double p = c.type == B::NUMBER ? c.n : 0;
                    if (c.type == B::WRONG) { w = of(&c); return false; }
                    for (int i = 1; i < n && p != 0; i++) { const B::Cell* y = cell(area(a[i]), B::rowOf(at) - r.r0, B::columnOf(at) - r.c0); if (y && y->type == B::WRONG) { w = of(y); return false; } p *= y && y->type == B::NUMBER ? y->n : 0; }
                    t += p;
                    return true;
                });
                return w.type == B::WRONG ? w : num(t);
            }
            case F_CONCATENATE: case F_CONCAT: {
                std::string s;
                for (int i = 0; i < n; i++) if (a[i].area >= 0 && id == F_CONCAT) each(area(a[i]), [&](const B::Cell& c, uint32_t) { s += asWords(of(&c)); return s.size() < 2000; }); else { const V v = one(a[i]); if (v.type == B::WRONG) return v; s += asWords(v); }
                return words(s.substr(0, 2000));
            }
            case F_TRUE: return truth(true);
            case F_FALSE: return truth(false);
            case F_NA: return wrong(B::MISSING);
            case F_PI: return num(3.14159265358979323846);
            case F_RAND: return num(rand() / (double(RAND_MAX) + 1));
            case F_TODAY: return num(std::floor(B::today));
            case F_NOW: return num(B::today);
        }
        // Those that want words first.
        if (id == F_LEN || id == F_LEFT || id == F_RIGHT || id == F_MID || id == F_UPPER || id == F_LOWER || id == F_TRIM || id == F_FIND || id == F_SEARCH || id == F_SUBSTITUTE || id == F_REPT || id == F_VALUE || id == F_PROPER || id == F_REPLACE || id == F_CODE || id == F_DATEVALUE) {
            const V v = one(a[0]);
            if (v.type == B::WRONG) return v;
            std::string s = asWords(v);
            auto starts = [](const std::string& t) { std::vector<size_t> l; for (size_t i = 0; i < t.size(); i++) if ((uint8_t(t[i]) & 0xC0) != 0x80) l.push_back(i); l.push_back(t.size()); return l; };
            if (id == F_VALUE) return number(v);
            if (id == F_DATEVALUE) { double t; B::Look l; return B::number(s, t, &l) && l.format == B::DATE ? num(std::floor(t)) : wrong(B::VALUE); }
            if (id == F_CODE) { if (s.empty()) return wrong(B::VALUE); const uint8_t c = uint8_t(s[0]); return num(c < 0x80 || s.size() < 2 ? c : (c & 0x1F) << 6 | (uint8_t(s[1]) & 0x3F)); }
            if (id == F_PROPER) { bool in = false; for (char& c : s) { if (isLetter(c)) { c = char(in ? c | 32 : c & ~32); in = true; } else in = uint8_t(c) >= 0x80 || c == '\''; } return words(s); }
            if (id == F_UPPER || id == F_LOWER) { for (char& c : s) if (isLetter(c)) c = char(id == F_UPPER ? c & ~32 : c | 32); return words(s); }
            if (id == F_TRIM) { std::string o; for (char c : s) if (c != ' ' || (!o.empty() && o.back() != ' ')) o += c; while (!o.empty() && o.back() == ' ') o.pop_back(); return words(o); }
            if (id == F_FIND || id == F_SEARCH) {
                const V in = one(a[1]), from = n > 2 ? number(a[2]) : num(1);
                if (in.type == B::WRONG) return in;
                if (from.type == B::WRONG) return from;
                std::string t = asWords(in);
                if (id == F_SEARCH) { for (char& c : t) c = upper(c); for (char& c : s) c = upper(c); }
                const auto l = starts(t);
                if (from.n < 1 || from.n > double(l.size())) return wrong(B::VALUE);
                const size_t i = t.find(s, l[size_t(from.n) - 1]);
                return i == t.npos ? wrong(B::VALUE) : num(double(std::lower_bound(l.begin(), l.end(), i) - l.begin()) + 1);
            }
            if (id == F_SUBSTITUTE) {
                const V x = one(a[1]), y = one(a[2]), k = n > 3 ? number(a[3]) : num(0);
                const std::string from = asWords(x), with = asWords(y);
                if (from.empty()) return words(s);
                std::string o; int seen = 0;
                for (size_t i = 0; i < s.size() && o.size() < 2000;) if (s.compare(i, from.size(), from) == 0 && (seen++, k.n == 0 || seen == int(k.n))) { o += with; i += from.size(); } else o += s[i++];
                return words(o);
            }
            if (id == F_LEN) return num(double(starts(s).size()) - 1);
            if (id == F_REPLACE) {
                const V from = number(a[1]), many = number(a[2]), with = one(a[3]);
                for (const V* k : {&from, &many, &with}) if (k->type == B::WRONG) return *k;
                if (from.n < 1 || many.n < 0) return wrong(B::VALUE);
                const auto l = starts(s);
                const size_t i = size_t(std::min(from.n - 1, double(l.size() - 1))), e = size_t(std::min(double(i) + many.n, double(l.size() - 1)));
                return words((s.substr(0, l[i]) + asWords(with) + s.substr(l[e])).substr(0, 2000));
            }
            const V k = n > 1 ? number(a[1]) : num(1), m = n > 2 ? number(a[2]) : num(0);
            if (k.type == B::WRONG) return k;
            if (m.type == B::WRONG) return m;
            if (k.n < 0 || m.n < 0) return wrong(B::VALUE);
            if (id == F_REPT) { std::string o; for (int i = int(std::min(k.n, 2000.0)); i-- && o.size() + s.size() <= 2000;) o += s; return words(o); }
            const auto l = starts(s);
            const size_t all = l.size() - 1, want = size_t(std::min(k.n, 1e6));
            if (id == F_LEFT) return words(s.substr(0, l[std::min(all, want)]));
            if (id == F_RIGHT) return words(s.substr(l[all - std::min(all, want)]));
            if (want < 1) return wrong(B::VALUE);
            const size_t i = std::min(all, want - 1), e = std::min(all, i + size_t(std::min(m.n, 1e6)));
            return words(s.substr(l[i], l[e] - l[i]));
        }
        // And the rest want numbers.
        double x[6] = {};
        for (int i = 0; i < n && i < 6; i++) { const V v = number(a[i]); if (v.type == B::WRONG) return v; x[i] = v.n; }
        const double p = x[0];
        int y, m, d;
        switch (id) {
            case F_NOT: return truth(p == 0);
            case F_ROUND: return num(roundTo(p, int(x[1])));
            case F_ROUNDUP: case F_ROUNDDOWN: case F_TRUNC: {
                double k = std::pow(10, std::clamp(x[1], -15.0, 15.0)), q = std::fabs(p) * k;
                q = id == F_ROUNDUP ? std::ceil(q - q * 1e-15) : std::floor(q + q * 1e-15);
                return num((p < 0 ? -q : q) / k);
            }
            case F_INT: return num(std::floor(p));
            case F_ABS: return num(std::fabs(p));
            case F_SIGN: return num(p > 0 ? 1 : p < 0 ? -1 : 0);
            case F_SQRT: return p < 0 ? wrong(B::NUMERIC) : num(std::sqrt(p));
            case F_MOD: return x[1] == 0 ? wrong(B::DIVIDE) : num(p - x[1] * std::floor(p / x[1]));
            case F_POWER: return num(std::pow(p, x[1]));
            case F_EXP: return num(std::exp(p));
            case F_LN: return p <= 0 ? wrong(B::NUMERIC) : num(std::log(p));
            case F_LOG: return p <= 0 || (n > 1 && (x[1] <= 0 || x[1] == 1)) ? wrong(B::NUMERIC) : num(n > 1 ? std::log(p) / std::log(x[1]) : std::log10(p));
            case F_LOG10: return p <= 0 ? wrong(B::NUMERIC) : num(std::log10(p));
            case F_SIN: return num(std::sin(p));
            case F_COS: return num(std::cos(p));
            case F_TAN: return num(std::tan(p));
            case F_ASIN: return num(std::asin(p));
            case F_ACOS: return num(std::acos(p));
            case F_ATAN: return num(std::atan(p));
            case F_RADIANS: return num(p * 3.14159265358979323846 / 180);
            case F_DEGREES: return num(p * 180 / 3.14159265358979323846);
            case F_DATE: if (std::fabs(p) > 9999 || std::fabs(x[1]) > 100000 || std::fabs(x[2]) > 1e6) return wrong(B::NUMERIC); { const int month = int(p) * 12 + int(x[1]) - 1; return num(B::days(month / 12, month % 12 + 1, 1) + int(x[2]) - 1); }
            case F_TIME: return num(std::fmod((p * 3600 + x[1] * 60 + x[2]) / 86400, 1));
            case F_YEAR: case F_MONTH: case F_DAY: if (p < 0 || p > 2900000) return wrong(B::NUMERIC); B::date(p, y, m, d); return num(id == F_YEAR ? y : id == F_MONTH ? m : d);
            case F_WEEKDAY: { if (p < 0) return wrong(B::NUMERIC); const int k = int(std::fmod(std::floor(p) + 6, 7)); return num(n > 1 && x[1] == 2 ? (k + 6) % 7 + 1 : n > 1 && x[1] == 3 ? (k + 6) % 7 : k + 1); }      // Sunday's 1
            case F_HOUR: return num(std::floor(std::fmod(std::fmod(p, 1) * 24 + 1e-9, 24)));
            case F_MINUTE: return num(std::floor(std::fmod(std::fmod(p, 1) * 1440 + 1e-7, 60)));
            case F_SECOND: return num(std::floor(std::fmod(std::fmod(p, 1) * 86400 + 1e-5, 60)));
            case F_ISEVEN: case F_ISODD: return truth((std::fmod(std::floor(std::fabs(p)), 2) != 0) == (id == F_ISODD));
            case F_ATAN2: return p == 0 && x[1] == 0 ? wrong(B::DIVIDE) : num(std::atan2(x[1], p));
            case F_SINH: return num(std::sinh(p));
            case F_COSH: return num(std::cosh(p));
            case F_TANH: return num(std::tanh(p));
            case F_FACT: { if (p < 0 || p > 170) return wrong(B::NUMERIC); double t = 1; for (int i = 2; i <= int(p); i++) t *= i; return num(t); }
            case F_COMBIN: case F_PERMUT: { const double k = std::floor(x[1]), m2 = std::floor(p); if (k < 0 || m2 < k || m2 > 1e9) return wrong(B::NUMERIC); const double j = id == F_COMBIN ? std::min(k, m2 - k) : k; if (j > 1100) return wrong(B::NUMERIC); double t = 1; for (int i = 1; i <= int(j); i++) t = id == F_COMBIN ? t * (m2 - j + i) / i : t * (m2 - i + 1); return num(id == F_COMBIN && t < 1e15 ? std::floor(t + 0.5) : t); }
            case F_CEILING: case F_FLOOR: { const double k = n > 1 ? std::fabs(x[1]) : 1; if (k == 0) return num(0); const double q = p / k, e = std::fabs(q) * 1e-15; return num((id == F_CEILING ? std::ceil(q - e) : std::floor(q + e)) * k); }
            case F_MROUND: return x[1] == 0 ? num(0) : num(roundTo(p / x[1], 0) * x[1]);
            case F_ODD: case F_EVEN: { double q = std::ceil(std::fabs(p)); if ((std::fmod(q, 2) != 0) != (id == F_ODD)) q++; return num(p < 0 ? -q : q); }
            case F_QUOTIENT: return x[1] == 0 ? wrong(B::DIVIDE) : num(std::trunc(p / x[1]));
            case F_RANDBETWEEN: { const double a0 = std::ceil(p), b0 = std::floor(x[1]); return b0 < a0 ? wrong(B::NUMERIC) : num(std::min(b0, a0 + std::floor(rand() / (double(RAND_MAX) + 1) * (b0 - a0 + 1)))); }
            case F_CHAR: return p < 1 || p > 255 ? wrong(B::VALUE) : words(p < 128 ? std::string(1, char(p)) : std::string{char(0xC0 | int(p) >> 6), char(0x80 | (int(p) & 63))});
            case F_FIXED: { B::Look l; l.format = B::FIXED; l.places = uint8_t(std::clamp(n > 1 ? x[1] : 2.0, 0.0, 9.0)); std::string s = B::showNumber(p, l); if (n > 2 && x[2] != 0) std::erase(s, ','); return words(s); }
            case F_DAYS: return num(std::floor(p) - std::floor(x[1]));
            case F_EDATE: case F_EOMONTH: {
                if (p < 0 || p > 2900000 || std::fabs(x[1]) > 100000) return wrong(B::NUMERIC);
                B::date(p, y, m, d);
                const int month = y * 12 + m - 1 + int(x[1]), last = int(B::days((month + 1) / 12, (month + 1) % 12 + 1, 1) - B::days(month / 12, month % 12 + 1, 1));
                return num(B::days(month / 12, month % 12 + 1, 1) + (id == F_EDATE ? std::min(d, last) : last) - 1);
            }
            case F_WEEKNUM: { if (p < 0 || p > 2900000) return wrong(B::NUMERIC); B::date(p, y, m, d); const double first = B::days(y, 1, 1); const int k = int(std::fmod(first + (n > 1 && x[1] == 2 ? 5 : 6), 7)); return num(std::floor((std::floor(p) - first + k) / 7) + 1); }
            case F_SLN: return x[2] == 0 ? wrong(B::DIVIDE) : num((p - x[1]) / x[2]);
            case F_SYD: return x[2] <= 0 || x[3] < 1 || x[3] > x[2] ? wrong(B::NUMERIC) : num((p - x[1]) * (x[2] - x[3] + 1) * 2 / (x[2] * (x[2] + 1)));
            case F_DDB: { const double by = n > 4 ? x[4] : 2; if (x[2] <= 0 || x[3] < 1 || x[3] > x[2] || x[2] > 10000) return wrong(B::NUMERIC); double left = p, t = 0; for (int i = 0; i < int(x[3]); i++) { t = std::max(0.0, std::min(left * by / x[2], left - x[1])); left -= t; } return num(t); }
            case F_NPER: { const double r = p, pay = x[1] * (1 + r * (n > 4 && x[4] != 0)); if (r == 0) return x[1] == 0 ? wrong(B::DIVIDE) : num(-(x[2] + x[3]) / x[1]); const double q = (pay - x[3] * r) / (pay + x[2] * r); return q <= 0 ? wrong(B::NUMERIC) : num(std::log(q) / std::log(1 + r)); }
            case F_RATE: {
                const double k = p, late = n > 4 && x[4] != 0;
                if (k <= 0) return wrong(B::NUMERIC);
                auto left = [&](double r) { if (std::fabs(r) < 1e-9) return x[2] + x[1] * k + x[3]; const double g = std::pow(1 + r, k); return x[2] * g + x[1] * (1 + r * late) * (g - 1) / r + x[3]; };
                double lo = 0, hi = 0; bool found = false;
                for (double s = 0.001; s < 100 && !found; s *= 1.5) { if (left(hi) * left(s) <= 0 && std::isfinite(left(s))) { lo = hi; hi = s; found = true; } else if (s < 0.99 && left(lo) * left(-s) <= 0) { hi = lo; lo = -s; found = true; } else { hi = s; if (s < 0.99) lo = -s; } }
                if (!found) return wrong(B::NUMERIC);
                for (int i = 0; i < 60; i++) { const double q = (lo + hi) / 2; if (left(lo) * left(q) <= 0) hi = q; else lo = q; }
                return num((lo + hi) / 2);
            }
            case F_PMT: case F_FV: case F_PV: {
                const double r = p, k = x[1], late = 1 + r * (n > 4 && x[4] != 0);
                if (k == 0) return wrong(B::NUMERIC);
                const double g = std::pow(1 + r, k), s = r == 0 ? k : (g - 1) / r * late;
                return num(id == F_PMT ? -(x[2] * g + x[3]) / s : id == F_FV ? -(x[3] * g + x[2] * s) : -(x[3] + x[2] * s) / g);
            }
        }
        return wrong(B::NAME);
    }
    static V filled(V v) { if (v.type == B::EMPTY) return num(0); return v; }

    V run() {
        static std::vector<V> stack;
        stack.clear();
        for (const B::Op& o : f.ops) {
            V r;
            switch (o.what) {
                case NUM: r = num(o.n); break;
                case STR: r = words(f.words[o.at]); break;
                case BOOL: r = truth(o.n != 0); break;
                case ERR: r = wrong(int(o.n)); break;
                case AREA: r.area = o.at; break;
                case NONE_: break;
                case CALL: r = call(o.at, stack.data() + stack.size() - o.count, o.count); stack.resize(stack.size() - o.count); break;
                case NEG: case PCT: r = number(stack.back()); stack.pop_back(); if (r.type == B::NUMBER) r.n = o.what == NEG ? -r.n : r.n / 100; break;
                default: {
                    V b = std::move(stack.back()); stack.pop_back();
                    V a = std::move(stack.back()); stack.pop_back();
                    if (o.what >= JOIN) {
                        a = one(a); b = one(b);
                        if (a.type == B::WRONG) { r = a; break; }
                        if (b.type == B::WRONG) { r = b; break; }
                        if (o.what == JOIN) { r = words((asWords(a) + asWords(b)).substr(0, 2000)); break; }
                        const int k = order(a, b);
                        r = truth(o.what == EQ ? !k : o.what == NE ? k : o.what == LT ? k < 0 : o.what == GT ? k > 0 : o.what == LE ? k <= 0 : k >= 0);
                        break;
                    }
                    a = number(a); b = number(b);
                    if (a.type == B::WRONG) { r = a; break; }
                    if (b.type == B::WRONG) { r = b; break; }
                    switch (o.what) {
                        case ADD: case SUB: {
                            const double y = o.what == SUB ? -b.n : b.n, t = a.n + y;
                            r = num(t != 0 && std::fabs(t) < std::fabs(a.n) * 2e-15 ? 0 : t);           // 0.3-0.1-0.2 is nothing, to anyone but a computer
                            break;
                        }
                        case MUL: r = num(a.n * b.n); break;
                        case DIV: r = b.n == 0 ? wrong(B::DIVIDE) : num(a.n / b.n); break;
                        default: r = num(std::pow(a.n, b.n));
                    }
                }
            }
            stack.push_back(std::move(r));
        }
        return stack.empty() ? wrong(B::NAME) : filled(one(stack.back()));
    }
};
}

const char* const SHEET_FUNCTIONS =
#define F(n) #n " "
    FUNCTIONS(F);
#undef F

// ------------------------------------------------------------ the book

void Book::Table::size(int& rows, int& columns) const { rows = columns = 0; for (auto& [k, c] : cells) if (c.type != EMPTY || !c.text.empty()) { rows = std::max(rows, rowOf(k) + 1); columns = columnOf(k) + 1; } }
Book::Cell Book::Cell::copy() const {
    Cell c;
    c.text = text; c.n = n; c.type = type; c.look = look; c.kept = kept; c.answer = answer;
    if (formula) { c.formula = std::make_unique<Formula>(*formula); c.state = 1; }
    return c;
}
void Book::fresh() { tables.clear(); tables.emplace_back(); tables[0].name = "Sheet1"; lost.clear(); names.clear(); usualFace = "Calibri"; usualSize = 22; }
size_t Book::count() const { size_t n = 0; for (auto& t : tables) n += t.cells.size(); return n; }
int Book::tableOf(std::string_view n) const { for (size_t i = 0; i < tables.size(); i++) if (!compare(tables[i].name, n)) return int(i); return -1; }

std::string Book::columnName(int c) { std::string s; for (c++; c > 0; c = (c - 1) / 26) s.insert(s.begin(), char('A' + (c - 1) % 26)); return s; }
std::string Book::quoted(const std::string& n) {
    bool plain = !n.empty() && !isDigit(n[0]);
    for (char c : n) plain &= isLetter(c) || isDigit(c) || c == '_';
    size_t i = 0; Corner k;
    if (plain && (corner(n, i, k) && i == n.size())) plain = false;         // a table called A1
    if (plain) return n;
    std::string s = "'";
    for (char c : n) { if (c == '\'') s += c; s += c; }
    return s + "'";
}
std::string Book::moved(std::string_view f, int rows, int columns) {
    return rewrite(f, [&](Place& p) {
        for (Corner* k : {&p.a, &p.b}) { if (!k->fixedR && k->r >= 0) { k->r += rows; if (k->r < 0) return false; } if (!k->fixedC) { k->c += columns; if (k->c < 0) return false; } }
        return true;
    });
}

bool Book::reads(int t, std::string_view s) const { Formula f; Reader r{*this, t, s, f}; r.all(); return !r.bad; }
int Book::order(const Cell& a, const Cell& b) { return Worker::order(Worker::of(&a), Worker::of(&b)); }
void Book::prepare(int t, Cell& c) const {
    c.formula = nullptr;
    if (c.text.size() < 2 || c.text[0] != '=') return;
    auto f = std::make_unique<Formula>();
    Reader r{*this, t, c.text, *f};
    r.all();
    if (r.bad) { f->ops.clear(); f->areas.clear(); f->words.clear(); f->ops.push_back({ERR, 0, 0, NAME}); }
    else c.kept = false;
    if (c.kept) return;                              // it has an answer already, which is the best there is
    f->ops.shrink_to_fit(); f->areas.shrink_to_fit();
    c.formula = std::move(f);
    c.state = 1;
}

void Book::put(int t, int r, int c, Cell&& cell) {
    auto& cells = tables[size_t(t)].cells;
    const uint32_t k = key(r, c);
    if (cell.plain()) { cells.erase(k); return; }
    cell.fresh = false;
    cells[k] = std::move(cell);
}

void Book::enter(int t, int r, int c, std::string_view s) {
    Cell n;
    if (const Cell* was = tables[size_t(t)].at(r, c)) n.look = was->look;
    Look l;
    double v;
    if (s.empty()) {}
    else if (s[0] == '=' && s.size() > 1) {
        n.text = std::string(s);
        // Capitals, except in what's quoted.
        bool in = false;
        for (char& ch : n.text) { if (ch == '"' || ch == '\'') in = !in; else if (!in) ch = upper(ch); }
        n.text = rewrite(n.text, [&](Place& q) { if (q.hasTable) if (const int k = tableOf(q.table); k >= 0) q.table = tables[size_t(k)].name; return true; });
        prepare(t, n);
        // What its look should be, from the first place in it that has one.
        if (n.look.format == PLAIN) {
            const bool count = n.text.compare(0, 6, "=COUNT") == 0;
            if (n.formula && !count) for (auto& a : n.formula->areas) if (const Cell* x = tables[size_t(a.table)].at(a.r0, a.c0); x && x->look.format != PLAIN) { n.look.format = x->look.format; n.look.places = x->look.places; break; }
            if (n.text.compare(0, 6, "=TODAY") == 0 || n.text.compare(0, 6, "=DATE(") == 0) { n.look.format = DATE; n.look.places = 0; }
        }
    }
    else if (s[0] == '\'') { n.type = WORDS; n.text = std::string(s.substr(1)); if (n.text.empty()) n.type = EMPTY; }
    else if (number(s, v, &l)) { n.type = NUMBER; n.n = v; if (l.format != PLAIN && (n.look.format == PLAIN || (n.look.format == FIXED && l.format != FIXED))) { n.look.format = l.format; n.look.places = l.places; } else if (l.format == PLAIN && (n.look.format == DATE || n.look.format == TIME)) { n.look.format = PLAIN; n.look.places = 2; } }
    else if (!compare(s, "TRUE") || !compare(s, "FALSE")) { n.type = TRUTH; n.n = (s[0] | 32) == 't'; }
    else { n.type = WORDS; n.text = std::string(s); }
    put(t, r, c, std::move(n));
}

std::string Book::typed(const Cell& c) const {
    if (c.isFormula()) return c.text;
    char s[40];
    switch (c.type) {
        case NUMBER:
            if (c.look.format == DATE || c.look.format == TIME) {
                int y, m, d;
                date(c.n, y, m, d);
                const int minutes = int(std::fmod(c.n, 1) * 1440 + 0.5);
                if (c.look.format == TIME && c.n >= 0 && c.n < 1) { snprintf(s, sizeof s, "%02d:%02d", minutes / 60 % 24, minutes % 60); return s; }
                if (std::floor(c.n) == c.n && c.n > 0) { snprintf(s, sizeof s, "%02d/%02d/%d", d, m, y); return s; }
            }
            if (c.look.format == PERCENT) { snprintf(s, sizeof s, "%.12g%%", c.n * 100); return s; }
            snprintf(s, sizeof s, "%.15g", c.n);
            return s;
        case TRUTH: return c.n != 0 ? "TRUE" : "FALSE";
        case WORDS: { double n; const bool like = number(c.text, n, nullptr) || c.text[0] == '=' || c.text[0] == '\'' || !compare(c.text, "TRUE") || !compare(c.text, "FALSE"); return like ? "'" + c.text : c.text; }
        default: return "";
    }
}

// ------------------------------------------------------------ what depends on what

void Book::settle(int t, uint32_t k) {
    static std::vector<std::pair<int16_t, uint32_t>> stack;
    stack.clear();
    stack.push_back({int16_t(t), k});
    while (!stack.empty()) {
        const auto [table, at] = stack.back();
        auto i = tables[size_t(table)].cells.find(at);
        if (i == tables[size_t(table)].cells.end() || (i->second.state != 1 && i->second.state != 2) || !i->second.formula) { stack.pop_back(); continue; }
        Cell& c = i->second;
        if (c.state == 2) {                          // all that it needs has been seen to
            work(table, c, at);
            c.state = 0;
            stack.pop_back();
            continue;
        }
        c.state = 2;
        for (const Area& a : c.formula->areas) {
            auto& cells = tables[size_t(a.table)].cells;
            int top = a.r0;
            bool clear = true;                       // whether all of it's been worked out
            if (!a.one) for (const Area& x : seen) if (starts(x, a) && (x.r1 >= a.r1 || a.c0 == a.c1)) top = std::max(top, x.r1 + 1);
            if (top > a.r1) continue;
            for (int col = a.c0; col <= a.c1; col++) {
                auto j = cells.lower_bound(key(top, col));
                if (j == cells.end()) break;
                if (columnOf(j->first) > col) { col = columnOf(j->first) - 1; continue; }
                for (const uint32_t e = key(a.r1, col); j != cells.end() && j->first <= e; ++j) {
                    Cell& x = j->second;
                    if (x.state == 1 && x.formula) { stack.push_back({a.table, j->first}); clear = false; }
                    else if (x.state == 2) { clear = false;       // it goes round and round
                        // (Unless it's only waiting further down the pile for another reason, which it can't be: whatever's waiting needs this.)
                        x.type = c.type = WRONG; x.n = c.n = ROUND_AND_ROUND; x.fresh = c.fresh = false;
                        x.answer.clear(); c.answer.clear();
                        c.state = 4;
                    }
                }
            }
            if (clear && !a.one) ::put(seen, seenAt, a);
        }
        if (c.state == 4) c.state = 0;
    }
}

void Book::work(int t, Cell& c, uint32_t k) {
    (void)t;
    V v = Worker{*this, *c.formula, rowOf(k), columnOf(k)}.run();
    c.type = v.type; c.n = v.n; c.answer = v.type == WORDS ? std::move(v.s) : std::string();
    c.fresh = false;
}

void Book::settleAll() { forget(); int n = 0; for (size_t t = 0; t < tables.size(); t++) for (auto& [k, c] : tables[t].cells) if (c.state == 1 && c.formula) { settle(int(t), k); if (!(++n & 31)) breathe(); } }
void Book::workOut() { for (auto& t : tables) for (auto& [k, c] : t.cells) if (c.formula) c.state = 1; settleAll(); }

// Marks everything that needs working out again after what's in the queue has changed, and does it.
void Book::spread(std::vector<std::pair<int, uint32_t>>& queue) {
    struct F { int t; uint32_t k; Cell* c; };
    std::vector<F> all;
    for (size_t t = 0; t < tables.size(); t++) for (auto& [k, c] : tables[t].cells) if (c.formula && c.state == 0) all.push_back({int(t), k, &c});
    for (size_t i = 0; i < queue.size() && !all.empty(); i++) {
        // With a lot to look for, it's quicker to do the lot.
        if (i >= 60) { workOut(); return; }
        const int t = queue[i].first, r = rowOf(queue[i].second), c = columnOf(queue[i].second);
        for (size_t j = 0; j < all.size();) {
            bool uses = false;
            for (const Area& a : all[j].c->formula->areas) if (a.table == t && r >= a.r0 && r <= a.r1 && c >= a.c0 && c <= a.c1) { uses = true; break; }
            if (!uses) { j++; continue; }
            all[j].c->state = 1;
            queue.push_back({all[j].t, all[j].k});
            all[j] = all.back(); all.pop_back();
        }
    }
    settleAll();
}
void Book::changed(int t, int r, int c) { std::vector<std::pair<int, uint32_t>> q{{t, key(r, c)}}; spread(q); }
void Book::changedArea(int t, int r0, int c0, int r1, int c1) {
    if ((r1 - r0 + 1) * (c1 - c0 + 1) > 40) { workOut(); return; }
    std::vector<std::pair<int, uint32_t>> q;
    for (int c = c0; c <= c1; c++) for (int r = r0; r <= r1; r++) q.push_back({t, key(r, c)});
    spread(q);
}

// ------------------------------------------------------------ rows, columns and tables

void Book::insert(int t, bool rows, int at, int n) {
    Table& tab = tables[size_t(t)];
    std::map<uint32_t, Cell> to;
    while (!tab.cells.empty()) {
        auto h = tab.cells.extract(tab.cells.begin());
        int r = rowOf(h.key()), c = columnOf(h.key());
        int& x = rows ? r : c;
        if (x >= at) { if (n < 0 && x < at - n) continue; x += n; if (x >= (rows ? ROWS : COLUMNS)) continue; }
        h.key() = key(r, c);
        to.insert(to.end(), std::move(h));
    }
    tab.cells = std::move(to);
    if (!rows) { std::map<int, uint16_t> w; for (auto& [c, v] : tab.widths) { int x = c; if (x >= at) { if (n < 0 && x < at - n) continue; x += n; } if (x < COLUMNS) w[x] = v; } tab.widths = std::move(w); }
    // And every formula that has any of it in.
    everyPlace([&](Place& p, size_t k) {
        if ((p.hasTable ? tableOf(p.table) : int(k)) != t) return true;
        int &a = rows ? p.a.r : p.a.c, &b = rows ? p.b.r : p.b.c;
        if (a < 0) return true;
        if (n > 0) { if (a >= at) a += n; if (b >= at) b += n; return true; }
        const int end = at - n;
        if (a >= at && b < end) return false;        // it's all gone
        if (a >= end) a += n; else if (a >= at) a = at;
        if (b >= end) b += n; else if (b >= at) b = at - 1;
        return true;
    });
    for (auto& g : tab.graphs) { int& x = rows ? g.r : g.c; if (x >= at) x = std::max(at, x + n); x = std::min(x, (rows ? ROWS : COLUMNS) - 1); }
    workOut();
}
template <class F> void Book::everyPlace(F f) {
    for (auto& n : names) n.place = rewrite(n.place, [&](Place& p) { return f(p, 0); });
    std::erase_if(names, [](const Name& n) { return n.place == "#REF!"; });
    for (size_t k = 0; k < tables.size(); k++) {
        auto each = [&](Place& p) { return f(p, k); };
        for (auto& [key, c] : tables[k].cells) if (c.isFormula()) { std::string w = rewrite(c.text, each); if (w != c.text || c.formula) { c.text = std::move(w); prepare(int(k), c); } }
        for (auto& g : tables[k].graphs) {
            for (auto& s : g.series) {
                Range r;
                for (std::string* w : {&s.values, &s.labels, &s.name}) if (range(int(k), *w, r)) *w = rewrite(*w, each);
            }
            // One whose numbers have gone goes too.
            std::erase_if(g.series, [](const Series& s) { return s.values == "#REF!"; });
            for (auto& s : g.series) { if (s.labels == "#REF!") s.labels.clear(); if (s.name == "#REF!") s.name.clear(); }
        }
    }
}
int Book::named(std::string_view n) const { for (size_t i = 0; i < names.size(); i++) if (!compare(names[i].name, n)) return int(i); return -1; }
bool Book::canName(std::string_view n) {
    if (n.empty() || n.size() > 60 || !(isLetter(n[0]) || n[0] == '_') || !compare(n, "TRUE") || !compare(n, "FALSE") || !compare(n, "R") || !compare(n, "C")) return false;
    size_t letters = 0, i = 0;
    for (char c : n) if (!isLetter(c) && !isDigit(c) && c != '_' && c != '.') return false;
    while (letters < n.size() && isLetter(n[letters])) letters++;
    for (i = letters; i < n.size() && isDigit(n[i]); i++) {}
    return !(i == n.size() && letters < 4 && i > letters);       // it'd be a cell, here or in Excel
}
void Book::readAgain() { for (size_t k = 0; k < tables.size(); k++) for (auto& [key, c] : tables[k].cells) if (c.isFormula()) { const bool kept = c.kept; prepare(int(k), c); if (kept && c.formula) c.kept = false; } workOut(); }
void Book::rename(int which, const std::string& to) {
    const std::string was = names[size_t(which)].name;
    if (to.empty()) names.erase(names.begin() + which); else names[size_t(which)].name = to;
    if (!to.empty()) for (auto& t : tables) for (auto& [key, c] : t.cells) if (c.isFormula()) {
        std::string o;
        const std::string& s = c.text;
        for (size_t i = 0; i < s.size();) {          // each word that's it, outside quotes
            if (s[i] == '"' || s[i] == '\'') { const size_t e = std::min(s.find(s[i], i + 1), s.size() - 1); o += s.substr(i, e - i + 1); i = e + 1; continue; }
            size_t e = i;
            while (e < s.size() && (isLetter(s[e]) || isDigit(s[e]) || s[e] == '_' || s[e] == '.')) e++;
            if (e == i) { o += s[i++]; continue; }
            o += e < s.size() && (s[e] == '(' || s[e] == '!') ? s.substr(i, e - i) : !compare(std::string_view(s).substr(i, e - i), was) ? to : s.substr(i, e - i);
            i = e;
        }
        c.text = std::move(o);
    }
    readAgain();
}
void Book::addTable(const std::string& n) { tables.emplace_back(); tables.back().name = n; }
void Book::removeTable(int t) {
    const std::string gone = tables[size_t(t)].name;
    everyPlace([&](Place& p, size_t) { return !p.hasTable || compare(p.table, gone); });
    tables.erase(tables.begin() + t);
    for (size_t k = 0; k < tables.size(); k++) for (auto& [key, c] : tables[k].cells) if (c.formula) prepare(int(k), c);          // the tables' numbers have changed
    workOut();
}
void Book::renameTable(int t, const std::string& n) {
    const std::string was = tables[size_t(t)].name;
    everyPlace([&](Place& p, size_t) { if (p.hasTable && !compare(p.table, was)) p.table = n; return true; });
    tables[size_t(t)].name = n;
    for (size_t k = 0; k < tables.size(); k++) for (auto& [key, c] : tables[k].cells) if (c.formula) prepare(int(k), c);
}

bool Book::range(int t, std::string_view s, Range& to) const {
    Place p;
    size_t i = 0;
    if (s.size() < 2 || !place(s, i, p) || i != s.size()) return false;
    to = {p.hasTable ? tableOf(p.table) : t, std::min(p.a.r, p.b.r), std::min(p.a.c, p.b.c), std::max(p.a.r, p.b.r), std::max(p.a.c, p.b.c)};
    if (to.t < 0 || to.t >= int(tables.size())) return false;
    if (to.r0 < 0) { int rows, columns; tables[size_t(to.t)].size(rows, columns); to.r0 = 0; to.r1 = std::max(0, rows - 1); }
    return to.r1 < ROWS && to.c1 < COLUMNS;
}
std::string Book::placeOf(const Range& a) const {
    std::string s = quoted(tables[size_t(a.t)].name) + "!";
    const Corner p{a.r0, a.c0, true, true}, q{a.r1, a.c1, true, true};
    ::put(s, p);
    if (a.size() > 1) { s += ':'; ::put(s, q); }
    return s;
}
std::string Book::wordsOf(int t, const std::string& name) const {
    Range r;
    if (!range(t, name, r)) return name;
    std::string s;
    for (int i = 0; i < std::min(r.size(), 6); i++) if (const Cell* c = in(r, i); c && c->type != EMPTY) { if (!s.empty()) s += ' '; s += show(*c); }
    return s;
}
std::vector<int32_t> Book::colours{-1};
bool Book::sized = false;
std::vector<std::string> Book::faces{""};
uint8_t Book::face(const std::string& n) { if (n.empty()) return 0; for (size_t i = 1; i < faces.size(); i++) if (faces[i] == n) return uint8_t(i); if (faces.size() > 60) return 0; faces.push_back(n); return uint8_t(faces.size() - 1); }
uint8_t Book::colour(int32_t c) {
    if (c < 0) return 0;
    size_t best = 1; int off = 1 << 30;
    for (size_t i = 1; i < colours.size(); i++) { int d = 0; for (int k = 0; k < 24; k += 8) d += std::abs((colours[i] >> k & 255) - (c >> k & 255)); if (d < off) { off = d; best = i; } }
    if (off && colours.size() < 256) { colours.push_back(c); best = colours.size() - 1; }
    return uint8_t(best);
}

// ------------------------------------------------------------ numbers and dates

double Book::days(int y, int m, int d) {
    y += (m - 1) / 12; m = (m - 1) % 12 + 1;
    const int a = (14 - m) / 12, yy = y + 4800 - a, mm = m + 12 * a - 3;
    const int j = d + (153 * mm + 2) / 5 + 365 * yy + yy / 4 - yy / 100 + yy / 400 - 32045 - 2415019;
    return j;                                        // (Excel thinks there was a 29 February 1900, but that's before anyone's sums.)
}
void Book::date(double n, int& y, int& m, int& d) {
    int j = int(std::floor(n)) + 2415019 + 32044;
    const int g = j / 146097, dg = j % 146097, c = (dg / 36524 + 1) * 3 / 4, dc = dg - c * 36524, b = dc / 1461, db = dc % 1461, a = (db / 365 + 1) * 3 / 4, da = db - a * 365;
    const int yy = g * 400 + c * 100 + b * 4 + a, mm = (da * 5 + 308) / 153 - 2;
    d = da - (mm + 4) * 153 / 5 + 122 + 1;
    y = yy - 4800 + (mm + 2) / 12;
    m = (mm + 2) % 12 + 1;
}

bool Book::number(std::string_view s, double& n, Look* l) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    if (s.empty() || s.size() > 30) return false;
    Look k;
    bool minus = false, percent = false, commas = false;
    std::string_view t = s;
    auto money = [&] {
        if (t.substr(0, 2) == "\xC2\xA3") { t.remove_prefix(2); k.format = POUNDS; } else if (t.substr(0, 3) == "\xE2\x82\xAC") { t.remove_prefix(3); k.format = EUROS; } else if (!t.empty() && t[0] == '$') { t.remove_prefix(1); k.format = DOLLARS; }
    };
    if (t.size() > 2 && t.front() == '(' && t.back() == ')') { minus = true; t = t.substr(1, t.size() - 2); }
    money();
    if (!t.empty() && (t[0] == '-' || t[0] == '+')) { minus ^= t[0] == '-'; t.remove_prefix(1); }
    if (k.format == PLAIN) money();
    if (!t.empty() && t.back() == '%') { percent = true; t.remove_suffix(1); k.format = PERCENT; }
    char b[32]; size_t z = 0;
    int digits = 0, after = -1, group = 0;
    bool good = !t.empty(), e = false;
    for (size_t i = 0; good && i < t.size(); i++) {
        const char c = t[i];
        if (isDigit(c)) { digits++; group++; if (after >= 0 && !e) after++; b[z++] = c; }
        else if (c == '.' && after < 0 && !e) { good = !commas || group == 3; after = 0; b[z++] = c; }
        else if (c == ',' && digits && after < 0 && !e) { good = commas ? group == 3 : group <= 3; commas = true; group = 0; }
        else if ((c | 32) == 'e' && digits && !e && i + 1 < t.size()) { e = true; b[z++] = c; if (t[i + 1] == '-' || t[i + 1] == '+') b[z++] = t[++i]; good = i + 1 < t.size() && isDigit(t[i + 1]); }
        else good = false;
    }
    if (good && commas && after < 0) good = group == 3;
    if (good && digits) {
        b[z] = 0;
        n = strtod(b, nullptr);
        if (minus) n = -n;
        if (percent) n /= 100;
        if (commas && k.format == PLAIN) k.format = FIXED;
        k.places = uint8_t(std::clamp(after, 0, 9));
        if (k.format == POUNDS || k.format == DOLLARS || k.format == EUROS) k.places = after > 0 ? 2 : 0;
        if (l) *l = k;
        return std::isfinite(n);
    }
    // 25/12/2026, 25-12-26, 2026-12-25, 25 Dec 2026, 25 Dec; and 10:30.
    int v[3] = {}, count = 0, month = 0, long4 = -1;
    char way = 0;
    for (size_t i = 0; i < s.size();) {
        if (isDigit(s[i])) { if (count == 3) return false; const size_t f = i; while (i < s.size() && isDigit(s[i])) { if (i - f >= 4) return false; v[count] = v[count] * 10 + (s[i++] - '0'); } if (i - f == 4) long4 = count; count++; }
        else if (isLetter(s[i])) {
            const size_t f = i; while (i < s.size() && isLetter(s[i])) i++;
            static const char* const M[] = {"JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
            if (month || i - f < 3 || count != 1) return false;
            for (int m = 0; m < 12; m++) if (i - f <= strlen(M[m]) && !compare(s.substr(f, i - f), std::string_view(M[m]).substr(0, i - f))) month = m + 1;
            if (!month) return false;
        } else if (s[i] == '/' || s[i] == '-' || s[i] == ':' || s[i] == ' ' || s[i] == '.') { if (s[i] != ' ') { if (way && way != s[i]) return false; way = s[i]; } else if (!month && way != 0) return false; i++; }
        else return false;
    }
    if (way == ':') {
        if (count < 2 || month || v[1] > 59 || v[2] > 59) return false;
        n = (v[0] * 3600.0 + v[1] * 60 + v[2]) / 86400;
        if (l) { l->format = TIME; l->places = 0; }
        return true;
    }
    int y, m, d;
    if (month) { if (count < 1 || count > 2) return false; d = v[0]; m = month; y = count > 1 ? v[1] : -1; }
    else if (way == '.' || !way || count != 3) { if (count != 2 || way != '/') return false; d = v[0]; m = v[1]; y = -1; }
    else if (long4 == 0) { y = v[0]; m = v[1]; d = v[2]; } else { d = v[0]; m = v[1]; y = v[2]; }
    if (y < 0) { int a, c; date(today, y, a, c); if (y < 1900) y = 2026; } else if (y < 100) y += y < 50 ? 2000 : 1900;
    static const uint8_t LONG[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12 || d < 1 || d > LONG[m - 1] || y < 1900 || (m == 2 && d == 29 && (y % 4 || (y % 100 == 0 && y % 400)))) return false;
    n = days(y, m, d);
    if (l) { l->format = DATE; l->places = 0; }
    return true;
}

std::string Book::showNumber(double n, const Look& l) {
    char s[48];
    if (l.format == PLAIN) {
        if (std::fabs(n) < 2e9 && n == double(int32_t(n))) return std::to_string(int32_t(n));
        snprintf(s, sizeof s, "%.10g", n);
        return s;
    }
    if (l.format == DATE) {
        static const char* const M[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        if (n < 0 || n > 2900000) return "#####";
        int y, m, d;
        date(n, y, m, d);
        static const char* const LONG[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
        static const char* const WEEK[] = {"Sat", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri"};
        switch (l.places) {
            case 1: snprintf(s, sizeof s, "%02d/%02d/%d", d, m, y); break;
            case 2: snprintf(s, sizeof s, "%d %s %d", d, LONG[m - 1], y); break;
            case 3: snprintf(s, sizeof s, "%s %d", M[m - 1], y); break;
            case 4: snprintf(s, sizeof s, "%s %d %s", WEEK[int(std::fmod(std::floor(n), 7))], d, M[m - 1]); break;
            default: snprintf(s, sizeof s, "%d %s %d", d, M[m - 1], y);
        }
        return s;
    }
    if (l.format == HIDDEN) return "";
    if (l.format == SCIENCE) { snprintf(s, sizeof s, "%.*E", std::min<int>(l.places, 9), n); return s; }
    if (l.format == TIME && !(std::fabs(n) < 1e6)) return "#####";
    if (l.format == TIME) { const int m = int(std::fmod(std::fabs(n), 1) * 1440 + 0.5), h = int(std::floor(std::fabs(n))) * 24 + m / 60; snprintf(s, sizeof s, "%02d:%02d", h > 24 && n > 1000 ? h % 24 : h, m % 60); return s; }
    if (l.format == PERCENT) n *= 100;
    const bool minus = n < 0;
    double x = std::fabs(n);
    const int places = std::min<int>(l.places, 9);
    std::string o;
    if (x < 1e9) {                                   // the quick way
        uint32_t k = 1;
        for (int i = 0; i < places; i++) k *= 10;
        uint32_t whole = uint32_t(x), part = 0;
        double f = (x - whole) * k;
        f += f * 1e-12 + 0.5 + (x * k) * 1e-15;
        part = uint32_t(f);
        if (part >= k) { part -= k; whole++; }
        o = std::to_string(whole);
        for (int i = int(o.size()) - 3; i > 0; i -= 3) o.insert(size_t(i), ",");
        if (places) { std::string p = std::to_string(part); o += '.'; o.append(size_t(places) - p.size(), '0'); o += p; }
        if (minus && (whole || part)) o.insert(0, "-");
    } else if (x > 1e15) { snprintf(s, sizeof s, "%.6g", n); return s; }
    else {
        snprintf(s, sizeof s, "%.*f", places, x);
        o = s;
        for (int i = int(o.find('.') == o.npos ? o.size() : o.find('.')) - 3; i > 0; i -= 3) o.insert(size_t(i), ",");
        if (minus) o.insert(0, "-");
    }
    if (l.format == PERCENT) return o + "%";
    const char* sign = l.format == POUNDS ? "\xC2\xA3" : l.format == DOLLARS ? "$" : l.format == EUROS ? "\xE2\x82\xAC" : "";
    o.insert(o[0] == '-' ? 1 : 0, sign);
    return o;
}

const std::string& Book::show(const Cell& c) const {
    static const std::string NOTHING;
    if (c.look.format == HIDDEN) return NOTHING;
    if (c.type == WORDS) return c.words();
    if (c.fresh) return c.shown;
    c.fresh = true;
    switch (c.type) {
        case NUMBER: c.shown = showNumber(c.n, c.look); break;
        case TRUTH: c.shown = c.n != 0 ? "TRUE" : "FALSE"; break;
        case WRONG: c.shown = WRONGS[std::clamp(int(c.n), 0, 7)]; break;
        default: c.shown.clear();
    }
    return c.shown;
}

Book::Kind Book::kindOf(const std::string& n) {
    std::string e = n.substr(std::min(n.size(), n.rfind('.')));
    for (char& c : e) c = upper(c);
    return e == ".XLSX" ? XLSX : e == ".ODS" ? ODS : e == ".CSV" ? CSV : OTHER;
}
