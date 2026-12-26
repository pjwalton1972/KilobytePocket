// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Words: a small word processor. Its files are Word's or OpenOffice's, or plain text. It's made to keep up with fast typing on a
// slow computer: only the paragraph being typed in is set out again, and only the lines that look different are drawn.
#include "words.h"
#include "document.h"
#include "fat.h"
#include "files.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
#include "styles.inc"
using namespace ui;
using D = Document;
constexpr int TOP = 24, FOOT = 220, LEFT_EDGE = 14, RIGHT_EDGE = W - 18, VIEW = TOP + 2, TALL = FOOT - VIEW - 1;
constexpr int INDENT = 24, MOST_ROWS = 16;
constexpr size_t UNDO_MOST = 500000;
const FileUse USE = {"Words", "WORDS", "New document", {{".docx", "Word"}, {".odt", "OpenOffice"}, {".txt", "Plain text"}}, GO_WORDS};

const Font* const FONTS[4][4] = {{&SMALL, &TEXT, &BIG, &HUGE_}, {&BOLD14, &::BOLD, &BOLD22, &BOLD28}, {&SLOPE14, &SLOPE17, &SLOPE22, &SLOPE28}, {&BOTH14, &BOTH17, &BOTH22, &BOTH28}};
constexpr int LINE[4] = {16, 20, 26, 32}, UP_BY[4] = {-2, -2, -1, -3};

struct Pos { int p = 0; uint32_t i = 0; auto operator<=>(const Pos&) const = default; };

class Words {
public:
    explicit Words(Fat& f) : card(f) {}

    int run() {
        self = this;
        leaving = [] { if (self->editing) self->save(); };
        D::breathe = poll;
        int go = 0;
        std::string note;
        for (FilePlace place;;) {
            const Chosen c = chooseFile(card, USE, place, go, note);
            if (c == Chosen::LEAVE) break;
            file = place;
            if (!open(c == Chosen::FRESH, note)) continue;
            editing = true;
            draw();
            while (!done) {
                const Event e = wait();
                if (e.kind == Event::TICK) tick(); else if (e.kind == Event::KEY) key(e); else if (e.kind != Event::DATA) pen(e);
            }
            const bool saved = save();
            editing = false;
            place = file;
            if (!saved && changed) { note = "The last changes couldn't be saved"; }
            past.clear(); future.clear(); pastSize = 0;
            doc = Document();
            if (then) { go = then; break; }
        }
        leaving = nullptr;
        return go;
    }

private:
    static Words* self;
    Fat& card;
    Document doc;
    FilePlace file;                                  // its name's empty until it's saved
    std::vector<std::vector<uint32_t>> set;          // where each paragraph's lines start
    bool editing = false, done = false;
    int then = 0;
    Pos at, from;                                    // the cursor, and the selection's other end
    Pos first;                                       // the line at the top: a paragraph, and which of its lines
    int goal = -1;                                   // where up and down are aiming for
    int marks = -1;                                  // what's typed next will have, or -1 for the same as what's before it
    bool changed = false, failed = false, asked = false, full = false;
    int since = 0;
    size_t count = 0; bool counted = false;          // words
    std::string head, foot, sought, says;
    int tools = -1;
    struct Drawn { int y = -1, h = 0, cursor = -1; uint32_t check = 0; bool operator==(const Drawn&) const = default; } drawn[MOST_ROWS];

    D::Para& para(int p) { return doc.paras[size_t(p)]; }
    const D::Para& para(int p) const { return doc.paras[size_t(p)]; }
    int paras() const { return int(doc.paras.size()); }

    // ------------------------------------------------ files

    bool open(bool fresh, std::string& note) {
        doc = Document(); doc.paras.emplace_back();
        at = from = first = Pos(); goal = marks = -1; then = 0;
        changed = failed = done = asked = full = counted = false; since = 0; says.clear();
        if (fresh) file.name.clear();
        else {
            fill(0, FOOT + 1, W, H - FOOT - 1, 0);
            ui::text(10, FOOT + 1, "Opening it", SMALL);
            std::string raw;
            const char* why = nullptr;
            if (!card.read(file.folder, file.name, raw)) why = "It can't be read from the card";
            else if (raw.size() >= Fat::BIGGEST) why = "It's too big to open here";
            else why = doc.read(raw, D::typeOf(file.name));
            if (why) { note = "\u201C" + file.name + "\u201D didn't open. " + why; return false; }
            if (!doc.lost.empty()) says = "Not shown here: " + doc.lost;
        }
        setAll();
        return true;
    }

    bool save() {
        if (!changed) return true;
        const Now t = now();
        if (file.name.empty()) {
            std::string title;
            for (auto& p : doc.paras) if (p.text.find_first_not_of(" \t\n") != std::string::npos) { title = p.text; break; }
            if (title.empty()) return true;          // nothing worth it yet
            card.makeFolder(USE.folder, t.dos);      // if there isn't one
            file = {USE.folder, freshName(card, USE.folder, title.substr(0, title.find('\n')), ".docx")};
        }
        if (!card.write(file.folder, file.name, doc.write(D::typeOf(file.name), t.dos), t.dos)) { failed = true; since = -30; status(); return false; }
        changed = failed = false;
        status();
        return true;
    }

    void saveAs() {
        FilePlace p = file;
        if (p.name.empty()) { const std::string t = para(0).text; p.name = freshName(card, USE.folder, t.substr(0, t.find('\n')), ".docx"); }
        card.makeFolder(USE.folder, now().dos);
        if (askName(card, USE, p)) { file = p; changed = asked = true; says.clear(); save(); }
        draw();
    }

    // Before the first change to something that has more in it than can be kept.
    bool allowed() {
        if (asked || doc.lost.empty() || file.name.empty()) return true;
        const int a = ask("Keep the original as it is?", fitted("These would go: " + doc.lost, 440), "Change a copy", "Change this one", 0);
        if (a < 0) { draw(); return false; }
        asked = true;
        if (a == 0) {
            card.makeFolder(USE.folder, now().dos);
            const size_t dot = file.name.rfind('.');
            file = {USE.folder, freshName(card, USE.folder, file.name.substr(0, dot) + " (Psion)", file.name.substr(dot))};
        }
        says.clear();
        draw();
        return true;
    }

    // ------------------------------------------------ letters

    static int sizeOf(int kind) { const int z = std::min<int>(settings.size, 3); return kind == D::TITLE ? std::min(z + 2, 3) : kind == D::HEAD1 ? std::min(z + 1, 3) : z; }
    static const Font& fontOf(int kind, int m) { if (kind) m |= kind == D::HEAD3 ? 3 : 1; return *FONTS[m & 3][sizeOf(kind)]; }
    static int lineOf(const D::Para& p) { return LINE[sizeOf(p.kind)]; }
    static int gapOf(const D::Para& p) { return p.list ? 1 : p.kind ? 3 : 5; }              // under a paragraph
    static int indentOf(const D::Para& p) { return p.list ? INDENT * (p.level + 1) : 0; }
    static int advance(uint32_t c, const Font& f, int x) { return c == '\t' ? 40 - x % 40 : glyph(c < 32 ? 0xFFFD : c, f).advance; }

    // Where the line of p that starts at i ends, so where the next one does. Past the end if there isn't one.
    static uint32_t wrap(const D::Para& p, uint32_t i) {
        const std::string_view s = p.text;
        const int most = RIGHT_EDGE - LEFT_EDGE - indentOf(p);
        const Font* f = nullptr;
        int was = -1, x = 0;
        uint32_t space = 0;
        for (size_t k = i; k < s.size();) {
            const size_t here = k;
            const uint8_t a = uint8_t(s[k]);
            if (const int m = uint8_t(p.marks[k]); m != was) { was = m; f = &fontOf(p.kind, m); }
            if (a == '\n') return uint32_t(k + 1);
            const uint32_t c = a < 0x80 ? (k++, a) : next(s, k);
            x += advance(c, *f, x);
            if (c == ' ') { space = uint32_t(k); continue; }
            if (x > most) return space > i ? space : uint32_t(here > i ? here : k);
        }
        return uint32_t(s.size() + 1);
    }
    void setOne(int n) {
        const D::Para& p = para(n);
        auto& l = set[size_t(n)];
        l.assign(1, 0);
        for (uint32_t i = wrap(p, 0); i <= p.text.size(); i = wrap(p, i)) { if (i == p.text.size() && p.text.back() != '\n') break; l.push_back(i); }
    }
    void setAll() { set.resize(doc.paras.size()); for (int n = 0; n < paras(); n++) { if (!(n & 31)) poll(); setOne(n); } forget(); }
    void forget() { for (auto& d : drawn) d = Drawn(); }

    // After p has changed from i up to end, and what's beyond has moved by delta. Most of a long paragraph needn't be looked at.
    void setAgain(int n, uint32_t i, uint32_t end, int delta) {
        auto& l = set[size_t(n)];
        const D::Para& p = para(n);
        if (l.size() < 6) { setOne(n); return; }
        const int line = std::max(0, lineAt(n, i) - 2);
        std::vector<uint32_t> made;
        size_t old = size_t(line) + 1;
        for (uint32_t k = l[size_t(line)];;) {
            k = wrap(p, k);
            if (k > p.text.size() || (k == p.text.size() && p.text.back() != '\n')) { old = l.size(); break; }
            while (old < l.size() && int64_t(l[old]) + delta < int64_t(k)) old++;
            if (k >= end && old < l.size() && int64_t(l[old]) + delta == int64_t(k)) break;
            made.push_back(k);
        }
        if (delta) for (size_t k = old; k < l.size(); k++) l[k] = uint32_t(int64_t(l[k]) + delta);
        l.erase(l.begin() + line + 1, l.begin() + long(old));
        l.insert(l.begin() + line + 1, made.begin(), made.end());
    }

    int lineAt(int p, uint32_t i) const { auto& l = set[size_t(p)]; return int(std::upper_bound(l.begin(), l.end(), i) - l.begin()) - 1; }
    int lines(int p) const { return int(set[size_t(p)].size()); }
    uint32_t startOf(int p, int l) const { return set[size_t(p)][size_t(l)]; }
    uint32_t endOf(int p, int l) const {             // of what can be seen
        if (l + 1 >= lines(p)) return uint32_t(para(p).text.size());
        const uint32_t e = startOf(p, l + 1);
        return para(p).text[e - 1] == '\n' ? e - 1 : e;
    }
    uint32_t lastOn(int p, int l) const { uint32_t e = endOf(p, l); if (l + 1 < lines(p) && e == startOf(p, l + 1)) e = uint32_t(before(para(p).text, e)); return e; }

    // Goes along a line. f has each character, where it is and how wide, and says whether to go on.
    template <class F> void along(int n, int l, F f) const {
        const D::Para& p = para(n);
        const uint32_t s = startOf(n, l), e = endOf(n, l);
        int x = LEFT_EDGE + indentOf(p), spaces = 0, seen = 0, spare = 0;
        uint32_t tail = e;                           // spaces at the end hang over the edge, or aren't there for the middle and the right
        if (p.align) {
            int wide = 0, upTo = 0, was = -1;
            const Font* font = nullptr;
            bool tabs = false;
            for (size_t k = s; k < e;) {
                if (const int m = uint8_t(p.marks[k]); m != was) { was = m; font = &fontOf(p.kind, m); }
                const uint32_t c = next(p.text, k);
                wide += advance(c, *font, wide);
                if (c == ' ') spaces++; else { upTo = wide; tail = uint32_t(k); }
                tabs |= c == '\t';
            }
            for (uint32_t k = e; k > tail && k > s; k--) spaces--;
            const int room = std::max(0, RIGHT_EDGE - x - upTo);
            if (p.align == D::CENTRE) x += room / 2; else if (p.align == D::RIGHT) x += room;
            else if (l + 1 < lines(n) && e == startOf(n, l + 1) && !tabs) spare = room;
            if (p.align != D::BOTH) spaces = 0;
        }
        const Font* font = nullptr;
        int was = -1;
        const int left = x;
        for (size_t k = s; k < e;) {
            const uint32_t here = uint32_t(k);
            if (const int m = uint8_t(p.marks[k]); m != was) { was = m; font = &fontOf(p.kind, m); }
            const uint32_t c = next(p.text, k);
            int w = advance(c, *font, x - left);
            if (spare && spaces > 0 && c == ' ' && here < tail) { w += (seen + 1) * spare / spaces - seen * spare / spaces; seen++; }
            if (!f(c, here, uint32_t(k), x, w)) return;
            x += w;
        }
        f(0, e, e, x, 0);
    }
    int xOf(int n, int l, uint32_t i) const { int r = 0; along(n, l, [&](uint32_t, uint32_t k, uint32_t, int x, int) { r = x; return k < i; }); return r; }
    uint32_t nearest(int n, int l, int want) const {
        uint32_t r = startOf(n, l);
        const uint32_t e = lastOn(n, l);
        along(n, l, [&](uint32_t c, uint32_t k, uint32_t after, int x, int w) { r = std::min(k, e); if (!c || k >= e) return false; if (x + w / 2 >= want) return false; r = std::min(after, e); return true; });
        return r;
    }

    // ------------------------------------------------ what was there before each change

    struct Step { int p, now; std::vector<D::Para> was; Pos at, from; bool typing; size_t size; };
    std::vector<Step> past, future;
    size_t pastSize = 0;
    bool together = false;                           // whether more typing is part of the last step

    // n paragraphs from p are about to change.
    void begin(int p, int n, bool typing = false) {
        future.clear();
        if (typing && together && !past.empty() && past.back().typing && past.back().p == p && past.back().now == 1 && n == 1) return;
        Step s{p, n, {doc.paras.begin() + p, doc.paras.begin() + p + n}, at, from, typing, 64};
        for (auto& x : s.was) s.size += x.text.size() * 2 + sizeof x;
        pastSize += s.size;
        past.push_back(std::move(s));
        while (past.size() > 1 && (pastSize > UNDO_MOST || past.size() > 200)) { pastSize -= past.front().size; past.erase(past.begin()); }
        together = typing;
    }
    void ended(int n) { if (!past.empty()) past.back().now = n; touched(); }         // there are n of them now
    void touched() { changed = true; since = 0; counted = false; if (!says.empty()) says.clear(); }

    void turn(std::vector<Step>& a, std::vector<Step>& b) {
        if (a.empty()) return;
        Step s = std::move(a.back());
        a.pop_back();
        Step back{s.p, int(s.was.size()), {doc.paras.begin() + s.p, doc.paras.begin() + s.p + s.now}, at, from, false, 64};
        for (auto& x : back.was) back.size += x.text.size() * 2 + sizeof x;
        swapParas(s.p, s.now, std::move(s.was));
        at = s.at; from = s.from;
        b.push_back(std::move(back));
        pastSize = 0;
        for (auto& x : past) pastSize += x.size;
        together = false; marks = goal = -1;
        touched();
    }
    void swapParas(int p, int n, std::vector<D::Para> with) {
        const int m = int(with.size());
        const int same = std::min(n, m);
        for (int i = 0; i < same; i++) para(p + i) = std::move(with[size_t(i)]);
        if (m > n) {
            doc.paras.insert(doc.paras.begin() + p + same, std::make_move_iterator(with.begin() + same), std::make_move_iterator(with.end()));
            set.insert(set.begin() + p + same, size_t(m - n), {});
        } else { doc.paras.erase(doc.paras.begin() + p + same, doc.paras.begin() + p + n); set.erase(set.begin() + p + same, set.begin() + p + n); }
        for (int i = 0; i < m; i++) setOne(p + i);
    }

    // ------------------------------------------------ changing it

    Pos low() const { return std::min(at, from); }
    Pos high() const { return std::max(at, from); }
    bool chosen() const { return at != from; }
    void go(Pos p, bool keep = false) { at = p; if (!keep) from = p; marks = -1; together = false; }

    int marksHere() const {
        if (marks >= 0) return marks;
        const Pos a = low();
        const D::Para& p = para(a.p);
        if (p.text.empty()) return 0;
        return uint8_t(p.marks[chosen() && a.i < p.text.size() ? a.i : a.i ? a.i - 1 : 0]);
    }

    // Everything from a to b goes, which begin has to have been told about.
    void cut(Pos a, Pos b) {
        D::Para& p = para(a.p);
        if (a.p == b.p) {
            p.text.erase(a.i, b.i - a.i); p.marks.erase(a.i, b.i - a.i);
            setAgain(a.p, a.i, a.i, -int(b.i - a.i));
        } else {
            const D::Para& q = para(b.p);
            p.text.erase(a.i); p.marks.erase(a.i);
            p.text.append(q.text, b.i); p.marks.append(q.marks, b.i);
            doc.paras.erase(doc.paras.begin() + a.p + 1, doc.paras.begin() + b.p + 1);
            set.erase(set.begin() + a.p + 1, set.begin() + b.p + 1);
            setOne(a.p);
        }
        at = from = a;
    }
    void remove(Pos a, Pos b) {
        if (a == b || !allowed()) return;
        begin(a.p, b.p - a.p + 1, a.p == b.p && b.i - a.i < 5);
        cut(a, b);
        ended(1);
    }

    // Words with no new paragraph in them, where the cursor is.
    void put(std::string_view s, int m) {
        D::Para& p = para(at.p);
        p.text.insert(at.i, s); p.marks.insert(at.i, s.size(), char(m));
        const uint32_t was = at.i;
        at.i += uint32_t(s.size());
        from = at;
        setAgain(at.p, was, at.i, int(s.size()));
    }
    bool roomFor(size_t n) { full = doc.size() + n > D::MOST; if (full) status(); return !full; }

    void type(uint32_t c) {
        // (Only counted now and then, as it takes a moment in something long.)
        if (!(typed++ & 63) || full) { if (!roomFor(300)) return; }
        if (!allowed()) return;
        const int m = marksHere();
        const Pos a = low(), b = high();
        begin(a.p, b.p - a.p + 1, a == b);
        if (a != b) cut(a, b);
        D::Para& p = para(at.p);
        // "* " or "1. " at the start of a line begins a list.
        if (c == ' ' && !p.list && !p.kind && at.i <= 2 && at.i == p.text.size() && (p.text == "*" || p.text == "-" || p.text == "1.")) {
            ended(1);
            together = false;
            begin(at.p, 1);
            p.list = p.text == "1." ? D::NUMBER : D::BULLET;
            p.text.clear(); p.marks.clear();
            at.i = 0; from = at;
            setOne(at.p);
            ended(1);
            return;
        }
        put(utf8(c), m);
        ended(1);
        marks = m;
        goal = -1;
    }
    uint32_t typed = 0;

    void enter(bool soft) {
        if (!roomFor(1) || !allowed()) return;
        const Pos a = low(), b = high();
        begin(a.p, b.p - a.p + 1);
        const int m = marksHere();
        if (a != b) cut(a, b);
        D::Para& p = para(at.p);
        if (soft) { put("\n", m); ended(1); marks = m; return; }
        if (p.list && p.text.empty()) { if (p.level) p.level--; else p.list = D::NONE; setOne(at.p); ended(1); return; }        // that's the end of the list
        D::Para q = p;
        q.text.erase(0, at.i); q.marks.erase(0, at.i);
        q.page = false;
        if (q.text.empty() && q.kind) { q.kind = D::BODY; q.align = D::LEFT; }
        if (!at.i && !p.text.empty() && p.kind) p.kind = D::BODY;       // a line above a heading isn't one
        p.text.erase(at.i); p.marks.erase(at.i);
        doc.paras.insert(doc.paras.begin() + at.p + 1, std::move(q));
        set.insert(set.begin() + at.p + 1, std::vector<uint32_t>());
        setOne(at.p); setOne(at.p + 1);
        at = from = {at.p + 1, 0};
        ended(2);
        marks = para(at.p).kind ? -1 : m & 15;
        if (!para(at.p).text.empty()) marks = -1;
    }

    // What was copied here is kept with its looks, for as long as it's still what's been copied last.
    static std::vector<D::Para> kept;
    static std::string keptAs;
    void copy() {
        const Pos a = low(), b = high();
        kept.clear(); keptAs.clear();
        for (int p = a.p; p <= b.p; p++) {
            D::Para q = para(p);
            const uint32_t s = p == a.p ? a.i : 0, e = p == b.p ? b.i : uint32_t(q.text.size());
            q.text = q.text.substr(s, e - s); q.marks = q.marks.substr(s, e - s);
            if (p > a.p) keptAs += '\n';
            keptAs += q.text;
            kept.push_back(std::move(q));
        }
        clip = keptAs;
    }
    void paste() {
        if (clip.empty() || !roomFor(clip.size()) || !allowed()) return;
        std::vector<D::Para> with;
        if (clip == keptAs && !kept.empty()) with = kept;
        else {
            const std::string s = D::tidy(clip);
            const int m = marksHere();
            for (size_t i = 0; i <= s.size();) {
                const size_t e = std::min(s.find('\n', i), s.size());
                D::Para q;
                for (size_t k = i; k < e; k++) if (uint8_t(s[k]) >= 32 || s[k] == '\t') q.text += s[k];
                q.marks.assign(q.text.size(), char(m));
                if (!with.empty() && !para(low().p).kind) { q.list = para(low().p).list; q.level = para(low().p).level; }
                with.push_back(std::move(q));
                i = e + 1;
            }
        }
        const Pos a = low(), b = high();
        begin(a.p, b.p - a.p + 1);
        if (a != b) cut(a, b);
        D::Para& p = para(at.p);
        const int n = int(with.size());
        if (n == 1) { p.text.insert(at.i, with[0].text); p.marks.insert(at.i, with[0].marks); at.i += uint32_t(with[0].text.size()); setOne(at.p); }
        else {
            const std::string t = p.text.substr(at.i), k = p.marks.substr(at.i);
            p.text.erase(at.i); p.marks.erase(at.i);
            if (p.text.empty()) { const bool page = p.page; p = with[0]; p.page |= page; } else { p.text += with[0].text; p.marks += with[0].marks; }
            const uint32_t end = uint32_t(with.back().text.size());
            with.back().text += t; with.back().marks += k;
            doc.paras.insert(doc.paras.begin() + at.p + 1, std::make_move_iterator(with.begin() + 1), std::make_move_iterator(with.end()));
            set.insert(set.begin() + at.p + 1, size_t(n - 1), {});
            for (int i = 0; i < n; i++) setOne(at.p + i);
            at = {at.p + n - 1, end};
        }
        from = at;
        marks = -1;
        ended(n);
    }

    void mark(int bit) {
        if (!chosen()) { marks = marksHere() ^ bit; return; }
        if (!allowed()) return;
        const Pos a = low(), b = high();
        bool all = true;                             // if all of it has it already, it goes
        auto each = [&](auto f) { for (int p = a.p; p <= b.p; p++) { D::Para& q = para(p); const uint32_t e = p == b.p ? b.i : uint32_t(q.text.size()); for (uint32_t i = p == a.p ? a.i : 0; i < e; i++) f(q.marks[i]); } };
        each([&](char& m) { all &= (m & bit) != 0; });
        begin(a.p, b.p - a.p + 1);
        each([&](char& m) { m = char(all ? m & ~bit : m | bit); });
        for (int p = a.p; p <= b.p; p++) setOne(p);
        ended(b.p - a.p + 1);
        marks = -1;
    }
    template <class F> void shape(F f) {             // the paragraphs that are chosen, or the one with the cursor
        if (!allowed()) return;
        const int a = low().p, b = high().p;
        begin(a, b - a + 1);
        for (int p = a; p <= b; p++) { f(para(p)); setOne(p); }
        ended(b - a + 1);
    }
    void kind(int k) { shape([&](D::Para& p) { p.kind = uint8_t(k); if (k) p.list = D::NONE; }); }
    void list(int l) { const bool off = para(low().p).list == l; shape([&](D::Para& p) { p.list = uint8_t(off ? 0 : l); if (off) p.level = 0; else p.kind = D::BODY; }); }
    void align(int a) { shape([&](D::Para& p) { p.align = uint8_t(a); }); }

    // ------------------------------------------------ getting about

    static bool letter(char c) { return uint8_t(c) >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '\''; }
    Pos left(Pos p) const { if (p.i) return {p.p, uint32_t(before(para(p.p).text, p.i))}; return p.p ? Pos{p.p - 1, uint32_t(para(p.p - 1).text.size())} : p; }
    Pos right(Pos p) const { size_t i = p.i; if (i < para(p.p).text.size()) { next(para(p.p).text, i); return {p.p, uint32_t(i)}; } return p.p + 1 < paras() ? Pos{p.p + 1, 0} : p; }
    Pos wordLeft(Pos p) const { if (!p.i) return left(p); const std::string& t = para(p.p).text; while (p.i && !letter(t[p.i - 1])) p.i--; while (p.i && letter(t[p.i - 1])) p.i--; return p; }
    Pos wordRight(Pos p) const { const std::string& t = para(p.p).text; if (p.i == t.size()) return right(p); while (p.i < t.size() && letter(t[p.i])) p.i++; while (p.i < t.size() && !letter(t[p.i])) p.i++; return p; }
    Pos lineUp(Pos p, int by) const {                // by lines, up or down
        int n = p.p, l = lineAt(p.p, p.i);
        for (; by < 0; by++) { if (l) l--; else if (n) l = lines(--n) - 1; else return {0, 0}; }
        for (; by > 0; by--) { if (l + 1 < lines(n)) l++; else if (n + 1 < paras()) { n++; l = 0; } else return {n, uint32_t(para(n).text.size())}; }
        return {n, nearest(n, l, goal)};
    }
    int shownLines() const { int n = 0; for (auto& d : drawn) n += d.y > 0; return std::max(2, n); }

    static char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
    void find(bool again) {
        if (!again || sought.empty()) {
            Field f;
            f.set(chosen() && low().p == high().p ? para(at.p).text.substr(low().i, high().i - low().i) : sought);
            for (;;) {
                fill(0, FOOT - 9, W, H - FOOT + 9, 0); fill(0, FOOT - 9, W, 1, 3);
                ui::text(10, FOOT - 5, "Find", BOLD);
                f.draw(60, FOOT - 7, W - 70, true);
                Event e = wait();
                if (e.kind == Event::PEN) { draw(); return; }
                if (e.kind != Event::KEY) continue;
                if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
                if (e.key == ESC || isGo(e.key)) { draw(); return; }
                if (e.key == ENTER) break;
                if (e.key) f.key(e);
            }
            sought = f.text;
            draw();
        }
        if (sought.empty()) return;
        const Pos start = high();
        for (int k = 0; k <= paras(); k++) {         // round to the start, and back to where it was
            const int n = (start.p + k) % paras();
            const std::string& t = para(n).text;
            auto i = std::search(t.begin() + (k ? 0 : long(start.i)), t.end(), sought.begin(), sought.end(), [](char a, char b) { return lower(a) == lower(b); });
            if (i == t.end()) continue;
            from = {n, uint32_t(i - t.begin())}; at = {n, from.i + uint32_t(sought.size())};
            marks = -1; together = false;
            show();
            return;
        }
        says = "\u201C" + sought + "\u201D isn't in it";
        status();
    }

    static constexpr int UNDO = 0x120000, REDO = UNDO + 1, FIND = UNDO + 2, AGAIN = UNDO + 3, SAVE_AS = UNDO + 4, STYLES = UNDO + 5, LISTS = UNDO + 6, PAGE = UNDO + 7, CLOSE = UNDO + 8,
                         KIND = UNDO + 16, MARK = UNDO + 32, LIST = UNDO + 48, SIDE = UNDO + 56;

    void key(Event e) {
        if (e.key == DO_MENU) {
            static const Item I[] = {{"Undo", UNDO}, {"Looks: bold, headings\u2026", STYLES}, {"Lists, sides and pages\u2026", LISTS}, {"Find", FIND}, {"Save as\u2026", SAVE_AS}, {"Bigger on the screen", DO_BIGGER}, {"Smaller on the screen", DO_SMALLER}, {"Close it", CLOSE}, {"Home", GO_HOME}};
            e = menu(I, 9);
        }
        if (e.key == STYLES) {
            static const Item I[] = {{"Bold", MARK + D::BOLD}, {"Italic", MARK + D::SLOPE}, {"Underlined", MARK + D::UNDER}, {"Struck out", MARK + D::STRUCK}, {"Title", KIND + D::TITLE}, {"Heading 1", KIND + 1}, {"Heading 2", KIND + 2}, {"Heading 3", KIND + 3}, {"Ordinary", KIND}};
            e = menu(I, 9);
        }
        if (e.key == LISTS) {
            static const Item I[] = {{"Bullets", LIST + D::BULLET}, {"Numbers", LIST + D::NUMBER}, {"Left", SIDE}, {"Centre", SIDE + D::CENTRE}, {"Right", SIDE + D::RIGHT}, {"Straight on both sides", SIDE + D::BOTH}, {"Start a new page here", PAGE}};
            e = menu(I, 7);
        }
        if (e.key == DO_CLIP) e = clipMenu();
        if (!e.key) return;
        full = false;
        if (!says.empty() && e.key < UP) { says.clear(); }
        if (isGo(e.key)) { if (e.key == GO_WORDS) return; then = e.key; done = true; return; }
        if (e.key == DO_BIGGER || e.key == DO_SMALLER) {
            const int n = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3);
            if (n == settings.size) return;
            settings.size = uint8_t(n); settingsChanged = true;
            const uint32_t i = startOf(first.p, int(first.i));
            setAll();
            first.i = uint32_t(lineAt(first.p, i));
            draw();
            return;
        }
        if (e.key >= KIND && e.key < KIND + 8) { kind(e.key - KIND); show(); return; }
        if (e.key >= MARK && e.key < MARK + 16) { mark(e.key - MARK); show(); return; }
        if (e.key >= LIST && e.key < LIST + 4) { list(e.key - LIST); show(); return; }
        if (e.key >= SIDE && e.key < SIDE + 4) { align(e.key - SIDE); show(); return; }
        if (e.ctrl) switch (e.key | 32) {
            case 'b': mark(D::BOLD); show(); return;
            case 'i': mark(D::SLOPE); show(); return;
            case 'u': mark(D::UNDER); show(); return;
            case 'l': align(D::LEFT); show(); return;
            case 'e': align(D::CENTRE); show(); return;
            case 'r': align(D::RIGHT); show(); return;
            case 'j': align(D::BOTH); show(); return;
            case '0': case '1': case '2': case '3': kind((e.key | 32) - '0'); show(); return;
            case '4': kind(D::TITLE); show(); return;
            case '.': list(D::BULLET); show(); return;
            case ',': list(D::NUMBER); show(); return;
            case 'z': e.key = UNDO; break;
            case 'y': e.key = REDO; break;
            case 'f': e.key = FIND; break;
            case 'g': e.key = AGAIN; break;
            case 's': save(); return;
            case 'w': case 'q': done = true; return;
            case 'a': from = {0, 0}; at = {paras() - 1, uint32_t(doc.paras.back().text.size())}; marks = -1; together = false; show(false); return;
            case 'c': case 'x': if (chosen()) { copy(); if ((e.key | 32) == 'x') remove(low(), high()); } show(); return;
            case 'v': paste(); show(); return;
        }
        const bool up = e.key == UP || e.key == PAGEUP, vertical = up || e.key == DOWN || e.key == PAGEDOWN;
        if (vertical && goal < 0) goal = xOf(at.p, lineAt(at.p, at.i), at.i);
        const Pos a = low(), b = high();
        switch (e.key) {
            case UNDO: turn(past, future); break;
            case REDO: turn(future, past); break;
            case FIND: find(false); return;
            case AGAIN: find(true); return;
            case SAVE_AS: saveAs(); return;
            case PAGE: shape([](D::Para& p) { p.page = !p.page; }); forget(); break;
            case CLOSE: case ESC: done = true; return;
            case UP: case DOWN: go(lineUp(at, up ? -1 : 1), e.shift); break;
            case PAGEUP: case PAGEDOWN: { const int n = shownLines() - 1; go(lineUp(at, up ? -n : n), e.shift); break; }
            case LEFT: go(a != b && !e.shift ? a : e.ctrl ? wordLeft(at) : left(at), e.shift); break;
            case RIGHT: go(a != b && !e.shift ? b : e.ctrl ? wordRight(at) : right(at), e.shift); break;
            case HOME: go(e.ctrl ? Pos{0, 0} : Pos{at.p, startOf(at.p, lineAt(at.p, at.i))}, e.shift); break;
            case END: go(e.ctrl ? Pos{paras() - 1, uint32_t(doc.paras.back().text.size())} : Pos{at.p, lastOn(at.p, lineAt(at.p, at.i))}, e.shift); break;
            case BACK:
                if (a != b) remove(a, b);
                else if (!at.i && (para(at.p).list || para(at.p).page || (para(at.p).kind && para(at.p).text.empty()))) shape([](D::Para& p) { if (p.list) { if (p.level) p.level--; else p.list = 0; } else if (p.page) p.page = false; else p.kind = 0; });
                else { const int m = marksHere(); remove(e.ctrl ? wordLeft(at) : left(at), at); if (para(at.p).text.empty()) marks = m; }
                break;
            case FORWARD: if (a != b) remove(a, b); else remove(at, e.ctrl ? wordRight(at) : right(at)); break;
            case ENTER: enter(e.shift); break;
            case TAB:
                if (para(a.p).list && (a.p != b.p || !at.i)) shape([&](D::Para& p) { if (p.list) p.level = uint8_t(std::clamp(p.level + (e.shift ? -1 : 1), 0, 3)); });
                else type('\t');
                break;
            default: if (!e.ctrl && e.key >= ' ' && e.key < UP) type(uint32_t(e.key)); else return;
        }
        if (!vertical) goal = -1;
        show();
    }

    void pen(const Event& e) {
        if (e.kind == Event::UP) return;
        if (e.y < TOP - 1 && e.kind == Event::PEN) {
            for (int i = 0; i < TOOLS; i++) if (e.x >= TOOL[i].x - 2 && e.x < TOOL[i].x + TOOL[i].w + 2) {
                Event k{Event::KEY};
                static const int DOES[TOOLS] = {MARK + D::BOLD, MARK + D::SLOPE, MARK + D::UNDER, 0, LIST + D::BULLET, LIST + D::NUMBER, 0};
                k.key = DOES[i];
                if (i == 3) { const int now = para(low().p).kind; k.key = KIND + (now == D::BODY ? 1 : now == D::HEAD3 ? int(D::TITLE) : now == D::TITLE ? int(D::BODY) : now + 1); }
                if (i == 6) k.key = SIDE + (para(low().p).align + 1) % 4;
                key(k);
                return;
            }
            return;
        }
        if (e.y >= FOOT && e.kind == Event::PEN) { if (e.x < 60) done = true; return; }
        // Which line that's on.
        Pos l = first;
        int y = VIEW;
        if (e.y < VIEW && e.kind == Event::MOVE) { if (l.i) l.i--; else if (l.p) { l.p--; l.i = uint32_t(lines(l.p) - 1); } }
        else for (;;) {
            const bool last = int(l.i) + 1 >= lines(l.p);
            y += lineOf(para(l.p)) + (last ? gapOf(para(l.p)) : 0);
            if (e.y < y) break;
            if (!last) l.i++; else if (l.p + 1 < paras()) { l.p++; l.i = 0; } else { l = {-1, 0}; break; }
        }
        goal = -1;
        go(l.p < 0 ? Pos{paras() - 1, uint32_t(doc.paras.back().text.size())} : Pos{l.p, nearest(l.p, int(l.i), e.x)}, e.kind == Event::MOVE);
        show();
    }

    void tick() {
        if (changed) {
            // It waits for a pause, and a longer one if it's going to take longer.
            if (++since >= (doc.paras.size() > 400 ? 12 : 5)) save();
        }
        if (!counted && since >= 1) {
            count = 0; counted = true;
            for (auto& p : doc.paras) { bool in = false; for (char c : p.text) { const bool l = uint8_t(c) > ' '; count += l && !in; in = l; } }
            status();
        } else if (!counted) since++;
        header();
    }

    // ------------------------------------------------ drawing

    static constexpr int TOOLS = 7;
    struct Tool { int x, w; };
    static constexpr Tool TOOL[TOOLS] = {{336, 22}, {360, 22}, {384, 22}, {412, 84}, {502, 22}, {526, 22}, {550, 22}};

    void draw() { head.clear(); foot.clear(); tools = -1; fill(0, 0, W, H, 0); fill(0, FOOT, W, 1, 2); forget(); show(); }

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        const D::Para& p = para(low().p);
        const int state = marksHere() | p.kind << 4 | p.list << 8 | p.align << 12;
        const std::string h = (file.name.empty() ? "New document" : file.name.substr(0, file.name.rfind('.'))) + '\n' + c;
        if (h == head && state == tools) return;
        const bool all = h != head;
        head = h; tools = state;
        if (all) {
            fill(0, 0, W, TOP - 1, 3);
            white(10, 0, fitted(h.substr(0, h.size() - 6), TOOL[0].x - 24, ::BOLD), ::BOLD);
            white(W - 14 - width(c), 0, c, TEXT);
        }
        static const char* const KINDS[] = {"Ordinary", "Heading 1", "Heading 2", "Heading 3", "Title"};
        for (int i = 0; i < TOOLS; i++) {
            const int x = TOOL[i].x, w = TOOL[i].w;
            const bool on = i == 0 ? state & D::BOLD : i == 1 ? state & D::SLOPE : i == 2 ? state & D::UNDER : i == 3 ? p.kind : i == 4 ? p.list == D::BULLET : i == 5 ? p.list == D::NUMBER : p.align;
            fill(x, 1, w, TOP - 3, 0);
            if (i == 0) ui::text(x + 6, 0, "B", ::BOLD);
            else if (i == 1) ui::text(x + 8, 0, "I", SLOPE17);
            else if (i == 2) { ui::text(x + 6, -1, "U"); fill(x + 6, 18, 11, 1, 3); }
            else if (i == 3) ui::text(x + (w - width(KINDS[p.kind], SMALL)) / 2, 2, KINDS[p.kind], SMALL);
            else if (i == 4) for (int k = 0; k < 3; k++) { fill(x + 4, 5 + k * 5, 2, 2, 3); fill(x + 9, 5 + k * 5, 9, 2, 3); }
            else if (i == 5) { ui::text(x + 2, 1, "1.", SMALL); for (int k = 0; k < 3; k++) fill(x + 13, 5 + k * 5, 6, 2, 3); }
            else for (int k = 0; k < 4; k++) { const int l = k % 2 && p.align != D::BOTH ? 9 : 14; fill(x + 4 + (p.align == D::CENTRE ? (14 - l) / 2 : p.align == D::RIGHT ? 14 - l : 0), 4 + k * 4, l, 2, 3); }
            if (!on) invert(x, 1, w, TOP - 3);
            if (!on) frame(x, 1, w, TOP - 3, 2);
        }
    }
    static void white(int x, int y, std::string_view s, const Font& f) { const int w = width(s, f); fill(x, y, w + 2, TOP - 1, 0); ui::text(x, y, s, f); invert(x, y, w + 2, TOP - 1); }

    void status() {
        std::string l = failed ? "Can't save: the card may be full, locked or out of its slot" : full ? "It's as long as it can be here" : !says.empty() ? says : "";
        std::string r = (count == 1 ? "1 word" : std::to_string(count) + " words") + "    " + (changed ? "Not saved yet" : file.name.empty() ? "" : "Saved");
        const std::string both = l + '\n' + r;
        if (both == foot) return;
        foot = both;
        fill(0, FOOT + 1, W, H - FOOT - 1, 0);
        ui::text(10, FOOT + 1, "Close", SMALL);
        ui::text(66, FOOT + 1, l.empty() ? "Menu has headings, lists and so on" : fitted(l, 400, SMALL), SMALL, l.empty() ? 2 : 3);
        ui::text(W - 14 - width(r, SMALL), FOOT + 1, r, SMALL, 2);
    }

    // What a number in a list says.
    std::string numberOf(int n) const {
        const D::Para& p = para(n);
        int k = 1;
        for (int i = n - 1; i >= 0; i--) {
            const D::Para& q = para(i);
            if (!q.list || q.level < p.level || (q.level == p.level && q.list != p.list)) break;
            if (q.level == p.level) k++;
        }
        return std::to_string(k) + ".";
    }

    void line(int n, int l, int y) {
        const D::Para& p = para(n);
        const int z = sizeOf(p.kind), top = y + UP_BY[z];
        if (!l && p.page) for (int x = LEFT_EDGE; x < RIGHT_EDGE; x += 6) fill(x, y, 3, 1, 2);
        if (!l && p.list) {
            const int x = LEFT_EDGE + indentOf(p);
            if (p.list == D::BULLET) { const int r = 2 + z / 2, cy = y + LINE[z] / 2 + 1; if (p.level % 2) fill(x - 14, cy, 6, 1 + z / 2, 3); else fill(x - 12 - r / 2, cy - r / 2 - 1, r + 2, r + 2, 3); }
            else { const std::string s = numberOf(n); ui::text(std::max(0, x - 5 - width(s, fontOf(0, 0))), top, s, fontOf(0, 0)); }
        }
        // As many at a time as there can be: until the look changes, or there's a gap that isn't a letter's own.
        uint32_t s = 0; int sx = 0, was = -1, wantX = 0;
        auto out = [&](uint32_t e, int x) {
            if (was < 0 || e <= s) return;
            const Font& f = fontOf(p.kind, was);
            x = std::max(sx, std::min(x, W - 10));
            ui::text(sx, top, std::string_view(p.text).substr(s, e - s), f);
            if (was & D::UNDER) fill(sx, std::min(y + LINE[z] - 1, top + f.up + 2), x - sx, 1 + z / 3, 3);
            if (was & D::STRUCK) fill(sx, top + f.up - f.up / 3 + 1, x - sx, 1 + z / 3, 3);
        };
        along(n, l, [&](uint32_t c, uint32_t k, uint32_t, int x, int w) {
            const int m = c ? uint8_t(p.marks[k]) : -1;
            if (m != was || x != wantX || c == '\t' || !c) {
                out(k, wantX);
                s = k; sx = x; was = m;
                if (c == '\t') { if (m & (D::UNDER | D::STRUCK)) { const Font& f = fontOf(p.kind, m); if (m & D::UNDER) fill(x, std::min(y + LINE[z] - 1, top + f.up + 2), std::max(0, std::min(w, W - 10 - x)), 1 + z / 3, 3); } was = -1; wantX = -1; return true; }
            }
            wantX = x + (c ? glyph(c < 32 ? 0xFFFD : c, fontOf(p.kind, m)).advance : 0);
            return c != 0;
        });
    }

    void show(bool follow = true) {
        // Is the cursor's line on the screen?
        const Pos want{at.p, uint32_t(lineAt(at.p, at.i))};
        if (first.p >= paras()) first = {paras() - 1, 0};
        if (int(first.i) >= lines(first.p)) first.i = uint32_t(lines(first.p) - 1);
        auto tall = [&](Pos q) { return lineOf(para(q.p)) + (int(q.i) + 1 >= lines(q.p) ? gapOf(para(q.p)) : 0); };
        if (follow) {
            if (want < first) first = want;
            else {
                Pos q = want;                        // as far back from there as fits
                int h = lineOf(para(want.p));
                while (q > first) { Pos b = q; if (b.i) b.i--; else { b.p--; b.i = uint32_t(lines(b.p) - 1); } h += tall(b); if (h > TALL) { first = q; break; } q = b; }
            }
        }
        const Pos a = low(), b = high();
        Pos q = first;
        int y = VIEW, k = 0;
        for (; k < MOST_ROWS && q.p < paras(); k++) {
            const D::Para& p = para(q.p);
            const int h = lineOf(p), full = tall(q);
            if (y + h > VIEW + TALL) break;
            const uint32_t s = startOf(q.p, int(q.i)), e = endOf(q.p, int(q.i));
            Drawn d{y, full, -1, 2166136261u};
            auto add = [&](uint32_t v) { d.check = (d.check ^ v) * 16777619u; d.check ^= d.check >> 15; };
            for (uint32_t i = s; i < e; i++) add(uint32_t(uint8_t(p.text[i]) | uint8_t(p.marks[i]) << 8));
            add(uint32_t(p.kind | p.align << 4 | p.list << 8 | p.level << 12 | p.page << 16)); add(q.i ? 1 : 0); add(uint32_t(p.align && int(q.i) + 1 < lines(q.p) && e == startOf(q.p, int(q.i) + 1)));
            if (!q.i && p.list == D::NUMBER) for (char c : numberOf(q.p)) add(uint8_t(c));
            if (q == want) d.cursor = std::min(xOf(q.p, int(q.i), at.i), W - 10);        // (spaces can go over the edge)
            int x0 = -1, x1 = -1;
            const Pos ls{q.p, s}, le{q.p, int(q.i) + 1 < lines(q.p) ? startOf(q.p, int(q.i) + 1) : uint32_t(p.text.size()) + 1};
            if (a < b && a < le && b > ls) {
                x0 = xOf(q.p, int(q.i), a > ls ? a.i : s);
                const bool past = b.p > q.p || b.i > e;
                x1 = std::min(past ? xOf(q.p, int(q.i), e) + 5 : xOf(q.p, int(q.i), b.i), W - 8);
                add(uint32_t(x0 * 1021 + x1 * 7 + 13));
            }
            if (!(d == drawn[k])) {
                drawn[k] = d;
                fill(0, y, W - 6, std::min(full, VIEW + TALL - y), 0);
                above = y; below = std::min(y + full, FOOT);
                line(q.p, int(q.i), y);
                above = 0; below = H;
                if (x1 > x0) invert(x0, y, x1 - x0, h);
                if (d.cursor >= 0) fill(d.cursor - 1, y + 1, 2, h - 2, 3);
            }
            y += full;
            if (int(q.i) + 1 < lines(q.p)) q.i++; else { q.p++; q.i = 0; }
        }
        if (k < MOST_ROWS) { const Drawn end{-2, y}; if (!(drawn[k] == end) && y < FOOT) fill(0, y, W - 6, FOOT - y, 0); drawn[k] = end; }
        for (int i = k + 1; i < MOST_ROWS; i++) drawn[i] = Drawn();
        // How far down it this is, by paragraphs.
        const int bar = std::max(10, 190 * std::max(1, k) / (paras() + k));
        const int state = first > Pos() || q.p < paras() ? (VIEW + (TALL - bar) * first.p / paras()) * 1000 + bar : 0;
        if (state != barAt || head.empty()) {
            barAt = state;
            fill(W - 5, TOP, 5, FOOT - TOP, 0);
            if (state) fill(W - 5, state / 1000, 3, bar, 2);
        }
        header();
        status();
    }
    int barAt = -1;
};
Words* Words::self = nullptr;
std::vector<D::Para> Words::kept;
std::string Words::keptAs;
}

int words(Fat& card) { return Words(card).run(); }
