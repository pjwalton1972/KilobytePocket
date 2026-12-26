// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sheet: a small spreadsheet, whose files are Excel's, OpenOffice's or commas. Like Words, it's made to keep up: only what depends
// on a change is worked out, and only the rows that look different are drawn.
#include "sheet.h"
#include "book.h"
#include "document.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "graph.h"
#include "hardware.h"
#include "pages.h"
#include "passwords.h"
#include "picture.h"
#include "preview.h"
#include "sheetpages.h"
#include "styles.h"
#include "ui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace {
using namespace ui;
using B = Book;
constexpr int BAR = 26, HEADS = 17, GRID = BAR + HEADS, FOOT = 220, SIDE = 40, NAME = 62, MOST_ROWS = 14;
const FileUse USE = {"Sheet", "SHEETS", "New sheet", {{".xlsx", "Excel"}, {".ods", "OpenOffice"}, {".csv", "Commas"}}, GO_SHEET};

struct At { int r = 0, c = 0; bool operator==(const At&) const = default; };
struct Box { int r0, c0, r1, c1; bool one() const { return r0 == r1 && c0 == c1; } };

class Sheet {
public:
    explicit Sheet(Fat& f) : card(f) {}

    int run() {
        self = this;
        leaving = [] { if (self->open) self->save(); };
        B::breathe = picture::breathe = pages::breathe = poll;
        int go = 0;
        std::string note;
        for (FilePlace place;;) {
            const Chosen c = chooseFile(card, USE, place, go, note);
            if (c == Chosen::LEAVE) break;
            file = place;
            if (!load(c == Chosen::FRESH, note)) continue;
            open = true;
            draw();
            while (!done) {
                const Event e = wait();
                if (e.kind == Event::TICK) tick(); else if (e.kind == Event::KEY) key(e); else if (e.kind != Event::DATA) pen(e);
            }
            const bool saved = save();
            open = false;
            place = file;
            if (!saved && changed) note = "The last changes couldn't be saved";
            past.clear(); future.clear();
            book.fresh();
            if (then) { go = then; break; }
        }
        leaving = nullptr; letters::forget();
        return go;
    }

private:
    static Sheet* self;
    Fat& card;
    Book book;
    FilePlace file;
    Lock lock;
    bool open = false, done = false;
    int then = 0, tab = 0;
    At at, from;                                     // the cursor, and the other corner of what's chosen
    int top = 0, left = 0;                           // the first row and column after the ones that stay
    bool changed = false, failed = false, asked = false, askedCommas = false;
    int since = 0, dayWas = 0;
    std::string says, sought;

    // While something's being typed:
    bool typing = false, over = false;               // over: it began by typing over what was there, so the arrows leave
    Field field;
    bool pointing = false;                           // the arrows are choosing a place to go in the sum
    At point, pointFrom; size_t pointAt = 0;
    bool tabbed = false; int tabsFrom = 0;

    struct Drawn { int row = -1; uint32_t check = 0; } drawn[MOST_ROWS];
    uint32_t headsWas = 0, barWas = 0; std::string foot;

    B::Table& table() { return book.tables[size_t(tab)]; }
    const B::Table& table() const { return book.tables[size_t(tab)]; }
    Box chosen() const { return {std::min(at.r, from.r), std::min(at.c, from.c), std::max(at.r, from.r), std::max(at.c, from.c)}; }
    // The same, but no further than there's anything: whole columns are nearly all empty.
    Box used() const { Box b = chosen(); int r, c; table().size(r, c); b.r1 = std::max(b.r0, std::min(b.r1, std::max(r - 1, b.r0 + 30))); b.c1 = std::max(b.c0, std::min(b.c1, std::max(c - 1, b.c0 + 10))); return b; }

    static double clockDays() { const Now n = now(); return B::days(n.year, n.month + 1, n.day) + (n.hour * 60 + n.minute) / 1440.0; }

    // ------------------------------------------------ files

    bool load(bool fresh, std::string& note) {
        B::today = clockDays(); dayWas = now().day;
        book.fresh();
        at = from = At(); top = left = tab = 0; then = 0; since = 0;
        changed = failed = done = asked = askedCommas = typing = pointing = false; says.clear();
        lock.forget();
        if (fresh) file.name.clear();
        else {
            fill(0, FOOT + 1, W, H - FOOT - 1, 0);
            ui::text(10, FOOT + 1, "Opening it", SMALL);
            std::string raw;
            const char* why = nullptr;
            if (!card.read(file.folder, file.name, raw)) why = "It can't be read from the card";
            else if (raw.size() >= Fat::BIGGEST) why = "It's too big to open here";
            else if (!unlock(raw, lock, file.name, why)) { if (!why) return false; }
            else why = book.read(raw, B::kindOf(file.name));
            if (why) { note = "\u201C" + file.name + "\u201D didn't open. " + why; book.fresh(); return false; }
            if (!book.lost.empty()) says = "Not shown here: " + book.lost;
        }
        return true;
    }

    bool save() {
        if (typing) commit(0, 0);
        if (!changed) return true;
        const Now t = now();
        if (file.name.empty()) {
            if (!book.count()) return true;
            std::string title;
            for (auto& [k, c] : book.tables[0].cells) if (c.type == B::WORDS && !c.isFormula()) { title = c.text; break; }
            card.makeFolder(USE.folder, t.dos);
            file = {USE.folder, freshName(card, USE.folder, title.empty() ? "Sheet" : title, ".xlsx")};
        }
        if (!card.write(file.folder, file.name, lockUp(book.write(B::kindOf(file.name), t.dos), lock), t.dos)) { failed = true; since = -30; status(); return false; }
        changed = failed = false;
        status();
        return true;
    }
    void saveAs() {
        FilePlace p = file;
        if (p.name.empty()) p.name = freshName(card, USE.folder, "Sheet", ".xlsx");
        card.makeFolder(USE.folder, now().dos);
        if (askName(card, USE, p)) { file = p; if (B::kindOf(p.name) != B::XLSX) lock.forget(); changed = asked = askedCommas = true; says.clear(); save(); if (B::kindOf(file.name) == B::CSV) says = "Commas only keep the first table's answers, not its sums or looks"; }
        draw();
    }
    bool allowed() {
        if (!asked && !book.lost.empty() && !file.name.empty()) {
            const int a = ask("Keep the original as it is?", fitted("These would go: " + book.lost, 440), "Change a copy", "Change this one", 0);
            if (a < 0) { draw(); return false; }
            asked = true;
            if (a == 0) {
                card.makeFolder(USE.folder, now().dos);
                const size_t dot = file.name.rfind('.');
                file = {USE.folder, freshName(card, USE.folder, file.name.substr(0, dot) + " (Psion)", file.name.substr(dot))};
            }
            says.clear();
            draw();
        }
        return true;
    }
    // A file of commas has nowhere to put a sum.
    void commas() {
        if (askedCommas || file.name.empty() || B::kindOf(file.name) != B::CSV) return;
        askedCommas = true;
        if (ask("Make it an Excel file?", "A file of commas only keeps answers, not sums or looks.", "Yes", "No", 0) == 0) { card.makeFolder(USE.folder, now().dos); file = {USE.folder, freshName(card, USE.folder, file.name.substr(0, file.name.rfind('.')), ".xlsx")}; }
        draw();
    }

    // ------------------------------------------------ what was there before each change

    struct Step { int tab; At at, from; std::vector<std::pair<uint32_t, B::Cell>> cells; std::unique_ptr<std::vector<B::Table>> all; std::unique_ptr<std::vector<std::vector<B::Graph>>> graphs = nullptr; std::vector<B::Name> names = {}; };
    std::vector<Step> past, future;
    bool forgotten = false;                          // whether the first of them have been let go

    Step keep(int t, const std::vector<uint32_t>& keys) const {
        Step s{t, at, from, {}, nullptr};
        s.cells.reserve(keys.size());
        for (uint32_t k : keys) { auto i = book.tables[size_t(t)].cells.find(k); s.cells.push_back({k, i == book.tables[size_t(t)].cells.end() ? B::Cell() : i->second.copy()}); }
        return s;
    }
    static std::unique_ptr<std::vector<B::Table>> copyOf(const std::vector<B::Table>& v) {
        auto o = std::make_unique<std::vector<B::Table>>();
        for (auto& t : v) { o->emplace_back(); B::Table& n = o->back(); n.name = t.name; n.widths = t.widths; n.stillRows = t.stillRows; n.stillColumns = t.stillColumns; n.graphs = t.graphs; n.paper = t.paper; n.locked = t.locked; n.lockedBy = t.lockedBy; for (auto& [k, c] : t.cells) n.cells.emplace_hint(n.cells.end(), k, c.copy()); }
        return o;
    }
    Step keepGraphs() const { auto g = std::make_unique<std::vector<std::vector<B::Graph>>>(); for (auto& t : book.tables) g->push_back(t.graphs); return {tab, at, from, {}, nullptr, std::move(g)}; }
    static size_t sizeOf(const Step& s) { size_t n = s.cells.size() + 1; if (s.all) for (auto& t : *s.all) n += t.cells.size(); return n; }
    void remember(Step&& s) { future.clear(); past.push_back(std::move(s)); size_t n = 0; for (auto& p : past) n += sizeOf(p); while (past.size() > 1 && (n > 6000 || past.size() > 60)) { n -= sizeOf(past.front()); past.erase(past.begin()); forgotten = true; } touched(); }
    void rememberAll() {
        if (book.count() > 5000) { past.clear(); future.clear(); touched(); } else remember({tab, at, from, {}, copyOf(book.tables), nullptr, book.names});
    }
    void turn(std::vector<Step>& a, std::vector<Step>& b) {
        if (a.empty()) return;
        Step s = std::move(a.back());
        a.pop_back();
        if (s.graphs) {
            b.push_back(keepGraphs());
            for (size_t i = 0; i < std::min(s.graphs->size(), book.tables.size()); i++) book.tables[i].graphs = std::move((*s.graphs)[i]);
        } else if (s.all) {
            auto now = std::make_unique<std::vector<B::Table>>(std::move(book.tables));
            Step back{tab, at, from, {}, std::move(now), nullptr, book.names};
            book.names = s.names;
            book.tables = std::move(*s.all);
            b.push_back(std::move(back));
        } else {
            std::vector<uint32_t> keys;
            for (auto& [k, c] : s.cells) keys.push_back(k);
            Step back = keep(s.tab, keys);
            back.at = at; back.from = from;
            for (auto& [k, c] : s.cells) book.put(s.tab, B::rowOf(k), B::columnOf(k), std::move(c));
            b.push_back(std::move(back));
        }
        if (s.all) book.readAgain(); else book.workOut();
        tab = std::min(s.tab, int(book.tables.size()) - 1); at = s.at; from = s.from;
        touched();
        draw();
    }
    void touched() { tallKnown = false; changed = true; since = 0; if (!says.empty()) says.clear(); }

    // When a table's locked, only some of its cells can be changed, and only what's in them.
    bool refuse() { says = "This table's locked. \u201CTables, names, locks\u201D in the menu unlocks it"; status(); return false; }
    bool loose() { return !table().locked || refuse(); }
    bool loose(const Box& b) {
        if (!table().locked) return true;
        for (int c = b.c0; c <= b.c1; c++) for (int r = b.r0; r <= b.r1; r++) { const B::Cell* x = table().at(r, c); if (!x || !x->look.open) return refuse(); }
        return true;
    }

    // Changes everything in a box with f, given each cell.
    template <class F> void change(const Box& b, F f, bool sums = true) {
        if (!(sums ? loose(b) : loose()) || !allowed()) return;
        std::vector<uint32_t> keys;
        for (int c = b.c0; c <= b.c1; c++) for (int r = b.r0; r <= b.r1; r++) keys.push_back(B::key(r, c));
        if (book.count() + keys.size() > B::MOST + 200) { says = "That's more than there's room for"; status(); return; }
        Step s = keep(tab, keys);
        for (uint32_t k : keys) f(B::rowOf(k), B::columnOf(k));
        if (sums) book.changedArea(tab, b.r0, b.c0, b.r1, b.c1);
        remember(std::move(s));
    }

    // ------------------------------------------------ typing

    void begin(std::string text, bool overwrite) {
        if (!loose({at.r, at.c, at.r, at.c}) || !allowed()) return;
        typing = true; over = overwrite; pointing = false;
        field.most = 500;
        field.set(std::move(text));
        from = at;
        bar(); show();
    }
    void stop() { typing = pointing = false; barWas = 0; bar(); show(); }

    // What's been typed goes in, and the cursor moves on. False if it can't.
    bool commit(int down, int along) {
        if (!typing) return true;
        std::string s = field.text;
        if (!s.empty() && s[0] == '=' && s.size() > 1) {
            int deep = 0; bool in = false;
            for (char c : s) { if (c == '"') in = !in; else if (!in) deep += c == '(' ? 1 : c == ')' ? -1 : 0; }
            if (in) s += '"';
            while (deep-- > 0) s += ')';             // these can be left off
            std::string big = s;
            in = false;
            for (char& c : big) { if (c == '"' || c == '\'') in = !in; else if (!in && c >= 'a' && c <= 'z') c = char(c - 32); }
            if (!book.reads(tab, big)) { says = "That sum can't be read. Is there a word or a sign wrong?"; status(); return false; }
        } else if (s == "=") { const B::Cell* x = table().at(at.r, at.c); s = x ? book.typed(*x) : ""; }     // nothing came of it
        typing = pointing = false;
        const B::Cell* was = table().at(at.r, at.c);
        if ((was ? book.typed(*was) : "") != s) {
            if (!was && book.count() >= B::MOST) { says = "It's as full as it can be here"; status(); }
            else {
                Step step = keep(tab, {B::key(at.r, at.c)});
                book.enter(tab, at.r, at.c, s);
                book.changed(tab, at.r, at.c);
                remember(std::move(step));
                if (!s.empty() && s[0] == '=') commas();
            }
        }
        barWas = 0;
        go({at.r + down, at.c + along});
        bar();
        return true;
    }

    static bool wants(const std::string& s) {        // whether a place could go at the end of this
        size_t i = s.size();
        while (i > 1 && s[i - 1] == ' ') i--;
        return i && s[0] == '=' && strchr("=+-*/^&(,<>:;", s[i - 1]);
    }
    void pointTo(At p, bool stretch) {
        p.r = std::clamp(p.r, 0, B::ROWS - 1); p.c = std::clamp(p.c, 0, B::COLUMNS - 1);
        if (!pointing) { pointing = true; pointAt = field.text.size(); }
        point = p; if (!stretch) pointFrom = p;
        std::string s = B::cellName(std::min(p.r, pointFrom.r), std::min(p.c, pointFrom.c));
        if (!(point == pointFrom)) s += ":" + B::cellName(std::max(p.r, pointFrom.r), std::max(p.c, pointFrom.c));
        field.set(field.text.substr(0, pointAt) + s);
        follow(point);
        bar(); show();
    }

    void typingKey(Event e) {
        static constexpr int WORDS_AT = 0x120100;
        static const char* const HELP[] = {"SUM(", "AVERAGE(", "ROUND(", "IF(", "MIN(", "MAX(", "COUNTIF(", "SUMIF(", "VLOOKUP("};
        if (e.key == DO_MENU) {
            Item I[11];
            for (int i = 0; i < 9; i++) I[i] = {HELP[i], WORDS_AT + i};
            I[9] = {"Any other\u2026", WORDS_AT + 10};
            I[10] = {"Paste", 'v', true};
            e = menu(I, 11);
            if (e.key == WORDS_AT + 10) {            // the names that places have, and then every function in order
                std::vector<std::string> l;
                for (auto& n : book.names) l.push_back(n.name);
                const size_t own = l.size();
                for (const char* s = SHEET_FUNCTIONS; *s;) { const char* q = strchr(s, ' '); l.push_back(std::string(s, q)); s = q + 1; }
                std::sort(l.begin() + long(own), l.end());
                const int k = pick("Put in the sum", l);
                draw();
                if (k >= 0) { if (field.text.empty()) field.set("="); field.put(l[size_t(k)] + (size_t(k) < own ? "" : "(")); pointing = false; bar(); }
                return;
            }
            if (e.key >= WORDS_AT && e.key < WORDS_AT + 9) { if (field.text.empty()) field.set("="); field.put(HELP[e.key - WORDS_AT]); pointing = false; bar(); return; }
        } else if (e.key == DO_CLIP) e = clipMenu();
        if (!e.key) return;
        if (!says.empty()) { says.clear(); status(); }
        if (isGo(e.key)) { if (commit(0, 0)) key(e); return; }
        if (e.key == ESC) { stop(); return; }
        // Enter after some Tabs goes back to where they began, under it.
        if (e.key == ENTER) { const int c = tabbed && !e.shift ? tabsFrom : at.c; if (commit(e.shift ? -1 : 1, 0)) { go({at.r, c}); show(); } return; }
        if (e.key == TAB) { const int c = tabbed ? tabsFrom : at.c; if (commit(0, e.shift ? -1 : 1)) { tabbed = true; tabsFrom = c; show(); } return; }
        const bool arrow = e.key == UP || e.key == DOWN || e.key == LEFT || e.key == RIGHT;
        if (arrow && (pointing || (field.at == field.text.size() && wants(field.text)))) {
            At p = pointing ? point : at;
            if (e.key == UP) p.r--; else if (e.key == DOWN) p.r++; else if (e.key == LEFT) p.c--; else p.c++;
            pointTo(p, e.shift && pointing);
            return;
        }
        if (over || e.key == UP || e.key == DOWN || e.key == PAGEUP || e.key == PAGEDOWN) {
            const int r = e.key == UP ? -1 : e.key == DOWN ? 1 : e.key == PAGEUP ? 1 - rowsShown() : e.key == PAGEDOWN ? rowsShown() - 1 : 0, c = e.key == LEFT ? -1 : e.key == RIGHT ? 1 : 0;
            if (r || (c && !e.ctrl && !e.shift)) { if (commit(r, c)) show(); return; }
        }
        if (field.key(e)) { if (pointing) { pointing = false; follow(at); show(); } bar(); }
    }

    // ------------------------------------------------ getting about

    const Font& fontOf(const B::Look& l) const {
        const int style = (l.bold ? 1 : 0) | (l.slope ? 2 : 0), big = std::min<int>(settings.size, 3);
        if (!l.face && !l.size) return styled(style, big);
        return letters::font(l.face ? letters::faceOf(B::faces[l.face].c_str()) : 0, style, dotsOf(l));
    }
    int dotsOf(const B::Look& l) const { const int usual = STYLED_SIZE[std::min<int>(settings.size, 3)]; return l.size ? std::clamp(usual * l.size / std::max<int>(8, book.usualSize), 7, 90) : usual; }
    static int rowHeight() { return STYLED_LINE[std::min<int>(settings.size, 3)] + 1; }
    int widthOf(int c) const { auto i = table().widths.find(c); return (i == table().widths.end() ? B::USUAL_WIDTH : i->second) * glyph('0', styled(0, std::min<int>(settings.size, 3))).advance / 10 + 8; }
    // Rows are as tall as the biggest letters in them.
    std::map<int, int> tall; bool tallKnown = false;
    int heightOf(int r) {
        if (!B::sized) return rowHeight();
        if (!tallKnown) {
            tallKnown = true;
            tall.clear();
            for (auto& [k, c] : table().cells) if (c.look.size) { int& h = tall[B::rowOf(k)]; h = std::max(h, dotsOf(c.look) * 6 / 5 + 2); }
        }
        const auto i = tall.find(r);
        return i == tall.end() ? rowHeight() : std::max(rowHeight(), i->second);
    }
    struct Shown { int r, y, h; };
    std::vector<Shown> shown;                        // the rows that there's room for all of
    void lay() {
        shown.clear();
        int y = GRID;
        auto one = [&](int r) { const int h = heightOf(r); if ((y + h > FOOT && !shown.empty()) || shown.size() == size_t(MOST_ROWS)) return false; shown.push_back({r, y, std::min(h, FOOT - y)}); y += h; return true; };
        for (int r = 0; r < table().stillRows; r++) if (!one(r)) return;
        for (int r = std::max(top, table().stillRows); one(r); r++) {}
    }
    int rowsShown() { if (shown.empty()) lay(); return int(shown.size()); }

    struct Column { int c, x, w; };
    std::vector<Column> columns() const {            // on the screen; the last may not all be
        std::vector<Column> l;
        int x = SIDE;
        for (int c = 0; c < table().stillColumns && x < W; c++) { l.push_back({c, x, widthOf(c)}); x += l.back().w; }
        for (int c = std::max(left, table().stillColumns); c < B::COLUMNS && x < W; c++) { l.push_back({c, x, widthOf(c)}); x += l.back().w; }
        return l;
    }
    void follow(At p) {                              // sees that it's on the screen
        const int still = table().stillRows;
        top = std::max(top, still);
        if (p.r >= still) {
            if (p.r < top) top = p.r;
            else {
                int room = FOOT - GRID, first = p.r;
                for (int r = 0; r < still; r++) room -= heightOf(r);
                for (room -= heightOf(p.r); first > top && first > still && room >= heightOf(first - 1); first--) room -= heightOf(first - 1);
                top = first;
            }
        }
        const int s = table().stillColumns;
        left = std::max(left, s);
        if (p.c >= s) {
            if (p.c < left) left = p.c;
            int x = SIDE;
            for (int c = 0; c < s; c++) x += widthOf(c);
            int need = 0, first = p.c;               // as far back from there as fits
            for (; first >= left; first--) { need += widthOf(first); if (x + need > W && first < p.c) break; }
            left = std::max(left, first + 1);
            if (left > p.c) left = p.c;
        }
    }
    void go(At p, bool stretch = false) {
        at = {std::clamp(p.r, 0, B::ROWS - 1), std::clamp(p.c, 0, B::COLUMNS - 1)};
        tabbed = false;
        if (!stretch) from = at;
        follow(at);
    }
    bool full(int r, int c) const { const B::Cell* x = table().at(r, c); return x && x->type != B::EMPTY; }
    At jump(int dr, int dc) const {                  // to the edge of what there is, or the next that there is
        int r = at.r, c = at.c, rows, cols;
        table().size(rows, cols);
        const bool in = full(r, c) && r + dr >= 0 && c + dc >= 0 && full(r + dr, c + dc);
        for (;;) {
            const int nr = r + dr, nc = c + dc;
            if (nr < 0 || nc < 0 || nr >= std::max(rows, r + 1) || nc >= std::max(cols, c + 1)) break;
            if (in && !full(nr, nc)) break;
            r = nr; c = nc;
            if (!in && full(r, c)) break;
        }
        return {r, c};
    }

    // ------------------------------------------------ doing things

    struct Kept { int rows = 0, cols = 0; At at; std::vector<B::Cell> cells; std::string as; };
    static Kept kept;                                // what was copied here, for as long as it's what's been copied last

    void copy() {
        const Box b = used();
        kept = Kept{b.r1 - b.r0 + 1, b.c1 - b.c0 + 1, {b.r0, b.c0}, {}, ""};
        for (int r = b.r0; r <= b.r1; r++) for (int c = b.c0; c <= b.c1; c++) {
            const B::Cell* x = table().at(r, c);
            kept.cells.push_back(x ? x->copy() : B::Cell());
            if (c > b.c0) kept.as += '\t';
            if (x) kept.as += book.show(*x);
            if (c == b.c1 && r < b.r1) kept.as += '\n';
        }
        clip = kept.as;
    }
    // One of those cells as it should be somewhere else.
    B::Cell shifted(const B::Cell& c, int rows, int cols) const {
        B::Cell n = c.copy();
        if (n.isFormula()) { n.text = B::moved(n.text, rows, cols); n.kept = false; book.prepare(tab, n); }
        return n;
    }
    void paste() {
        if (clip.empty()) return;
        Box b = chosen();
        if (clip == kept.as && !kept.cells.empty()) {
            // Into more room than it needs, it's repeated.
            const int down = std::max(1, (b.r1 - b.r0 + 1) / kept.rows), along = std::max(1, (b.c1 - b.c0 + 1) / kept.cols);
            b.r1 = std::min(b.r0 + down * kept.rows, B::ROWS) - 1; b.c1 = std::min(b.c0 + along * kept.cols, B::COLUMNS) - 1;
            change(b, [&](int r, int c) {
                const int kr = (r - b.r0) % kept.rows, kc = (c - b.c0) % kept.cols;
                book.put(tab, r, c, shifted(kept.cells[size_t(kr * kept.cols + kc)], r - kept.at.r - kr, c - kept.at.c - kc));
            });
        } else {
            std::vector<std::vector<std::string>> rows(1, std::vector<std::string>(1));
            for (char c : Document::tidy(clip)) { if (c == '\n') rows.emplace_back(1); else if (c == '\t') rows.back().emplace_back(); else if (uint8_t(c) >= 32) rows.back().back() += c; }
            if (rows.size() > 1 && rows.back().size() == 1 && rows.back()[0].empty()) rows.pop_back();
            size_t wide = 1;
            for (auto& r : rows) wide = std::max(wide, r.size());
            b.r1 = std::min(b.r0 + int(rows.size()), B::ROWS) - 1; b.c1 = std::min(b.c0 + int(wide), B::COLUMNS) - 1;
            change(b, [&](int r, int c) { auto& row = rows[size_t(r - b.r0)]; const size_t k = size_t(c - b.c0); book.enter(tab, r, c, k < row.size() ? row[k] : ""); });
        }
        at = {b.r0, b.c0}; from = {b.r1, b.c1};
        show();
    }
    void clear() { const Box b = used(); change(b, [&](int r, int c) { if (table().at(r, c)) book.enter(tab, r, c, ""); }); show(); }
    void fillFrom(bool down) {                       // what's at the top goes all the way down, or across
        Box b = used();
        if (down && b.r0 == b.r1) { if (!b.r0) return; b.r0--; } else if (!down && b.c0 == b.c1) { if (!b.c0) return; b.c0--; }
        Box to = b;
        if (down) to.r0++; else to.c0++;
        change(to, [&](int r, int c) { const B::Cell* x = down ? table().at(b.r0, c) : table().at(r, b.c0); book.put(tab, r, c, x ? shifted(*x, down ? r - b.r0 : 0, down ? 0 : c - b.c0) : B::Cell()); });
        show();
    }
    template <class F> void look(F f) {
        const Box b = used();
        change(b, [&](int r, int c) {
            const B::Cell* x = table().at(r, c);
            B::Cell n = x ? x->copy() : B::Cell();
            f(n.look);
            n.state = 0;                             // the answer's the same
            book.put(tab, r, c, std::move(n));
        }, false);
        commas();
        show();
    }
    void format(int f) { const B::Cell* x = table().at(at.r, at.c); const bool off = x && x->look.format == f; look([&](B::Look& l) { l.format = uint8_t(off ? int(B::PLAIN) : f); l.places = l.format == B::PERCENT || l.format == B::DATE || l.format == B::TIME || l.format == B::HIDDEN ? 0 : 2; }); }
    void places(int by) {
        look([&](B::Look& l) { if (l.format == B::PLAIN) { l.format = B::FIXED; l.places = by > 0 ? 1 : 0; } else if (l.format <= B::PERCENT || l.format == B::SCIENCE) l.places = uint8_t(std::clamp(l.places + by, 0, 9)); });
    }
    void bold(bool slope) { const B::Cell* x = table().at(at.r, at.c); const bool on = !(x && (slope ? x->look.slope : x->look.bold)); look([&](B::Look& l) { (slope ? l.slope : l.bold) = on; }); }
    // Borders. A line between two cells belongs to the one above it, or to its left, but either having it is enough.
    void edges(int k) {
        const Box b = used();
        if (!loose() || !allowed()) return;
        Step s;
        std::vector<uint32_t> keys;
        const Box wide{std::max(0, b.r0 - 1), std::max(0, b.c0 - 1), std::min(B::ROWS - 1, b.r1 + 1), std::min(B::COLUMNS - 1, b.c1 + 1)};
        for (int c = wide.c0; c <= wide.c1; c++) for (int r = wide.r0; r <= wide.r1; r++) keys.push_back(B::key(r, c));
        if (book.count() + keys.size() > B::MOST + 200) { says = "That's more than there's room for"; status(); return; }
        s = keep(tab, keys);
        auto put = [&](int r, int c, int off, int on) {
            const B::Cell* x = table().at(r, c);
            const int now = x ? x->look.lines : 0, to = (now & ~off) | on;
            if (to == now) return;
            B::Cell n = x ? x->copy() : B::Cell();
            n.look.lines = uint8_t(to); n.state = 0;
            book.put(tab, r, c, std::move(n));
        };
        for (int r = b.r0; r <= b.r1; r++) for (int c = b.c0; c <= b.c1; c++) {
            const bool top = r == b.r0, bottom = r == b.r1, left = c == b.c0, right = c == b.c1;
            auto round = [&](int w) { return (top ? w : 0) | (left ? w << 2 : 0) | (bottom ? w << 4 : 0) | (right ? w << 6 : 0); };
            const int outside = round(3);
            switch (k) {
                case 0: put(r, c, 0xFF, 0x55); break;
                case 1: put(r, c, outside, round(1)); break;
                case 4: put(r, c, outside, round(2)); break;
                case 2: case 5: case 6: if (bottom) put(r, c, 3 << 4, (k == 2 ? 1 : k == 5 ? 2 : 3) << 4); break;
                case 3: if (top) put(r, c, 3, 1); break;
                default: put(r, c, 0xFF, 0);
            }
        }
        if (k == 7) {                                // and those of the cells next to it
            for (int c = b.c0; c <= b.c1; c++) { if (b.r0) put(b.r0 - 1, c, 3 << 4, 0); if (b.r1 + 1 < B::ROWS) put(b.r1 + 1, c, 3, 0); }
            for (int r = b.r0; r <= b.r1; r++) { if (b.c0) put(r, b.c0 - 1, 3 << 6, 0); if (b.c1 + 1 < B::COLUMNS) put(r, b.c1 + 1, 3 << 2, 0); }
        }
        remember(std::move(s));
        commas(); show();
    }
    void align(int a) { const B::Cell* x = table().at(at.r, at.c); const int to = x && x->look.align == a ? 0 : a; look([&](B::Look& l) { l.align = uint8_t(to); }); }

    void total() {
        const Box b = chosen();
        if (!b.one()) {                              // under what's chosen, or beside it if it's a row
            const bool across = b.r0 == b.r1;
            At p = across ? At{b.r0, b.c1 + 1} : At{b.r1 + 1, b.c0};
            if (p.r >= B::ROWS || p.c >= B::COLUMNS) return;
            const Box to = across ? Box{p.r, p.c, p.r, p.c} : Box{p.r, b.c0, p.r, b.c1};
            change(to, [&](int r, int c) { book.enter(tab, r, c, across ? "=SUM(" + B::cellName(b.r0, b.c0) + ":" + B::cellName(b.r0, b.c1) + ")" : "=SUM(" + B::cellName(b.r0, c) + ":" + B::cellName(b.r1, c) + ")"); });
            go(p); commas(); show();
            return;
        }
        auto number = [&](int r, int c) { const B::Cell* x = r >= 0 && c >= 0 ? table().at(r, c) : nullptr; return x && x->type == B::NUMBER; };
        int r = at.r, c = at.c;
        std::string s = "=SUM(";
        if (number(r - 1, c)) { while (number(r - 1, c)) r--; s += B::cellName(r, c) + ":" + B::cellName(at.r - 1, c) + ")"; }
        else if (number(r, c - 1)) { while (number(r, c - 1)) c--; s += B::cellName(r, c) + ":" + B::cellName(r, at.c - 1) + ")"; }
        begin(s, false);
    }

    void insert(bool rows, bool out) {
        if (!loose() || !allowed()) return;
        const Box b = chosen();
        const int first = rows ? b.r0 : b.c0, n = std::min((rows ? b.r1 : b.c1) - first + 1, rows ? 500 : 50);
        rememberAll();
        book.insert(tab, rows, first, out ? -n : n);
        go({b.r0, b.c0});
        show();
    }
    void wide(int by) {                              // 0 for as wide as what's in it
        if (!loose() || !allowed()) return;
        const Box b = chosen();
        const int each = glyph('0', styled(0, std::min<int>(settings.size, 3))).advance;
        int rows, cols;
        table().size(rows, cols);
        for (int c = b.c0; c <= std::min(b.c1, std::max(cols, b.c0 + 1)); c++) {
            auto i = table().widths.find(c);
            int w = i == table().widths.end() ? B::USUAL_WIDTH : i->second;
            if (by) w += by * 15;
            else { int most = 0; for (auto j = table().cells.lower_bound(B::key(0, c)); j != table().cells.end() && B::columnOf(j->first) == c; ++j) most = std::max(most, width(book.show(j->second), fontOf(j->second.look))); if (most) w = (most * 10 + each - 1) / each + 4; }
            table().widths[c] = uint16_t(std::clamp(w, 20, 520));
        }
        touched(); follow(at); show();
    }
    void still() {                                   // keeps what's above and to the left of the cursor in sight
        if (!allowed()) return;
        auto& t = table();
        if (t.stillRows || t.stillColumns) t.stillRows = t.stillColumns = 0;
        else if (at.r > 4 || at.c > 3 || (!at.r && !at.c)) { says = "Put the cursor just under the headings, and to the right of any that are down the side"; status(); return; }
        else { t.stillRows = at.r; t.stillColumns = at.c; }
        top = left = 0; follow(at); touched(); show();
    }
    Box around(Box b) const {                        // as far as there's something next to it
        int rows, cols;
        table().size(rows, cols);
        auto any = [&](int r, int c0, int c1) { for (int c = c0; c <= c1; c++) if (full(r, c)) return true; return false; };
        auto anyDown = [&](int c, int r0, int r1) { for (int r = r0; r <= r1; r++) if (full(r, c)) return true; return false; };
        for (bool more = true; more;) {
            more = false;
            if (b.r0 > 0 && any(b.r0 - 1, b.c0, b.c1)) { b.r0--; more = true; }
            if (b.r1 + 1 < rows && any(b.r1 + 1, b.c0, b.c1)) { b.r1++; more = true; }
            if (b.c0 > 0 && anyDown(b.c0 - 1, b.r0, b.r1)) { b.c0--; more = true; }
            if (b.c1 + 1 < cols && anyDown(b.c1 + 1, b.r0, b.r1)) { b.c1++; more = true; }
        }
        return b;
    }
    struct By { int c; bool up; };
    // What's to be sorted, and whether the row over it is headings.
    Box sortable(bool& heads) const {
        Box b = used();
        heads = false;
        if (b.r0 == b.r1) {                          // all that it's part of
            b = around(b);
            // A row of words over numbers is headings.
            if (b.r1 > b.r0) { bool words = true, numbers = false; for (int c = b.c0; c <= b.c1; c++) { const B::Cell *h = table().at(b.r0, c), *n = table().at(b.r0 + 1, c); if (h && h->type != B::WORDS && h->type != B::EMPTY) words = false; if (n && n->type == B::NUMBER) numbers = true; } const B::Cell* h = table().at(b.r0, std::clamp(at.c, b.c0, b.c1)); if ((words && numbers) || b.r0 < table().stillRows || (h && h->look.bold)) { b.r0++; heads = true; } }
        }
        return b;
    }
    void sort(bool up) { bool heads; const Box b = sortable(heads); sort(b, {{at.c, up}}); }
    void sort(const Box& b, const std::vector<By>& by) {
        if (b.r0 >= b.r1) return;
        std::vector<int> order;
        for (int r = b.r0; r <= b.r1; r++) order.push_back(r);
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
            for (const By& k : by) {
                const B::Cell *p = table().at(x, k.c), *q = table().at(y, k.c);
                const bool a = p && p->type != B::EMPTY, c = q && q->type != B::EMPTY;
                if (!a && !c) continue;
                if (!a || !c) return a;              // empty ones go last
                if (const int o = B::order(*p, *q)) return k.up ? o < 0 : o > 0;
            }
            return false;
        });
        std::vector<B::Cell> was;
        for (int r : order) for (int c = b.c0; c <= b.c1; c++) { const B::Cell* x = table().at(r, c); was.push_back(x ? x->copy() : B::Cell()); }
        const int wide = b.c1 - b.c0 + 1;
        change(b, [&](int r, int c) { const int k = r - b.r0; book.put(tab, r, c, shifted(was[size_t(k * wide + c - b.c0)], r - order[size_t(k)], 0)); });
        show();
    }
    void sortBy() {                                  // by several columns
        if (!loose()) return;
        bool heads;
        Box b = sortable(heads);
        if (heads) b.r0--;
        std::vector<std::string> names{"Nothing else"};
        for (int c = b.c0; c <= b.c1 && names.size() < 60; c++) { const B::Cell* x = table().at(b.r0, c); std::string s = heads && x ? book.show(*x) : ""; names.push_back(s.empty() ? "Column " + B::columnName(c) : fitted(s, 200)); }
        const std::vector<std::string> first(names.begin() + 1, names.end()), way{"A to Z, small to big", "Z to A, big to small"};
        std::vector<FormRow> f;
        f.push_back({.label = "By", .value = std::clamp(at.c - b.c0, 0, int(first.size()) - 1), .names = first}); f.push_back({.label = "Going", .value = 0, .names = way});
        for (int i = 0; i < 2; i++) { f.push_back({.label = "Then by", .value = 0, .names = names}); f.push_back({.label = "Going", .value = 0, .names = way}); }
        f.push_back({.label = "The first row", .value = heads, .names = {"Is like the rest", "Is headings, and stays"}});
        const bool go = form("Sort", f);
        draw();
        if (!go) return;
        if (f[6].value) b.r0++;
        std::vector<By> by{{b.c0 + f[0].value, !f[1].value}};
        for (size_t i = 2; i < 6; i += 2) if (f[i].value) by.push_back({b.c0 + f[i].value - 1, !f[i + 1].value});
        sort(b, by);
    }

    // ------------------------------------------------ names, going to places, letters and paper

    void goTo(const B::Range& r) { if (r.t != tab) turnTo(r.t); top = std::max(0, r.r0 - 1); at = {r.r0, r.c0}; from = {r.r1, r.c1}; follow(from); follow(at); show(); }
    void goTo() {
        std::string s;
        if (!line("Go to", s) || s.empty()) return;
        B::Range r;
        const int n = book.named(s);
        for (char& c : s) if (n < 0 && s.find('\'') == s.npos && c >= 'a' && c <= 'z') c = char(c - 32);
        if (book.range(tab, n < 0 ? s : book.names[size_t(n)].place, r)) goTo(r); else { says = "There's nowhere called that. Try B12, or a name you've given somewhere"; status(); }
    }
    bool askNameFor(std::string& s) {
        for (;;) {
            if (!askWords("A name for places", "Name", s, false, "One word, like Rent or Year_2026. Then =SUM(Rent) works")) return false;
            for (char& c : s) if (c == ' ') c = '_';
            if (!B::canName(s)) { ask("It can't be called that", "It has to begin with a letter, with no signs in it, and not look like B12.", "Right"); continue; }
            return true;
        }
    }
    void names() {
        enum { THERE = 0x120280, CALL, HERE, FORGET };
        std::vector<std::string> l;
        for (auto& n : book.names) l.push_back(n.name + ":  " + plainly(tab, n.place));
        l.push_back("Name what's chosen\u2026");
        const int k = pick("Names for places", l);
        draw();
        if (k < 0) return;
        const Box b = used();
        const std::string here = book.placeOf({tab, b.r0, b.c0, b.r1, b.c1});
        if (size_t(k) == book.names.size()) {
            const B::Cell* x = b.c0 ? table().at(b.r0, b.c0 - 1) : nullptr;      // the word beside it might do
            std::string s = x && x->type == B::WORDS && B::canName(book.show(*x)) ? book.show(*x) : "";
            const bool go = askNameFor(s);
            draw();
            if (!go || !allowed()) return;
            rememberAll();
            if (const int n = book.named(s); n >= 0) book.names[size_t(n)].place = here; else if (book.names.size() < 200) book.names.push_back({s, here});
            book.readAgain(); commas(); draw();
            return;
        }
        static const Item I[] = {{"Go there", THERE}, {"Call it something else\u2026", CALL}, {"Make it what's chosen", HERE}, {"Forget the name", FORGET}};
        const Event e = menu(I, 4);
        B::Range r;
        if (e.key == THERE) { if (book.range(tab, book.names[size_t(k)].place, r)) goTo(r); return; }
        if (e.key == CALL) {
            std::string s = book.names[size_t(k)].name;
            const bool go = askNameFor(s);
            draw();
            if (!go || s == book.names[size_t(k)].name) return;
            if (const int n = book.named(s); n >= 0 && n != k) { says = "There's one called that already"; status(); return; }
            if (allowed()) { rememberAll(); book.rename(k, s); draw(); }
        } else if (e.key == HERE || e.key == FORGET) { if (!allowed()) return; rememberAll(); if (e.key == HERE) { book.names[size_t(k)].place = here; book.readAgain(); } else book.rename(k, ""); draw(); }
        else if (isGo(e.key)) key(e);
    }
    void lockUpOrNot() {
        auto& t = table();
        if (t.locked && !t.lockedBy.empty()) { says = "It was locked with a password somewhere else, and only that can unlock it"; status(); return; }
        if (!allowed()) return;
        t.locked = !t.locked; t.lockedBy.clear();
        touched(); commas();
        says = t.locked ? "Locked, but for cells that were let out of it first" : "Unlocked";
        status(); bar();
    }

    void fonts() {
        std::vector<std::string> l{book.usualFace + " (the usual)"};
        std::vector<uint8_t> which{0};
        const B::Cell* x = table().at(at.r, at.c);
        int on = 0;
        for (const char* n : {"Calibri", "Arial", "Times New Roman", "Courier New"}) if (book.usualFace != n) B::face(n);
        for (size_t i = 1; i < B::faces.size(); i++) if (B::faces[i] != book.usualFace) { if (x && x->look.face == i) on = int(l.size()); l.push_back(B::faces[i]); which.push_back(uint8_t(i)); }
        const int k = pick("Which font", l, on);
        draw();
        if (k >= 0) look([&](B::Look& n) { n.face = which[size_t(k)]; });
    }
    void sizes() {
        static constexpr int S[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36, 48};
        std::vector<std::string> l;
        const B::Cell* x = table().at(at.r, at.c);
        const int now = x && x->look.size ? x->look.size : book.usualSize;
        int on = 0;
        for (int i = 0; i < int(std::size(S)); i++) { l.push_back(std::to_string(S[i]) + (S[i] * 2 == book.usualSize ? " (the usual)" : "")); if (S[i] * 2 <= now) on = i; }
        const int k = pick("How big", l, on);
        draw();
        if (k < 0) return;
        B::sized = true;
        look([&](B::Look& n) { n.size = uint8_t(S[k] * 2 == book.usualSize ? 0 : S[k] * 2); });
    }

    static std::string showCm(int v) { const std::string s = std::to_string(v % 100); return std::to_string(v / 100) + "." + (s.size() < 2 ? "0" : "") + s + " cm"; }
    void paper() {
        struct Size { const char* name; int w, h; };
        static constexpr Size SIZES[] = {{"A4", 11906, 16838}, {"A5", 8391, 11906}, {"A3", 16838, 23811}, {"B5", 9978, 14173}, {"Letter", 12240, 15840}, {"Legal", 12240, 20160}};
        static const char* const OVER[] = {"", "&C&F", "&L&F&R&D"}, *const UNDER[] = {"", "&C&P", "&CPage &P of &N"};
        static const std::vector<std::string> YES{"No", "Yes"};
        const B::Paper p = table().paper;
        auto cm = [](int v) { return (v * 254 / 144 + 5) / 10; };
        std::vector<std::string> v, over{"Nothing", "The file's name", "Its name, and the date"}, under{"Nothing", "The page's number", "Page 1 of 3"};
        int on = -1, o = -1, u = -1;
        for (auto& z : SIZES) { if (z.w == p.w && z.h == p.h) on = int(v.size()); v.push_back(z.name); }
        if (on < 0) { on = int(v.size()); v.push_back(showCm(cm(p.w)) + " by " + showCm(cm(p.h))); }
        for (int i = 0; i < 3; i++) { if (p.over == OVER[i]) o = i; if (p.under == UNDER[i]) u = i; }
        if (o < 0) { o = 3; over.push_back("As it is"); }
        if (u < 0) { u = 3; under.push_back("As it is"); }
        std::vector<FormRow> f;
        f.push_back({.label = "Paper", .value = on, .names = v}); f.push_back({.label = "Which way up", .value = p.wide, .names = {"Tall", "Wide"}});
        f.push_back({.label = "All its columns on a page", .value = p.fit, .names = YES}); f.push_back({.label = "Lines between cells", .value = p.grid, .names = YES}); f.push_back({.label = "A, B, C and 1, 2, 3", .value = p.heads, .names = YES});
        f.push_back({.label = "At the top", .value = o, .names = over}); f.push_back({.label = "At the bottom", .value = u, .names = under});
        for (auto [n, k] : {std::pair{"Top edge", p.top}, {"Bottom edge", p.bottom}, {"Left edge", p.left}, {"Right edge", p.right}}) f.push_back({n, cm(k), 0, 1000, 25, showCm});
        const auto was = f;
        if (form("This table on paper", f) && allowed()) {
            B::Paper n = p;
            if (f[0].value < int(std::size(SIZES))) { n.w = SIZES[f[0].value].w; n.h = SIZES[f[0].value].h; }
            n.wide = f[1].value; n.fit = f[2].value; n.grid = f[3].value; n.heads = f[4].value;
            if (f[5].value < 3) n.over = OVER[f[5].value];
            if (f[6].value < 3) n.under = UNDER[f[6].value];
            int* const edges[] = {&n.top, &n.bottom, &n.left, &n.right};
            for (size_t i = 0; i < 4; i++) if (f[7 + i].value != was[7 + i].value) *edges[i] = f[7 + i].value * 1440 / 254;
            if (!(n == p)) { table().paper = n; touched(); commas(); }
        }
        draw();
    }
    void onPaper(bool pdf) {
        const Now t = now();
        letters::forget();
        fill(0, FOOT + 1, W, H - FOOT - 1, 0);
        ui::text(10, FOOT + 1, pdf ? "Making the PDF" : "Setting out the pages", SMALL);
        std::string title = file.name.empty() ? table().name : file.name.substr(0, file.name.rfind('.'));
        const SheetPages p(book, tab, title, std::to_string(t.day) + " " + MONTHS[t.month] + " " + std::to_string(t.year), true);
        if (!pdf) { const int k = preview(p); letters::forget(); if (k && k != GO_SHEET) { then = k; done = true; return; } draw(); return; }
        const std::string s = pages::pdf(p, title);
        card.makeFolder(USE.folder, t.dos);
        std::string name = title + (book.tables.size() > 1 ? " " + table().name : "") + ".pdf";
        for (char& c : name) if (strchr("\\/:*?\"<>|", c)) c = ' ';
        if (file.name.empty() || name.size() > 60) name = freshName(card, USE.folder, title, ".pdf");
        letters::forget(); draw();
        if (s.empty() || s.size() >= Fat::BIGGEST) says = "It comes to more than 1 MB, which is the most that a file can be here";
        else says = card.write(USE.folder, name, s, t.dos) ? "It's in the card's SHEETS folder: \u201C" + name + "\u201D" : "Can't save: the card may be full, locked or out of its slot";
        status();
    }

    // Something short to be typed at the bottom. False for Esc.
    bool line(const char* what, std::string& s) {
        Field f;
        f.set(s);
        const int x = 20 + width(what, ::BOLD);
        for (;;) {
            fill(0, FOOT - 9, W, H - FOOT + 9, 0); fill(0, FOOT - 9, W, 1, 3);
            ui::text(10, FOOT - 5, what, ::BOLD);
            f.draw(x, FOOT - 7, W - x - 10, true);
            Event e = wait();
            if (e.kind == Event::PEN) break;
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
            if (e.key == ESC || isGo(e.key)) break;
            if (e.key == ENTER) { s = f.text; draw(); return true; }
            if (e.key) f.key(e);
        }
        draw();
        return false;
    }
    void find(bool again) {
        if ((!again || sought.empty()) && !line("Find", sought)) return;
        if (sought.empty()) return;
        auto same = [](char a, char b) { auto l = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }; return l(a) == l(b); };
        // Along each row from the cursor, and round to it again.
        At best{-1, 0}, firstOf{-1, 0};
        auto sooner = [](At a, At b) { return b.r < 0 || a.r < b.r || (a.r == b.r && a.c < b.c); };
        for (auto& [k, c] : table().cells) {
            const std::string t = book.show(c) + "\n" + book.typed(c);
            if (std::search(t.begin(), t.end(), sought.begin(), sought.end(), same) == t.end()) continue;
            const At p{B::rowOf(k), B::columnOf(k)};
            if (sooner(p, firstOf)) firstOf = p;
            if (sooner(at, p) && !(p == at) && sooner(p, best)) best = p;
        }
        if (best.r < 0) best = firstOf;
        if (best.r < 0) { says = "\u201C" + sought + "\u201D isn't in this table"; status(); return; }
        go(best); show();
    }
    void turnTo(int t) { if (t < 0 || t >= int(book.tables.size()) || t == tab) return; tab = t; at = from = At(); top = left = 0; draw(); }
    std::string nameFor() const { for (int n = int(book.tables.size()) + 1;; n++) { const std::string s = "Sheet" + std::to_string(n); if (book.tableOf(s) < 0) return s; } }

    // ------------------------------------------------ graphs

    struct Which { int t; size_t i; bool operator==(const Which&) const = default; };
    std::vector<Which> allGraphs() const { std::vector<Which> l; for (size_t t = 0; t < book.tables.size(); t++) for (size_t i = 0; i < book.tables[t].graphs.size(); i++) l.push_back({int(t), i}); return l; }
    Which graphWas{0, 0};

    void newGraph() {
        if (allGraphs().size() >= B::GRAPHS) { says = "There's no room for more graphs"; status(); return; }
        Box b = used();
        if (b.one()) b = around(b);
        B::Graph g = graph::guess(book, {tab, b.r0, b.c0, b.r1, b.c1});
        if (g.series.empty()) { says = "Choose the numbers for it first, with the words beside them"; status(); return; }
        if (!allowed()) return;
        remember(keepGraphs());
        table().graphs.push_back(std::move(g));
        commas();
        graphs({tab, table().graphs.size() - 1}, true);
    }
    void toGraphs() {                                // the last one that was looked at, or a new one if there are none
        const auto l = allGraphs();
        if (l.empty()) { newGraph(); return; }
        graphs(std::find(l.begin(), l.end(), graphWas) != l.end() ? graphWas : l[0], false);
    }

    void graphs(Which on, bool fresh) {
        enum { SORT = 0x120200, TITLES, LOOK, IN, SCALE, TURN, PICTURE, ANOTHER, REMOVE, UNDO_, REDO_, BACK_, KINDS_ = SORT + 20, WORDS_ = SORT + 30 };
        static constexpr int ENTRY = 24, WIDE = 34;
        if (!says.empty()) says.clear();
        bool all = true;
        std::string note = fresh ? "Tap a picture for another sort. Menu has more" : "";
        auto theGraph = [&]() -> B::Graph& { return book.tables[size_t(on.t)].graphs[on.i]; };
        // Changes it. False if it isn't to be.
        auto change = [&](auto f) { if (!allowed()) return false; remember(keepGraphs()); f(theGraph()); return true; };
        auto drawIt = [&] {
            fill(0, 0, W, H, 0);
            graph::draw(book, on.t, theGraph(), 0, 0, W, H - ENTRY);
        };
        auto bottom = [&] {
            const auto l = allGraphs();
            fill(0, H - ENTRY, W, ENTRY, 0); fill(0, H - ENTRY, W, 1, 2);
            for (int i = 0; i < B::Graph::KINDS; i++) { graph::sample(i, 9 + i * WIDE, H - ENTRY + 5, WIDE - 12, 14); if (i == theGraph().kind) frame(4 + i * WIDE, H - ENTRY + 2, WIDE - 2, ENTRY - 3, 3); }
            const size_t n = size_t(std::find(l.begin(), l.end(), on) - l.begin()) + 1;
            const std::string r = failed ? "Can't save" : l.size() > 1 ? "Graph " + std::to_string(n) + " of " + std::to_string(l.size()) : "";
            ui::text(W - 10 - width(r, SMALL), H - ENTRY + 2, r, SMALL, 2);
            const int x = 14 + B::Graph::KINDS * WIDE;
            ui::text(x, H - ENTRY + 2, fitted(note.empty() ? l.size() > 1 ? "Left and right for the others    Esc goes back" : "Menu changes it    Esc goes back" : note, W - 24 - width(r, SMALL) - x, SMALL), SMALL, note.empty() ? 2 : 3);
        };
        auto words = [&](std::string B::Graph::*what, const char* label) { std::string s = theGraph().*what; if (askWords("Words on the graph", label, s)) { s = Document::tidy(s); if (s.size() > 120) s.resize(Document::tidy(s.substr(0, 120)).size()); if (s != theGraph().*what) change([&](B::Graph& g) { g.*what = s; }); } };
        for (;;) {
            if (book.tables.size() <= size_t(on.t) || book.tables[size_t(on.t)].graphs.size() <= on.i) { const auto l = allGraphs(); if (l.empty()) break; on = l[0]; }
            graphWas = on;
            if (all) { drawIt(); bottom(); all = false; }
            Event e = wait();
            if (e.kind == Event::TICK) { const bool was = failed; if (changed && ++since >= 5) save(); if (failed != was) bottom(); continue; }
            if (e.kind == Event::PEN) {
                if (e.y < H - ENTRY) { e.kind = Event::KEY; e.key = DO_MENU; }
                else if (e.x < 6 + B::Graph::KINDS * WIDE) { e.kind = Event::KEY; e.key = KINDS_ + std::clamp((e.x - 4) / WIDE, 0, B::Graph::KINDS - 1); }
                else break;
            }
            if (e.kind != Event::KEY || !e.key) continue;
            if (e.key == DO_MENU || e.key == ENTER) {
                static const Item I[] = {{"Words on it\u2026", TITLES}, {"How it looks\u2026", LOOK}, {"What's in it\u2026", IN}, {"From and to\u2026", SCALE}, {"Rows for columns", TURN}, {"Keep a picture of it", PICTURE}, {"Another graph", ANOTHER}, {"Undo", UNDO_}, {"Delete it", REMOVE}, {"Back to the table", BACK_}};
                e = menu(I, 10);
                if (e.key == TITLES) { static const Item J[] = {{"The title\u2026", WORDS_}, {"What's along it\u2026", WORDS_ + 1}, {"What's up the side\u2026", WORDS_ + 2}}; e = menu(J, 3); }
                if (!e.key) continue;
            }
            const std::string noted = std::exchange(note, "");
            all = true;
            if (e.ctrl && e.key < UP) { const int k = e.key | 32; e.key = k == 'z' ? int(UNDO_) : k == 'y' ? int(REDO_) : k == 's' ? (save(), 0) : 0; }
            if (e.key >= '1' && e.key < '1' + B::Graph::KINDS) e.key = KINDS_ + e.key - '1';
            if (e.key >= KINDS_ && e.key < KINDS_ + int(B::Graph::KINDS)) { if (theGraph().kind != e.key - KINDS_) change([&](B::Graph& g) { g.kind = uint8_t(e.key - KINDS_); if (g.kind == B::Graph::PIE || g.kind == B::Graph::POINTS) g.heap = B::Graph::APART; if (g.kind == B::Graph::POINTS) g.marks = true; }); continue; }
            if (isGo(e.key)) { then = e.key == GO_SHEET ? 0 : e.key; done = then != 0; break; }
            switch (e.key) {
                case ESC: case BACK_: draw(); return;
                case LEFT: case RIGHT: case UP: case DOWN: case TAB: {
                    const auto l = allGraphs();
                    if (l.size() < 2) { all = false; continue; }
                    const size_t n = size_t(std::find(l.begin(), l.end(), on) - l.begin());
                    on = l[(n + (e.key == LEFT || e.key == UP ? l.size() - 1 : 1)) % l.size()];
                    break;
                }
                case UNDO_: case REDO_: if (!(e.key == UNDO_ ? past : future).empty()) { turn(e.key == UNDO_ ? past : future, e.key == UNDO_ ? future : past); } break;
                case WORDS_: words(&B::Graph::title, "Title"); break;
                case WORDS_ + 1: words(&B::Graph::along, "Along it"); break;
                case WORDS_ + 2: words(&B::Graph::up, "Up the side"); break;
                case LOOK: {
                    const B::Graph g = theGraph();
                    const bool points = g.kind == B::Graph::POINTS, pie = g.kind == B::Graph::PIE;
                    static const std::vector<std::string> YES{"No", "Yes"};
                    std::vector<FormRow> f;
                    f.push_back({.label = "What's what, at the side", .value = g.key, .names = YES});
                    f.push_back({.label = pie ? "How much of it each is" : "The numbers on it", .value = g.numbers, .names = YES});
                    if (!pie) f.push_back({.label = "Lines to go by", .value = g.grid, .names = YES});
                    if (points) f.push_back({.label = "Joined up", .value = g.joined, .names = YES}); else if (!pie) f.push_back({.label = "Several numbers", .value = g.heap, .names = {"Apart", "On top of each other", "As shares of it all"}});
                    if (points || g.kind == B::Graph::LINES) f.push_back({.label = "Marks where they are", .value = g.marks, .names = YES});
                    if (!form("How it looks", f)) break;
                    B::Graph n = g;
                    n.key = f[0].value; n.numbers = f[1].value;
                    if (!pie) { n.grid = f[2].value; if (points) n.joined = f[3].value; else n.heap = uint8_t(f[3].value); }
                    if (f.size() > 4) n.marks = f[4].value || (points && !n.joined);
                    if (!(n == g)) change([&](B::Graph& x) { x = n; });
                    break;
                }
                case SCALE: {
                    if (theGraph().kind == B::Graph::PIE) { note = "A pie has no scale"; break; }
                    B::Look l;
                    double v[2] = {theGraph().least, theGraph().most};
                    bool out = false;
                    for (int i = 0; i < 2 && !out; i++) {
                        std::string s = v[i] == v[i] ? B::showNumber(v[i], l) : "";
                        if (!askWords("How far it goes", i ? "To" : "From", s, false, "Leave it empty for the graph to choose")) { out = true; break; }
                        B::Look any;
                        if (s.empty()) v[i] = NAN; else if (!B::number(s, v[i], &any)) { note = "That isn't a number"; out = true; }
                    }
                    if (out) break;
                    if (v[0] >= v[1]) { note = "It has to go up"; break; }
                    change([&](B::Graph& g) { g.least = v[0]; g.most = v[1]; });
                    break;
                }
                case TURN: {
                    B::Range r;
                    bool byRows = false;
                    if (!graph::whole(book, on.t, theGraph(), r, byRows)) { note = "What's in it isn't all in one place"; break; }
                    const B::Graph n = graph::guess(book, r, byRows ? 1 : 2);
                    if (n.series.empty()) { note = "There's nothing the other way"; break; }
                    change([&](B::Graph& g) { g.series = n.series; });
                    break;
                }
                case IN: inside(on); break;
                case PICTURE: {
                    drawIt();
                    const std::string png = picture::png(hw::screen, W, H - ENTRY, hw::LINE);
                    std::string name = theGraph().title.empty() ? "Graph" : theGraph().title;
                    card.makeFolder("PICTURES", now().dos);
                    name = freshName(card, "PICTURES", name, ".png");
                    note = card.write("PICTURES", name, png, now().dos) ? "\u201C" + name + "\u201D is in PICTURES. Words can put it in" : "It couldn't be put on the card";
                    break;
                }
                case ANOTHER: newOne = true; draw(); says = "Choose what it's of, and then Graph in the menu or Ctrl+H"; status(); return;
                case REMOVE:
                    if (ask("Delete this graph?", "The numbers in the table stay as they are.", "Delete", "Keep it") == 0) change([&](B::Graph&) { auto& v = book.tables[size_t(on.t)].graphs; v.erase(v.begin() + long(on.i)); });
                    break;
                default: note = noted; all = false; break;
            }
        }
        draw();
    }
    bool newOne = false;                             // the next time a graph's asked for it's to be a new one

    // Which numbers a graph shows, one lot at a time.
    void inside(Which on) {
        enum { NAME_ = 0x120260, NUMBERS_, LABELS_, OUT_ };
        for (int k = 0;;) {
            auto& g = book.tables[size_t(on.t)].graphs[on.i];
            std::vector<std::string> l;
            for (auto& s : g.series) { std::string n = book.wordsOf(on.t, s.name); l.push_back((n.empty() ? "" : n + ":  ") + plainly(on.t, s.values)); }
            if (l.size() < B::SERIES) l.push_back("More numbers\u2026");
            k = pick("What's in the graph", l, k);
            if (k < 0) return;
            const bool more = size_t(k) == g.series.size();
            Event e;
            if (more) e.key = NUMBERS_; else { static const Item I[] = {{"Its name\u2026", NAME_}, {"Where its numbers are\u2026", NUMBERS_}, {"What they're of\u2026", LABELS_}, {"Take it out", OUT_}}; e = menu(I, 4); }
            if (!e.key) continue;
            if (isGo(e.key)) return;
            B::Series s = more ? B::Series{"", g.series.empty() ? "" : g.series[0].labels, ""} : g.series[size_t(k)];
            if (e.key == OUT_) {
                if (g.series.size() < 2) { ask("It's all there is in it", "Delete the graph instead, if it isn't wanted.", "Right"); continue; }
                if (!allowed()) return;
                remember(keepGraphs());
                g.series.erase(g.series.begin() + k);
                continue;
            }
            std::string& what = e.key == NAME_ ? s.name : e.key == LABELS_ ? s.labels : s.values;
            std::string w = plainly(on.t, what);
            if (!askWords("What's in the graph", e.key == NAME_ ? "Name" : e.key == LABELS_ ? "Of" : "Numbers", w, false, e.key == NAME_ ? "Words, or the place that has them: B1" : "A place, like B2:B9")) continue;
            B::Range r;
            std::string big = w;
            bool in = false;
            for (char& c : big) { if (c == '\'') in = !in; else if (!in && c >= 'a' && c <= 'z') c = char(c - 32); }
            if (book.range(on.t, big, r)) what = book.placeOf(r);
            else if (e.key == NAME_ || (w.empty() && e.key == LABELS_)) what = Document::tidy(w);
            else { ask("That isn't a place", "It should be something like B2:B9, or Sheet2!B2:B9.", "Right"); continue; }
            if (!allowed()) return;
            remember(keepGraphs());
            if (more) { g.series.push_back(s); continue; }
            // They're all of the same things, unless they're points.
            if (e.key == LABELS_ && g.kind != B::Graph::POINTS) for (auto& q : g.series) q.labels = s.labels;
            g.series[size_t(k)] = s;
        }
    }
    std::string plainly(int t, const std::string& place) const {              // as someone would type it
        B::Range r;
        if (!book.range(t, place, r)) return place;
        std::string s = B::cellName(r.r0, r.c0);
        if (r.size() > 1) s += ":" + B::cellName(r.r1, r.c1);
        return r.t == t ? s : B::quoted(book.tables[size_t(r.t)].name) + "!" + s;
    }

    static constexpr int UNDO = 0x120000, REDO = UNDO + 1, LOOKS = UNDO + 2, SHAPE = UNDO + 3, TABLES = UNDO + 4, TOTAL = UNDO + 5, DOWN_ = UNDO + 6, ACROSS = UNDO + 7, FIND = UNDO + 8, AGAIN = UNDO + 9, SAVE_AS = UNDO + 10, CLOSE = UNDO + 11, BOLD_ = UNDO + 12, SLOPE = UNDO + 13, MORE = UNDO + 14, FEWER = UNDO + 15,
        SIDES = UNDO + 16, ROWS_IN = UNDO + 20, COLS_IN = UNDO + 21, ROWS_OUT = UNDO + 22, COLS_OUT = UNDO + 23, WIDER = UNDO + 24, NARROWER = UNDO + 25, FIT = UNDO + 26, STILL = UNDO + 27, SORT_UP = UNDO + 28, SORT_DOWN = UNDO + 29, NEXT_TABLE = UNDO + 30, NEW_TABLE = UNDO + 31, RENAME = UNDO + 32, DELETE_TABLE = UNDO + 33, PASSWORD = UNDO + 34, GRAPH = UNDO + 35, UNDER = UNDO + 36, NUMBERS = UNDO + 37, SHADE = UNDO + 38, EDGES = UNDO + 39, FORMAT = UNDO + 40, SHADES = UNDO + 50, INKS = UNDO + 70, EDGE = UNDO + 90, DATES = UNDO + 100, DATE_ = UNDO + 110, FONT_ = UNDO + 111, SIZE_ = UNDO + 112, COLOUR = UNDO + 113, SORT_BY = UNDO + 114, NAMES = UNDO + 115, LOCK = UNDO + 116, LET_OUT = UNDO + 117, GO_TO = UNDO + 118, SEE_PAGES = UNDO + 119, PAPER = UNDO + 120, PDF = UNDO + 121, FILING = UNDO + 122;
    static constexpr int32_t PAINT[8] = {-1, 0xE7E6E6, 0xFFF2CC, 0xDDEBF7, 0xE2EFDA, 0xF8CBAD, 0x808080, 0x1F3864};

    void key(Event e) {
        if (typing) { typingKey(e); return; }
        if (e.key == DO_MENU) {
            const Item I[] = {{"Undo", UNDO}, {allGraphs().empty() || newOne ? "Graph" : "Graphs", GRAPH}, {"Numbers: \xC2\xA3, %, date\u2026", NUMBERS}, {"Looks: bold, borders\u2026", LOOKS}, {"Rows, columns, sorting\u2026", SHAPE}, {"Tables, names, locks\u2026", TABLES}, {"Add up", TOTAL}, {"Copy down", DOWN_}, {"Copy across", ACROSS}, {"Find", FIND}, {"Go to\u2026", GO_TO}, {"File: pages, PDF, save as\u2026", FILING}};
            e = menu(I, 12);
        }
        if (e.key == FILING) { const Item I[] = {{"See the pages", SEE_PAGES}, {"Paper, top and bottom\u2026", PAPER}, {"Make a PDF", PDF}, {"Save as\u2026", SAVE_AS}, {lock.password.empty() ? "Give it a password\u2026" : "Its password\u2026", PASSWORD}, {"Close it", CLOSE}}; e = menu(I, 6); }
        if (e.key == NUMBERS) {
            static const Item I[] = {{"Plain", FORMAT + B::PLAIN}, {"1,234.50", FORMAT + B::FIXED}, {"\xC2\xA3 1,234.50", FORMAT + B::POUNDS}, {"$ 1,234.50", FORMAT + B::DOLLARS}, {"\xE2\x82\xAC 1,234.50", FORMAT + B::EUROS}, {"Per cent", FORMAT + B::PERCENT}, {"Date\u2026", DATE_}, {"Time", FORMAT + B::TIME}, {"1.23E+06", FORMAT + B::SCIENCE}, {"Hidden", FORMAT + B::HIDDEN}, {"More decimal places", MORE}, {"Fewer decimal places", FEWER}};
            e = menu(I, 12);
        }
        if (e.key == DATE_) { static const Item I[] = {{"25 Dec 2026", DATES}, {"25/12/2026", DATES + 1}, {"25 December 2026", DATES + 2}, {"Dec 2026", DATES + 3}, {"Fri 25 Dec", DATES + 4}}; e = menu(I, 5); }
        if (e.key == LOOKS) {
            static const Item I[] = {{"Bold", BOLD_}, {"Italic", SLOPE}, {"Underlined", UNDER}, {"Font\u2026", FONT_}, {"Size\u2026", SIZE_}, {"Colour\u2026", COLOUR}, {"Shading\u2026", SHADE}, {"Borders\u2026", EDGES}, {"Left", SIDES + B::LEFT}, {"Middle", SIDES + B::CENTRE}, {"Right", SIDES + B::RIGHT}};
            e = menu(I, 11);
        }
        if (e.key == COLOUR) { static const Item I[] = {{"Black", INKS}, {"Red", INKS + 1}, {"Blue", INKS + 2}, {"Green", INKS + 3}, {"Grey", INKS + 4}, {"White", INKS + 5}}; e = menu(I, 6); }
        if (e.key == SHADE) { static const Item I[] = {{"None", SHADES}, {"Light grey", SHADES + 1}, {"Light yellow", SHADES + 2}, {"Light blue", SHADES + 3}, {"Light green", SHADES + 4}, {"Orange", SHADES + 5}, {"Dark grey", SHADES + 6}, {"Dark blue", SHADES + 7}}; e = menu(I, 8); }
        if (e.key == EDGES) { static const Item I[] = {{"All round each", EDGE}, {"Round the outside", EDGE + 1}, {"Under", EDGE + 2}, {"Over", EDGE + 3}, {"Thick, round the outside", EDGE + 4}, {"Thick, under", EDGE + 5}, {"Double, under", EDGE + 6}, {"None", EDGE + 7}}; e = menu(I, 8); }
        if (e.key == SHAPE) {
            const Item I[] = {{"Put rows in", ROWS_IN}, {"Put columns in", COLS_IN}, {"Take rows out", ROWS_OUT}, {"Take columns out", COLS_OUT}, {"Wider", WIDER}, {"Narrower", NARROWER}, {"As wide as it needs", FIT}, {table().stillRows || table().stillColumns ? "Let the headings go" : "Keep headings in sight", STILL}, {"Sort by this, A to Z", SORT_UP}, {"Sort by this, Z to A", SORT_DOWN}, {"Sort by several\u2026", SORT_BY}};
            e = menu(I, 11);
        }
        if (e.key == TABLES) { const B::Cell* x = table().at(at.r, at.c); const Item I[] = {{"Next table", NEXT_TABLE}, {"New table", NEW_TABLE}, {"Rename this table\u2026", RENAME}, {"Delete this table", DELETE_TABLE}, {"Names for places\u2026", NAMES}, {table().locked ? "Unlock this table" : "Lock this table", LOCK}, {x && x->look.open ? "These cells get locked with it" : "These cells stay unlocked", LET_OUT}}; e = menu(I, table().locked ? 6 : 7); }
        if (e.key == DO_CLIP) e = clipMenu();
        if (!e.key) return;
        if (!says.empty()) { says.clear(); status(); }
        if (isGo(e.key)) { if (e.key == GO_SHEET) return; then = e.key; done = true; return; }
        if (e.key == DO_BIGGER || e.key == DO_SMALLER) {
            const int n = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3);
            if (n == settings.size) return;
            settings.size = uint8_t(n); settingsChanged = true;
            follow(at); draw();
            return;
        }
        if (e.key >= FORMAT && e.key < FORMAT + 10) { format(e.key - FORMAT); return; }
        if (e.key >= DATES && e.key < DATES + 5) { look([&](B::Look& l) { l.format = B::DATE; l.places = uint8_t(e.key - DATES); }); return; }
        if (e.key >= SIDES && e.key < SIDES + 4) { align(e.key - SIDES); return; }
        if (e.key >= SHADES && e.key < SHADES + 8) { const uint8_t c = B::colour(PAINT[e.key - SHADES]); look([&](B::Look& l) { l.shade = c; if (e.key >= SHADES + 6) { if (!l.ink) l.ink = B::colour(0xFFFFFF); } else if (l.ink && B::colours[l.ink] == 0xFFFFFF) l.ink = 0; }); return; }
        if (e.key >= INKS && e.key < INKS + 6) { static constexpr int32_t C[] = {-1, 0xC00000, 0x0563C1, 0x2E7D32, 0x808080, 0xFFFFFF}; const uint8_t c = B::colour(C[e.key - INKS]); look([&](B::Look& l) { l.ink = c; }); return; }
        if (e.key >= EDGE && e.key < EDGE + 8) { edges(e.key - EDGE); return; }
        if (e.ctrl && e.key < UP) switch (e.key | 32) {
            case 'z': e.key = UNDO; break;
            case 'y': e.key = REDO; break;
            case 'b': e.key = BOLD_; break;
            case 'i': e.key = SLOPE; break;
            case 'u': e.key = UNDER; break;
            case 'h': e.key = GRAPH; break;
            case 'l': align(B::LEFT); return;
            case 'e': align(B::CENTRE); return;
            case 'r': align(B::RIGHT); return;
            case '0': format(B::PLAIN); return;
            case '1': format(B::FIXED); return;
            case '2': format(B::POUNDS); return;
            case '3': format(B::PERCENT); return;
            case '4': format(B::DATE); return;
            case '.': e.key = MORE; break;
            case ',': e.key = FEWER; break;
            case 't': e.key = TOTAL; break;
            case 'd': e.key = DOWN_; break;
            case 'f': e.key = FIND; break;
            case 'j': e.key = GO_TO; break;
            case 'p': e.key = SEE_PAGES; break;
            case 'n': e.key = NAMES; break;
            case 'g': e.key = AGAIN; break;
            case 's': save(); return;
            case 'w': case 'q': done = true; return;
            case 'a': { int r, c; table().size(r, c); at = {0, 0}; from = {std::max(0, r - 1), std::max(0, c - 1)}; follow(at); show(); return; }
            case 'c': copy(); return;
            case 'x': copy(); clear(); return;
            case 'v': paste(); return;
            default: return;
        }
        const int page = std::max(1, rowsShown() - table().stillRows - 1);
        switch (e.key) {
            case UNDO: turn(past, future); return;
            case REDO: turn(future, past); return;
            case BOLD_: bold(false); return;
            case SLOPE: bold(true); return;
            case UNDER: { const B::Cell* x = table().at(at.r, at.c); const bool on = !(x && x->look.under); look([&](B::Look& l) { l.under = on; }); return; }
            case GRAPH: if (newOne || !(at == from)) { newOne = false; newGraph(); } else toGraphs(); return;
            case MORE: places(1); return;
            case FEWER: places(-1); return;
            case TOTAL: total(); return;
            case DOWN_: fillFrom(true); return;
            case ACROSS: fillFrom(false); return;
            case FIND: find(false); return;
            case AGAIN: find(true); return;
            case SAVE_AS: saveAs(); return;
            case GO_TO: goTo(); return;
            case SORT_BY: sortBy(); return;
            case NAMES: names(); return;
            case LOCK: lockUpOrNot(); return;
            case LET_OUT: { const B::Cell* x = table().at(at.r, at.c); const bool on = !(x && x->look.open); look([&](B::Look& l) { l.open = on; }); if (says.empty()) says = on ? "They can still be changed when the table's locked" : ""; status(); return; }
            case FONT_: if (loose()) fonts(); return;
            case SIZE_: if (loose()) sizes(); return;
            case SEE_PAGES: onPaper(false); return;
            case PDF: onPaper(true); return;
            case PAPER: paper(); return;
            case PASSWORD:
                if (!file.name.empty() && B::kindOf(file.name) != B::XLSX) { says = "Only Excel files can have one here: Save as makes it one"; status(); return; }
                if (choosePassword(card, lock)) { touched(); save(); says = lock.password.empty() ? "It hasn't got one now" : "It has a password now"; }
                draw();
                return;
            case ROWS_IN: insert(true, false); return;
            case COLS_IN: insert(false, false); return;
            case ROWS_OUT: insert(true, true); return;
            case COLS_OUT: insert(false, true); return;
            case WIDER: wide(1); return;
            case NARROWER: wide(-1); return;
            case FIT: wide(0); return;
            case STILL: still(); return;
            case SORT_UP: sort(true); return;
            case SORT_DOWN: sort(false); return;
            case NEXT_TABLE: if (book.tables.size() < 2) { says = "There's only one table. \u201CNew one\u201D makes another"; status(); } else turnTo((tab + 1) % int(book.tables.size())); return;
            case NEW_TABLE: if (book.tables.size() < 30 && allowed()) { rememberAll(); book.addTable(nameFor()); commas(); turnTo(int(book.tables.size()) - 1); } return;
            case RENAME: {
                std::string s = table().name;
                if (!line("Name", s) || s.empty() || s == table().name) return;
                for (char& c : s) if (strchr("[]*?:/\\", c)) c = ' ';
                if (s.size() > 31) s.resize(31);
                s = Document::tidy(s);
                if (const int t = book.tableOf(s); t >= 0 && t != tab) { says = "There's one called that already"; status(); return; }
                if (allowed()) { rememberAll(); book.renameTable(tab, s); draw(); }
                return;
            }
            case DELETE_TABLE:
                if (book.tables.size() < 2) { says = "It's the only one"; status(); return; }
                if (!loose() || !allowed()) return;
                if (ask("Delete this table?", fitted("\u201C" + table().name + "\u201D and all that's in it.", 420), "Delete", "Keep it") == 0) { rememberAll(); book.removeTable(tab); tab = std::max(0, tab - 1); at = from = At(); top = left = 0; }
                draw();
                return;
            case CLOSE: case ESC: if (!(at == from) && e.key == ESC) { from = at; show(); return; } done = true; return;
            case UP: go(e.ctrl ? jump(-1, 0) : At{at.r - 1, at.c}, e.shift); break;
            case DOWN: go(e.ctrl ? jump(1, 0) : At{at.r + 1, at.c}, e.shift); break;
            case LEFT: go(e.ctrl ? jump(0, -1) : At{at.r, at.c - 1}, e.shift); break;
            case RIGHT: go(e.ctrl ? jump(0, 1) : At{at.r, at.c + 1}, e.shift); break;
            case PAGEUP: if (e.ctrl) { turnTo(tab - 1); return; } go({at.r - page, at.c}, e.shift); break;
            case PAGEDOWN: if (e.ctrl) { turnTo(tab + 1); return; } go({at.r + page, at.c}, e.shift); break;
            case HOME: go(e.ctrl ? At{0, 0} : At{at.r, 0}, e.shift); break;
            case END: { int r, c; table().size(r, c); if (!e.ctrl) for (c = B::COLUMNS; c > 1 && !full(at.r, c - 1); c--) {} go({e.ctrl ? std::max(0, r - 1) : at.r, std::max(0, c - 1)}, e.shift); break; }
            case TAB: go({at.r, at.c + (e.shift ? -1 : 1)}); break;
            case ENTER: { const B::Cell* x = table().at(at.r, at.c); begin(x ? book.typed(*x) : "", !x); return; }
            case BACK: case FORWARD: clear(); return;
            default: if (!e.ctrl && e.key >= ' ' && e.key < UP) begin(utf8(uint32_t(e.key)), true); return;
        }
        show();
    }

    int resizing = -1, resizeFrom = 0, resizeWas = 0;
    void pen(const Event& e) {
        if (e.kind == Event::UP) { resizing = -1; return; }
        if (resizing >= 0) {                         // dragging the edge of a column
            const int each = glyph('0', styled(0, std::min<int>(settings.size, 3))).advance;
            table().widths[resizing] = uint16_t(std::clamp(resizeWas + (e.x - resizeFrom) * 10 / each, 20, 520));
            touched(); show();
            return;
        }
        if (e.kind == Event::PEN && e.y < BAR) {
            for (int i = 0; i < TOOLS; i++) if (e.x >= TOOL + i * 25 && e.x < TOOL + i * 25 + 24) {
                static const int DOES[TOOLS] = {TOTAL, FORMAT + B::POUNDS, FORMAT + B::PERCENT, BOLD_, GRAPH};
                if (typing) { if (!commit(0, 0)) return; show(); }
                Event k{Event::KEY};
                k.key = DOES[i];
                key(k);
                return;
            }
            if (!typing && e.x >= NAME && e.x < TOOL) { const B::Cell* x = table().at(at.r, at.c); begin(x ? book.typed(*x) : "", false); }
            return;
        }
        if (e.kind == Event::PEN && e.y >= FOOT) {
            if (typing) { if (!commit(0, 0)) return; show(); }
            for (auto& t : tabs) if (e.x >= t.x && e.x < t.x + t.w) { turnTo(t.c); return; }
            show();
            return;
        }
        const auto l = columns();
        int c = -1;
        for (auto& k : l) if (e.x >= k.x && e.x < k.x + k.w) c = k.c;
        if (e.x >= SIDE && c < 0) c = l.back().c;
        int r = 0;
        lay();
        for (auto& k : shown) if (e.y >= k.y || &k == &shown[0]) r = std::min(k.r, B::ROWS - 1);
        const bool stretch = e.kind == Event::MOVE;
        if (typing && e.y >= GRID && c >= 0) {       // a tap puts a place in a sum
            if (pointing || (field.at == field.text.size() && wants(field.text))) { pointTo({r, c}, stretch && pointing); return; }
            if (stretch) return;
        }
        if (typing) { if (!commit(0, 0)) return; show(); }
        if (e.y < GRID && c >= 0) {
            if (!stretch) for (auto& k : l) if (std::abs(e.x - (k.x + k.w)) <= 5) { if (!loose() || !allowed()) return; resizing = k.c; resizeFrom = e.x; auto i = table().widths.find(k.c); resizeWas = i == table().widths.end() ? B::USUAL_WIDTH : i->second; return; }
            if (!stretch) from = {B::ROWS - 1, c};   // the whole column
            at = {0, c};
        } else if (c < 0) { if (!stretch) from = {r, B::COLUMNS - 1}; at = {r, 0}; }
        else if (!stretch && at == At{r, c} && at == from) { key({Event::KEY, ENTER}); return; }
        else { at = {r, c}; if (!stretch) from = at; follow(at); }
        show();
    }

    void tick() {
        if (changed && !typing && ++since >= (book.count() > 1500 ? 12 : 5)) save();
        if (const int d = now().day; d != dayWas) { dayWas = d; B::today = clockDays(); book.workOut(); show(); }
        bar();
    }

    // ------------------------------------------------ drawing

    static constexpr int TOOLS = 5, TOOL = W - 60 - TOOLS * 25;
    std::vector<Column> tabs;                        // where the tables' names are, at the bottom

    void draw() { tallKnown = false; headsWas = barWas = 0; foot.clear(); for (auto& d : drawn) d = Drawn(); fill(0, 0, W, H, 0); fill(0, FOOT, W, 1, 2); show(); }

    static uint32_t mix(uint32_t h, uint32_t v) { h = (h ^ v) * 16777619u; return h ^ h >> 15; }
    static uint32_t mix(uint32_t h, const std::string& s) { for (char c : s) h = mix(h, uint8_t(c)); return mix(h, 256); }

    void bar() {
        const Now t = now();
        const char clock[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        const Box b = chosen();
        const B::Cell* x = table().at(at.r, at.c);
        const std::string name = b.one() || typing ? B::cellName(at.r, at.c) : b.r0 == 0 && b.r1 == B::ROWS - 1 ? B::columnName(b.c0) + ":" + B::columnName(b.c1) : std::to_string(b.r1 - b.r0 + 1) + "\u00D7" + std::to_string(b.c1 - b.c0 + 1);
        const std::string in = typing ? field.text : x ? book.typed(*x) : "";
        uint32_t h = mix(mix(mix(1, name), in), std::string(clock));
        h = mix(mix(h, uint32_t(typing ? field.at + 1 : 0)), x ? uint32_t(x->look.format | x->look.bold << 4) : 0);
        if (h == barWas) return;
        barWas = h;
        fill(0, 0, W, BAR, 0);
        ui::text((NAME - width(name, SMALL)) / 2, 3, name, SMALL);
        if (typing) field.draw(NAME, 0, TOOL - NAME - 6, true, "", BAR - 1);
        else { frame(NAME, 0, TOOL - NAME - 6, BAR - 1, 2); ui::text(NAME + 7, 1, fitted(in, TOOL - NAME - 20)); }
        for (int i = 0; i < TOOLS; i++) {
            const int l = TOOL + i * 25;
            frame(l, 1, 23, BAR - 4, 2);
            if (!i) { fill(l + 6, 5, 11, 2, 3); fill(l + 6, 17, 11, 2, 3); for (int k = 0; k < 6; k++) { fill(l + 6 + k, 6 + k, 2, 1, 3); fill(l + 6 + k, 17 - k, 2, 1, 3); } }        // a sigma
            else if (i == 4) { fill(l + 4, 4, 1, 15, 3); fill(l + 4, 18, 16, 1, 3); fill(l + 7, 12, 3, 6, 3); fill(l + 11, 6, 3, 12, 2); fill(l + 15, 9, 3, 9, 3); }        // a graph
            else { const char* s = i == 1 ? "\xC2\xA3" : i == 2 ? "%" : "B"; const Font& f = i == 3 ? ::BOLD : TEXT; ui::text(l + (23 - width(s, f)) / 2, 0, s, f); }
            if (x && (i == 1 ? x->look.format == B::POUNDS : i == 2 ? x->look.format == B::PERCENT : i == 3 && x->look.bold)) invert(l + 1, 2, 21, BAR - 6);
        }
        ui::text(W - 10 - width(clock), 1, clock);
    }

    void status() {
        const Box b = chosen();
        std::string r = changed ? "Not saved yet" : file.name.empty() ? "" : "Saved", l = failed ? "Can't save: the card may be full, locked or out of its slot" : says;
        if (!b.one() && !typing) {                   // what's chosen comes to
            double sum = 0; int n = 0;
            const B::Look* k = nullptr;
            for (auto& [key, c] : table().cells) { const int rr = B::rowOf(key), cc = B::columnOf(key); if (cc > b.c1) break; if (cc < b.c0 || rr < b.r0 || rr > b.r1 || c.type != B::NUMBER) continue; sum += c.n; n++; if (!k) k = &c.look; }
            if (n) { B::Look f = k->format == B::DATE || k->format == B::TIME || k->format == B::HIDDEN ? B::Look() : *k; r = "Sum " + B::showNumber(sum, f) + "    Average " + B::showNumber(sum / n, f) + "    " + std::to_string(n) + (n == 1 ? " number" : " numbers"); }
        }
        if (typing) r = "Enter puts it in    Esc doesn't";
        std::string all = l + '\n' + r + '\n' + std::to_string(tab);
        for (auto& t : book.tables) all += '\n' + t.name;
        if (all == foot) return;
        foot = all;
        fill(0, FOOT + 1, W, H - FOOT - 1, 0);
        tabs.clear();
        if (!l.empty()) { ui::text(10, FOOT + 1, fitted(l, W - 20, SMALL), SMALL); return; }
        const int stop = W - 30 - width(r, SMALL);
        int x = 4;
        // From far enough along that the one it's on can be seen.
        int first = 0, need = 0;
        for (int i = tab; i >= 0; i--) { need += std::min(width(book.tables[size_t(i)].name, SMALL), 120) + 16; if (need > stop && i < tab) { first = i + 1; break; } }
        for (int i = first; i < int(book.tables.size()); i++) {
            const std::string s = fitted(book.tables[size_t(i)].name, 120, SMALL);
            const int w = width(s, SMALL) + 14;
            if (x + w > stop) break;
            ui::text(x + 7, FOOT + 1, s, SMALL);
            if (i == tab) invert(x, FOOT + 1, w, H - FOOT - 2);
            tabs.push_back({i, x, w});
            x += w + 2;
        }
        ui::text(W - 10 - width(r, SMALL), FOOT + 1, r, SMALL, 2);
    }

    // A number in no more room than there is.
    std::string fits(const B::Cell& c, int room, const Font& f) const {
        std::string s = book.show(c);
        if (c.type != B::NUMBER || width(s, f) <= room) return s;
        if (c.look.format == B::PLAIN) for (int p = 9; p > 1; p--) { char b[340]; snprintf(b, sizeof b, "%.*g", p, c.n); const char* e = strchr(b, 'e'); if (width(b, f) <= room && (!e || room > 40)) return b; }
        return std::string(size_t(std::max(1, room / std::max<int>(1, glyph('#', f).advance))), '#');
    }

    static int lightOf(int32_t c) { return ((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }
    // What's on the screen, and a row and a column more: found all at once, as looking for each would take too long.
    std::vector<const B::Cell*> seen; size_t across = 0;
    void look(const std::vector<Column>& l, int n) {
        across = l.size() + 1;
        seen.assign(across * size_t(n + 1), nullptr);
        for (size_t k = 0; k < across; k++) {
            const int c = k < l.size() ? l[k].c : l.back().c + 1;
            if (c >= B::COLUMNS) break;
            auto i = table().cells.end();
            int was = -2;
            for (int q = 0; q <= n; q++) {
                const int r = q < n ? shown[size_t(q)].r : shown.back().r + 1;
                if (r >= B::ROWS) break;
                if (r != was + 1) i = table().cells.lower_bound(B::key(r, c));
                was = r;
                if (i != table().cells.end() && i->first == B::key(r, c)) { seen[size_t(q) * across + k] = &i->second; ++i; }
            }
        }
    }
    int toneOf(int i, size_t k, bool in) const {     // how dark it is behind it. in: it's chosen
        const B::Cell* x = seen[size_t(i) * across + k];
        const int32_t s = x ? B::colours[x->look.shade] : -1;
        const int t = s < 0 ? 0 : lightOf(s) > 165 ? 1 : lightOf(s) > 75 ? 2 : 3;
        return !in ? t : t == 3 ? 2 : t + 1;
    }
    // The lines under it and to its right, whichever cell has them; and over it and to its left, but only where there's nothing before it.
    uint32_t linesOf(int i, size_t k, bool first, bool start) const {
        auto of = [&](size_t at, int side) { const B::Cell* x = seen[at]; return uint32_t(x ? x->look.lines >> side * 2 & 3 : 0); };
        const size_t at = size_t(i) * across + k;
        return std::max(of(at, 2), of(at + across, 0)) | std::max(of(at, 3), of(at + 1, 1)) << 2 | (first ? of(at, 0) : 0) << 4 | (start ? of(at, 1) : 0) << 6;
    }

    void row(int i, const std::vector<Column>& l, const Box& b, const Box& p) {
        const int r = shown[size_t(i)].r, h = shown[size_t(i)].h, y = shown[size_t(i)].y;
        const bool there = r < B::ROWS;
        const std::string name = there ? std::to_string(r + 1) : "";
        const bool inRow = there && r >= b.r0 && r <= b.r1;
        uint32_t k = mix(mix(mix(uint32_t(y << 8 | h), uint32_t(r)), inRow), uint32_t(table().stillColumns << 1 | (r + 1 == table().stillRows)));
        k = mix(k, uint32_t(b.one()));
        if (pointing && r >= p.r0 && r <= p.r1) k = mix(mix(k, uint32_t((r == p.r0) | (r == p.r1) << 1)), uint32_t(p.c0 << 12 | p.c1));    // where the dots' corners are
        std::vector<const B::Cell*> cells(l.size());
        // The first on the screen, or one that follows others that have been scrolled away.
        const bool first = !i || i == table().stillRows;
        auto lines = [&](size_t n) { return there ? linesOf(i, n, first, !n || int(n) == table().stillColumns) : 0; };
        for (size_t n = 0; n < l.size(); n++) {
            const B::Cell* c = cells[n] = seen[size_t(i) * across + n];
            if (c) k = mix(k, uint32_t(c->look.shade | c->look.lines << 8 | c->look.ink << 16 | c->look.under << 24)), k = mix(k, uint32_t(c->look.face << 8 | c->look.size));
            k = mix(k, lines(n));
            if (c && c->type != B::EMPTY) { k = mix(k, book.show(*c)); k = mix(k, uint32_t(c->type | c->look.align << 4 | c->look.bold << 8 | c->look.slope << 9)); } else k = mix(k, 999);
            k = mix(k, uint32_t(l[n].w << 4 | (inRow && l[n].c >= b.c0 && l[n].c <= b.c1) | (r == at.r && l[n].c == at.c) << 1 | (pointing && r >= p.r0 && r <= p.r1 && l[n].c >= p.c0 && l[n].c <= p.c1) << 2));
        }
        if (drawn[i].row == r && drawn[i].check == k) return;
        drawn[i] = {r, k};
        fill(0, y, W, h, 0);
        if (!there) return;
        above = y; below = y + h;
        fill(0, y, SIDE - 1, h - 1, inRow ? 3 : 1);
        if (inRow) { fill(0, y, SIDE - 1, h - 1, 0); }
        ui::text(SIDE - 6 - width(name, SMALL), y + (h - 20) / 2, name, SMALL);
        if (inRow) invert(0, y, SIDE - 1, h - 1);
        fill(SIDE - 1, y, 1, h, 2);
        for (size_t n = 0; n < l.size(); n++) {
            const Column& c = l[n];
            const bool in = inRow && c.c >= b.c0 && c.c <= b.c1 && !b.one();
            const int tone = toneOf(i, n, in && !(at == At{r, c.c}));
            if (tone) fill(c.x, y, std::min(c.w, W - c.x), h, tone > 1 ? 3 - tone : 1);        // the dark ones are turned over afterwards, letters and all
            fill(c.x + c.w - 1, y, c.x + c.w <= W ? 1 : 0, h, c.c + 1 == table().stillColumns ? 3 : in ? 2 : 1);
        }
        fill(SIDE, y + h - 1, W - SIDE, 1, 1);
        if (r + 1 == table().stillRows) fill(0, y + h - 1, W, 1, 3);
        for (size_t n = 0; n < l.size(); n++) {
            const B::Cell* c = cells[n];
            if (!c || c->type == B::EMPTY) continue;
            const Font& f = fontOf(c->look);
            const int room = l[n].w - 8;
            const std::string s = fits(*c, room, f);
            const int w = width(s, f), ty = y + h - (rowHeight() - styledUp(std::min<int>(settings.size, 3)) - styled(0, std::min<int>(settings.size, 3)).up) - f.up;
            const bool words = c->type == B::WORDS;
            const int a = c->look.align ? c->look.align : words ? int(B::LEFT) : c->type == B::NUMBER ? int(B::RIGHT) : int(B::CENTRE);
            int x = l[n].x + 4, stop = std::min(l[n].x + l[n].w - 2, W);
            if (w <= room) x = a == B::RIGHT ? l[n].x + l[n].w - 5 - w : a == B::CENTRE ? l[n].x + (l[n].w - w) / 2 : x;
            else if (words) {                        // words go on over what's empty
                size_t m = n + 1;
                while (m < l.size() && x + w > stop && (!cells[m] || cells[m]->type == B::EMPTY)) { stop = std::min(l[m].x + l[m].w - 2, W); m++; }
                for (size_t q = n; q + 1 < m; q++) if (x + w > l[q].x + l[q].w) { const bool in = inRow && l[q].c >= b.c0 && l[q].c <= b.c1 && !b.one() && !(at == At{r, l[q].c}); const int tone = toneOf(i, q, in); fill(l[q].x + l[q].w - 1, y, 1, h - 1, tone > 1 ? 3 - tone : tone); }
            }
            const int32_t ink = B::colours[c->look.ink];
            const int end = ui::text(x, ty, s, f, ink > 0 && lightOf(ink) > 100 && lightOf(ink) < 220 ? 2 : 3, stop);
            if (c->look.under) fill(x, ty + f.up + 1, end - x, 1, 3);
        }
        for (size_t n = 0; n < l.size(); n++) if (const Column& c = l[n]; toneOf(i, n, inRow && c.c >= b.c0 && c.c <= b.c1 && !b.one() && !(at == At{r, c.c})) > 1) invert(c.x, y, std::min(c.w, W - c.x), h);
        for (size_t n = 0; n < l.size(); n++) {      // borders, on top of the lines that are always there
            const Column& c = l[n];
            const uint32_t m = lines(n);
            if (!m) continue;
            const int w = std::min(c.w, W - c.x), e = c.x + c.w - 1;
            auto across = [&](int k, int ty) { if (k == 3) { fill(c.x - 1, ty - 2, w + 1, 1, 3); fill(c.x - 1, ty - 1, w + 1, 1, 0); fill(c.x - 1, ty, w + 1, 1, 3); } else if (k) fill(c.x - 1, ty - k + 1, w + 1, k, 3); };
            auto down = [&](int k, int tx) { if (k == 3) { fill(tx - 2, y, 1, h, 3); fill(tx - 1, y, 1, h, 0); fill(tx, y, 1, h, 3); } else if (k) fill(tx - k + 1, y, k, h, 3); };
            across(int(m & 3), y + h - 1);
            if (e < W) down(int(m >> 2 & 3), e);
            if (m >> 4 & 3) fill(c.x - 1, y, w + 1, (m >> 4 & 3) == 2 ? 2 : 1, 3);
            if (m >> 6 & 3) fill(c.x, y, (m >> 6 & 3) == 2 ? 2 : 1, h, 3);
        }
        for (auto& c : l) {
            const int w = std::min(c.w, W - c.x);
            if (at == At{r, c.c}) { frame(c.x - 1, y, w + 1, h, 3); frame(c.x, y + 1, w - 1, h - 2, 3); if (toneOf(i, size_t(&c - l.data()), false) > 1) frame(c.x + 1, y + 2, w - 3, h - 4, 0); }
            if (pointing && r >= p.r0 && r <= p.r1 && c.c >= p.c0 && c.c <= p.c1) for (int q = 0; q < w - 1; q += 4) { if (r == p.r0) fill(c.x + q, y, 2, 2, 3); if (r == p.r1) fill(c.x + q, y + h - 3, 2, 2, 3); if (q < h - 1) { if (c.c == p.c0) fill(c.x, y + q, 2, 2, 3); if (c.c == p.c1) fill(c.x + w - 3, y + q, 2, 2, 3); } }
        }
        above = 0; below = H;
    }

    void show() {
        const auto l = columns();
        const Box b = typing ? Box{at.r, at.c, at.r, at.c} : chosen(), p{std::min(point.r, pointFrom.r), std::min(point.c, pointFrom.c), std::max(point.r, pointFrom.r), std::max(point.c, pointFrom.c)};
        uint32_t h = 3;
        for (auto& c : l) h = mix(mix(h, uint32_t(c.c << 10 | c.w)), c.c >= b.c0 && c.c <= b.c1);
        h = mix(h, uint32_t(table().stillColumns));
        if (h != headsWas) {
            headsWas = h;
            fill(0, BAR, W, HEADS, 1);
            fill(0, GRID - 1, W, 1, 2);
            for (auto& c : l) {
                const bool in = c.c >= b.c0 && c.c <= b.c1;
                const std::string s = B::columnName(c.c);
                const int w = std::min(c.w, W - c.x);
                if (in) fill(c.x, BAR, w - 1, HEADS - 1, 0);
                above = BAR; below = GRID - 1;
                ui::text(c.x + (c.w - width(s, SMALL)) / 2, BAR - 2, s, SMALL);
                above = 0; below = H;
                if (in) invert(c.x, BAR, w - 1, HEADS - 1);
                fill(c.x + w - 1, BAR, 1, HEADS, c.c + 1 == table().stillColumns ? 3 : 2);
            }
        }
        lay();
        const int n = int(shown.size());
        look(l, n);
        for (int i = 0; i < n; i++) row(i, l, b, p);
        for (int i = n; i < MOST_ROWS - 1; i++) drawn[i] = Drawn();
        if (const int y = shown.back().y + shown.back().h; y < FOOT && drawn[MOST_ROWS - 1].row != -2 - y) { drawn[MOST_ROWS - 1].row = -2 - y; fill(0, y, W, FOOT - y, 0); }
        bar();
        status();
    }
};
Sheet* Sheet::self = nullptr;
Sheet::Kept Sheet::kept;
}

int sheet(Fat& card) { return Sheet(card).run(); }
