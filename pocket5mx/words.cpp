// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Words: a small word processor. Its files are Word's or OpenOffice's, or plain text. It's made to keep up with fast typing on a
// slow computer: only the paragraph being typed in is set out again, and only the lines that look different are drawn.
#include "words.h"
#include "document.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "outlines.h"
#include "spell.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
using namespace ui;
using D = Document;
constexpr int TOP = 24, FOOT = 220, LEFT_EDGE = 14, RIGHT_EDGE = W - 18, VIEW = TOP + 2, TALL = FOOT - VIEW - 1;
constexpr int INDENT = 24, MOST_ROWS = 16;
constexpr size_t UNDO_MOST = 500000;
const FileUse USE = {"Words", "WORDS", "New document", {{".docx", "Word"}, {".odt", "OpenOffice"}, {".txt", "Plain text"}}, GO_WORDS};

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
        spell::load(card);
        for (FilePlace place;;) {
            const Chosen c = again ? Chosen::FRESH : chooseFile(card, USE, place, go, note);
            again = false;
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
            set.clear(); refit(); letters::forget();
            if (then) { go = then; break; }
        }
        leaving = nullptr;
        spell::forget();
        return go;
    }

private:
    static Words* self;
    Fat& card;
    Document doc;
    FilePlace file;                                  // its name's empty until it's saved
    struct Line { uint32_t at; uint16_t h, up; bool operator==(const Line&) const = default; };         // where it starts, how tall it is, and how far down its letters stand
    std::vector<std::vector<Line>> set;              // each paragraph's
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
    struct Drawn { int y = -1, h = 0, cursor = -1; uint32_t check = 0; bool operator==(const Drawn&) const = default; } drawn[MOST_ROWS];

    D::Para& para(int p) { return doc.paras[size_t(p)]; }
    const D::Para& para(int p) const { return doc.paras[size_t(p)]; }
    int paras() const { return int(doc.paras.size()); }

    // ------------------------------------------------ files

    bool open(bool fresh, std::string& note) {
        doc = Document(); doc.paras.emplace_back(); refit();
        at = from = first = Pos(); goal = marks = -1; then = 0;
        changed = failed = done = asked = full = counted = false; since = 0; says.clear();
        if (fresh) {
            file.name.clear();
            std::string raw;
            const std::string from = start.empty() ? NORMAL : start;
            start.clear();
            if (from[0] == '*') readyMade(from[1]);
            else if (card.read(TEMPLATES, from, raw) && !doc.read(raw, D::typeOf(from))) doc.lost.clear();
            else { doc = Document(); doc.paras.emplace_back(); }
        }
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
        refit();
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

    // ------------------------------------------------ templates

    static constexpr const char *TEMPLATES = "TEMPLATE", *NORMAL = "Normal.docx";
    bool again = false;                              // a new one next, without asking
    std::string start;                               // and what it starts as: a file's name, or '*' and which of these
    void readyMade(char which) {
        const Now t = now();
        const std::string date = std::to_string(t.day) + " " + MONTHS[t.month] + " " + std::to_string(t.year);
        doc.paras.clear();
        auto put = [&](const std::string& s, int kind = 0, int align = 255, int after = D::UNSET) { D::Para p; p.text = s; p.marks.assign(s.size(), 0); p.kind = uint8_t(kind); p.own.align = uint8_t(align); p.own.after = int16_t(after); doc.paras.push_back(p); };
        if (which == 'L') {
            for (const char* s : {"Your address", "Town", "Postcode"}) put(s, 0, D::RIGHT, 0);
            put(date, 0, D::RIGHT, 480);
            put("Their name", 0, 255, 0); put("Their address", 0, 255, 480);
            put("Dear "); put(""); put("Yours sincerely,", 0, 255, 960); put("Your name");
        } else if (which == 'M') {
            put("Memo", D::TITLE);
            D::Border b; b.side[2] = {1, 8, 4, D::AUTO};
            const uint8_t tabs = doc.addTabs({{1134, D::LEFT, 0}});
            for (const std::string& s : {std::string("To:\t"), std::string("From:\t"), "Date:\t" + date, std::string("About:\t")}) { put(s, 0, 255, 60); doc.paras.back().own.tabs = tabs; const size_t n = s.find(':') + 1; for (size_t i = 0; i < n; i++) doc.paras.back().marks[i] = D::BOLD; }
            doc.paras.back().own.border = doc.addBorder(b); doc.paras.back().own.after = 240;
            put("");
        } else {
            put("The report's title", D::TITLE); put("Your name, " + date, 0, 255, 480);
            put("In short", D::HEAD1); put(""); put("What it's about", D::HEAD1); put(""); put("What was found", D::HEAD1); put(""); put("What to do next", D::HEAD1); put("");
        }
    }
    void templates() {
        std::vector<Fat::Entry> l;
        std::vector<std::string> v{"New letter", "New memo", "New report"}, names;
        bool normal = false;
        if (card.list(TEMPLATES, l)) for (auto& e : l) { if (e.folder || D::typeOf(e.name) == D::OTHER) continue; if (e.name == NORMAL) { normal = true; continue; } names.push_back(e.name); v.push_back("New \u201C" + e.name.substr(0, e.name.rfind('.')) + "\u201D"); }
        const int ours = int(v.size());
        v.push_back("Keep this as a template\u2026");
        v.push_back("Start every new document like this one");
        if (normal) v.push_back("Start new documents plain again");
        if (!names.empty()) v.push_back("Delete a template\u2026");
        const int n = pick("Templates", v);
        if (n < 0) { draw(); return; }
        if (n < ours) { start = n < 3 ? std::string("*") + "LMR"[n] : names[size_t(n - 3)]; again = done = true; return; }
        const int what = n - ours;
        auto keep = [&](const std::string& name) { card.makeFolder(TEMPLATES, now().dos); says = card.write(TEMPLATES, name, doc.write(D::DOCX, now().dos), now().dos) ? "It's kept" : "Can't save: the card may be full, locked or out of its slot"; };
        if (what == 0) {
            std::string name;
            if (askWords("A new template", "What to call it", name)) keep(freshName(card, TEMPLATES, name, ".docx"));
        } else if (what == 1) keep(NORMAL);
        else if (what == 2 && normal) { if (card.remove(TEMPLATES, NORMAL)) says = "New ones are plain again"; }
        else {
            const int k = pick("Delete which", names);
            if (k >= 0 && ask("Delete this template?", fitted("\u201C" + names[size_t(k)] + "\u201D goes for good.", 420), "Delete", "Keep it") == 0) card.remove(TEMPLATES, names[size_t(k)]);
        }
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

    static int zoom() { static const int Z[] = {14, 17, 22, 28}; return Z[std::min<int>(settings.size, 3)]; }       // what 11 points come to in dots
    static int dots(int t) { return (t * zoom() + (t < 0 ? -110 : 110)) / 220; }               // 20ths of a point
    static int gap(int t) { return t * zoom() * 5 / 1980; }       // between paragraphs: closer than on paper, as there isn't much screen
    static int light(int32_t c) { return ((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }
    static int shadeOf(int32_t c) { const int l = light(c); return l >= 235 ? 0 : l >= 150 ? 1 : l >= 70 ? 2 : 3; }

    // What letters with some marks in some style are drawn with.
    struct Face { uint32_t key; const Font* f; int8_t rise; uint8_t shade, back; uint8_t marks; };
    mutable Face faces[64];
    void refit() { for (auto& f : faces) f.key = 0xFFFFFFFF; }     // after the size or the styles have changed
    const Face& face(int kind, int mark) const {
        const uint32_t key = uint32_t(kind << 16 | (mark & 0xFFFF));
        Face& r = faces[(uint32_t(mark) ^ uint32_t(mark) >> 6 ^ uint32_t(kind) * 13) & 63];
        if (r.key == key) return r;
        const D::Ink k = doc.inkIn(kind, uint16_t(mark));
        const int m = doc.marksIn(kind, uint16_t(mark));
        int px = std::max(1, k.size * zoom() + 11) / 22;
        r = {key, nullptr, 0, 3, 0, uint8_t(m)};
        if (m & D::RAISED) { r.rise = int8_t(std::min(60, px * 35 / 100)); px = px * 62 / 100; } else if (m & D::LOWERED) { r.rise = int8_t(-px * 14 / 100); px = px * 62 / 100; }
        r.f = &letters::font(letters::faceOf(doc.fonts[k.font].c_str()), m & 3, px);
        if (k.behind >= 0) r.back = uint8_t(shadeOf(k.behind));
        // (Something can always be made out, whatever the colours are.)
        r.shade = uint8_t(k.colour < 0 || light(k.colour) < 100 ? 3 : light(k.colour) < 235 ? 2 : 0);
        if (r.back == 3) r.shade = 0; else if (r.back == 2 && r.shade) r.shade = 3; else if (!r.shade && !r.back) r.back = 2;
        return r;
    }

    struct Geo { int left, first, right, before, after, line, rule, align, shade; const std::vector<D::Tab>* tabs; const D::Border* border; };
    static constexpr int PAD = 5;                    // inside a border
    Geo geo(const D::Para& p) const {
        const D::Shape s = doc.shapeOf(p);
        Geo g{};
        g.left = LEFT_EDGE + (p.list ? INDENT * (p.level + 1) : std::clamp(dots(s.left), -8, 300));
        g.first = p.list ? g.left : std::clamp(g.left + dots(s.first), 6, g.left + 250);
        g.right = std::max(g.left + 150, RIGHT_EDGE - std::clamp(dots(s.right), 0, 300));
        g.before = gap(s.before); g.after = gap(s.after);
        g.line = s.line; g.rule = s.rule; g.align = s.align & 3;
        g.shade = s.shade >= 0 ? shadeOf(s.shade) : 0;
        g.tabs = &doc.tabs[s.tabs]; g.border = s.border ? &doc.borders[s.border] : nullptr;
        return g;
    }
    static int thick(const D::Side& s) { return !s.line ? 0 : s.line == 2 ? 4 : std::max(1, (s.size * zoom() + 88) / 176); }
    // Whether a paragraph's inside the same border as the one before it.
    bool joined(int n) const { if (n < 1 || n >= paras()) return false; const D::Para &a = para(n - 1), &b = para(n); const int x = doc.shapeOf(a).border; return x && x == doc.shapeOf(b).border && geo(a).left == geo(b).left && geo(a).right == geo(b).right; }
    // What there is above and below a paragraph's own lines.
    int lead(int n, const Geo& g) const { return g.before + (g.border && g.border->side[0].line && !joined(n) ? thick(g.border->side[0]) + PAD : 0); }
    int trail(int n, const Geo& g) const { return std::max(1, g.after) + (g.border && g.border->side[2].line && !joined(n + 1) ? thick(g.border->side[2]) + PAD - 1 : 0); }
    int tall(Pos q) const { const Geo g = geo(para(q.p)); return (q.i ? 0 : lead(q.p, g)) + set[size_t(q.p)][q.i].h + (int(q.i) + 1 >= lines(q.p) ? trail(q.p, g) : 0); }

    static int advance(uint32_t c, const Font& f) { return glyph(c < 32 ? 0xFFFD : c, f).advance; }
    // How far a tab at x goes, with k just after it. leader's what fills it.
    int tab(const D::Para& p, const Geo& g, size_t k, int x, char* leader = nullptr) const {
        const D::Tab* t = nullptr;
        int to = 0;
        for (auto& o : *g.tabs) if (const int at = LEFT_EDGE + dots(o.at); at > x) { t = &o; to = at; break; }
        if (g.first < g.left && x < g.left && (!t || to > g.left)) return g.left - x;             // the edge that the first line hangs over
        if (!t || to > g.right) { const int each = std::max(20, dots(720)); to = LEFT_EDGE + ((x - LEFT_EDGE) / each + 1) * each; return x < LEFT_EDGE ? LEFT_EDGE - x : to - x; }
        if (leader) *leader = t->leader;
        if (t->way != D::LEFT) {                     // what's after it goes before the place, or either side of it
            int w = 0, was = -1;
            const Font* f = nullptr;
            for (size_t n = 0; k < p.text.size() && n < 100 && p.text[k] != '\t' && p.text[k] != '\n' && !(t->way == D::BOTH && p.text[k] == '.'); n++) {
                if (const int m = uint16_t(p.marks[k]); m != was) { was = m; f = face(p.kind, m).f; }
                w += advance(next(p.text, k), *f);
            }
            to -= t->way == D::CENTRE ? w / 2 : w;
        }
        return std::max(4, to - x);
    }

    // Where the line of p that starts at i ends, so where the next one does. Past the end if there isn't one. It says how tall l is, too.
    uint32_t wrap(const D::Para& p, const Geo& g, Line& l) const {
        const std::string_view s = p.text;
        const uint32_t i = l.at;
        const Font* f = face(p.kind, i < s.size() ? uint16_t(p.marks[i]) : 0).f;
        int was = -1, x = i ? g.left : g.first, up = f->up, down = f->line - f->up, upThen = up, downThen = down;
        uint32_t space = 0, end = uint32_t(s.size() + 1);
        for (size_t k = i; k < s.size();) {
            const size_t here = k;
            const uint8_t a = uint8_t(s[k]);
            const int upWas = up, downWas = down;
            if (const int m = uint16_t(p.marks[k]); m != was) { was = m; const Face& n = face(p.kind, m); f = n.f; up = std::max(up, f->up + n.rise); down = std::max(down, f->line - f->up - n.rise); }
            if (a == '\n') { end = uint32_t(k + 1); break; }
            const uint32_t c = a < 0x80 ? (k++, a) : next(s, k);
            x += c == '\t' ? tab(p, g, k, x) : advance(c, *f);
            if (c == ' ') { space = uint32_t(k); upThen = up; downThen = down; continue; }
            if (x > g.right) {
                if (space > i) { end = space; up = upThen; down = downThen; } else if (here > i) { end = uint32_t(here); up = upWas; down = downWas; } else end = uint32_t(k);
                break;
            }
        }
        int h = up + down;
        if (g.rule == 1) h = std::max(6, dots(g.line)); else if (g.rule == 2) h = std::max(h, dots(g.line)); else if (g.line > 264) h = h * g.line / 264;
        h = std::min(h, TALL);
        l.h = uint16_t(h); l.up = uint16_t(std::max(1, up + h - (up + down)));
        return end;
    }
    static bool over(const D::Para& p, uint32_t i) { return i > p.text.size() || (i == p.text.size() && p.text.back() != '\n'); }
    void setOne(int n) {
        const D::Para& p = para(n);
        const Geo g = geo(p);
        auto& l = set[size_t(n)];
        l.clear();
        for (uint32_t i = 0;;) { l.push_back({i, 0, 0}); i = wrap(p, g, l.back()); if (over(p, i)) break; }
    }
    void setAll() { set.resize(doc.paras.size()); for (int n = 0; n < paras(); n++) { if (!(n & 31)) poll(); setOne(n); } forget(); }
    void forget() { for (auto& d : drawn) d = Drawn(); }

    // After p has changed from i up to end, and what's beyond has moved by delta. Most of a long paragraph needn't be looked at.
    void setAgain(int n, uint32_t i, uint32_t end, int delta) {
        auto& l = set[size_t(n)];
        const D::Para& p = para(n);
        if (l.size() < 6) { setOne(n); return; }
        const Geo g = geo(p);
        const int line = std::max(0, lineAt(n, i) - 2);
        std::vector<Line> made{l[size_t(line)]};
        size_t old = size_t(line) + 1;
        for (;;) {
            const uint32_t k = wrap(p, g, made.back());
            if (over(p, k)) { old = l.size(); break; }
            while (old < l.size() && int64_t(l[old].at) + delta < int64_t(k)) old++;
            if (k >= end && old < l.size() && int64_t(l[old].at) + delta == int64_t(k)) break;
            made.push_back({k, 0, 0});
        }
        if (delta) for (size_t k = old; k < l.size(); k++) l[k].at = uint32_t(int64_t(l[k].at) + delta);
        l.erase(l.begin() + line, l.begin() + long(old));
        l.insert(l.begin() + line, made.begin(), made.end());
    }

    int lineAt(int p, uint32_t i) const { auto& l = set[size_t(p)]; return int(std::upper_bound(l.begin(), l.end(), i, [](uint32_t a, const Line& b) { return a < b.at; }) - l.begin()) - 1; }
    int lines(int p) const { return int(set[size_t(p)].size()); }
    uint32_t startOf(int p, int l) const { return set[size_t(p)][size_t(l)].at; }
    uint32_t endOf(int p, int l) const {             // of what can be seen
        if (l + 1 >= lines(p)) return uint32_t(para(p).text.size());
        const uint32_t e = startOf(p, l + 1);
        return para(p).text[e - 1] == '\n' ? e - 1 : e;
    }
    uint32_t lastOn(int p, int l) const { uint32_t e = endOf(p, l); if (l + 1 < lines(p) && e == startOf(p, l + 1)) e = uint32_t(before(para(p).text, e)); return e; }

    // Goes along a line. f has each character, where it is and how wide, and says whether to go on.
    template <class F> void along(int n, int l, F f) const {
        const D::Para& p = para(n);
        const Geo g = geo(p);
        const uint32_t s = startOf(n, l), e = endOf(n, l);
        const int start = l ? g.left : g.first;
        int x = start, spaces = 0, seen = 0, spare = 0;
        uint32_t tail = e;                           // spaces at the end hang over the edge, or aren't there for the middle and the right
        if (g.align) {
            int at = start, upTo = start, was = -1;
            const Font* font = nullptr;
            bool tabs = false;
            for (size_t k = s; k < e;) {
                if (const int m = uint16_t(p.marks[k]); m != was) { was = m; font = face(p.kind, m).f; }
                const uint32_t c = next(p.text, k);
                at += c == '\t' ? tab(p, g, k, at) : advance(c, *font);
                if (c == ' ') spaces++; else { upTo = at; tail = uint32_t(k); }
                tabs |= c == '\t';
            }
            for (uint32_t k = e; k > tail && k > s; k--) spaces--;
            const int room = std::max(0, g.right - upTo);
            if (g.align == D::CENTRE) x += room / 2; else if (g.align == D::RIGHT) x += room;
            else if (l + 1 < lines(n) && e == startOf(n, l + 1) && !tabs) spare = room;
            if (g.align != D::BOTH) spaces = 0;
        }
        const Font* font = nullptr;
        int was = -1;
        const int moved = x - start;
        for (size_t k = s; k < e;) {
            const uint32_t here = uint32_t(k);
            if (const int m = uint16_t(p.marks[k]); m != was) { was = m; font = face(p.kind, m).f; }
            const uint32_t c = next(p.text, k);
            int w = c == '\t' ? tab(p, g, k, x - moved) : advance(c, *font);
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

    struct Step { int p, now; std::vector<D::Para> was; Pos at, from; bool typing; size_t size; std::vector<D::Style> styles = {}; };          // styles: if they're what changed
    std::vector<Step> past, future;
    size_t pastSize = 0;
    bool together = false;                           // whether more typing is part of the last step

    // n paragraphs from p are about to change.
    void begin(int p, int n, bool typing = false) {
        future.clear();
        if (typing && together && !past.empty() && past.back().typing && past.back().p == p && past.back().now == 1 && n == 1) return;
        Step s{p, n, {doc.paras.begin() + p, doc.paras.begin() + p + n}, at, from, typing, 64};
        for (auto& x : s.was) s.size += x.text.size() * 3 + sizeof x;
        keep(std::move(s));
        together = typing;
    }
    void keep(Step s) {
        pastSize += s.size;
        past.push_back(std::move(s));
        while (past.size() > 1 && (pastSize > UNDO_MOST || past.size() > 200)) { pastSize -= past.front().size; past.erase(past.begin()); }
        together = false;
    }
    // The styles are about to change. Then restyled() when they have.
    void beginStyles() { future.clear(); keep({0, 0, {}, at, from, false, 64 + doc.styles.size() * sizeof(D::Style), doc.styles}); }
    void restyled() { doc.settle(); refit(); setAll(); marks = goal = -1; touched(); }
    void ended(int n) { if (!past.empty()) past.back().now = n; touched(); }         // there are n of them now
    void touched() { changed = true; since = 0; counted = false; if (!says.empty()) says.clear(); }

    void turn(std::vector<Step>& a, std::vector<Step>& b) {
        if (a.empty()) return;
        Step s = std::move(a.back());
        a.pop_back();
        Step back{s.p, int(s.was.size()), {doc.paras.begin() + s.p, doc.paras.begin() + s.p + s.now}, at, from, false, 64};
        for (auto& x : back.was) back.size += x.text.size() * 3 + sizeof x;
        if (!s.styles.empty()) { back.styles = doc.styles; back.size += doc.styles.size() * sizeof(D::Style); doc.styles = std::move(s.styles); restyled(); }
        else swapParas(s.p, s.now, std::move(s.was));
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
        return uint16_t(p.marks[chosen() && a.i < p.text.size() ? a.i : a.i ? a.i - 1 : 0]);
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
        p.text.insert(at.i, s); p.marks.insert(at.i, s.size(), char16_t(m));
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
        if (c == ' ' && !p.list && !heads(p.kind) && at.i <= 2 && at.i == p.text.size() && (p.text == "*" || p.text == "-" || p.text == "1.")) {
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
        if (q.text.empty() && heads(q.kind)) { q.kind = D::BODY; q.own = {}; }
        if (!at.i && !p.text.empty() && heads(p.kind)) { p.kind = D::BODY; p.own = {}; }       // a line above a heading isn't one
        p.text.erase(at.i); p.marks.erase(at.i);
        doc.paras.insert(doc.paras.begin() + at.p + 1, std::move(q));
        set.insert(set.begin() + at.p + 1, std::vector<Line>());
        setOne(at.p); setOne(at.p + 1);
        at = from = {at.p + 1, 0};
        ended(2);
        marks = para(at.p).kind != para(at.p - 1).kind ? -1 : m;
        if (!para(at.p).text.empty()) marks = -1;
    }

    // What was copied here is kept with its looks, for as long as it's still what's been copied last.
    static D kept;                                   // with only the styles and so on that go with them
    static std::string keptAs;
    void copy() {
        const Pos a = low(), b = high();
        kept = D(); kept.styles = doc.styles; kept.inks = doc.inks; kept.fonts = doc.fonts; kept.tabs = doc.tabs; kept.borders = doc.borders; keptAs.clear();
        for (int p = a.p; p <= b.p; p++) {
            D::Para q = para(p);
            const uint32_t s = p == a.p ? a.i : 0, e = p == b.p ? b.i : uint32_t(q.text.size());
            q.text = q.text.substr(s, e - s); q.marks = q.marks.substr(s, e - s);
            if (p > a.p) keptAs += '\n';
            keptAs += q.text;
            kept.paras.push_back(std::move(q));
        }
        clip = keptAs;
    }
    void paste() {
        if (clip.empty() || !roomFor(clip.size()) || !allowed()) return;
        std::vector<D::Para> with;
        if (clip == keptAs && !kept.paras.empty()) { with = kept.paras; const size_t had = doc.styles.size(); for (auto& q : with) doc.adopt(kept, q); if (doc.styles.size() != had) refit(); }
        else {
            const std::string s = D::tidy(clip);
            const int m = marksHere();
            for (size_t i = 0; i <= s.size();) {
                const size_t e = std::min(s.find('\n', i), s.size());
                D::Para q;
                for (size_t k = i; k < e; k++) if (uint8_t(s[k]) >= 32 || s[k] == '\t') q.text += s[k];
                q.marks.assign(q.text.size(), char16_t(m));
                if (!with.empty() && !heads(para(low().p).kind)) { q.kind = para(low().p).kind; q.own = para(low().p).own; q.list = para(low().p).list; q.level = para(low().p).level; }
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
            const std::string t = p.text.substr(at.i); const std::u16string k = p.marks.substr(at.i);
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

    bool heads(int kind) const { return kind == D::TITLE || doc.styles[size_t(kind)].outline; }
    template <class F> void letters_(F f) {          // f: what each of the marks that are chosen changes to
        if (!allowed()) return;
        const Pos a = low(), b = high();
        begin(a.p, b.p - a.p + 1);
        for (int p = a.p; p <= b.p; p++) {
            D::Para& q = para(p);
            const uint32_t e = p == b.p ? b.i : uint32_t(q.text.size());
            int was = -1, is = 0;
            for (uint32_t i = p == a.p ? a.i : 0; i < e; i++) { if (const int m = uint16_t(q.marks[i]); m != was) { was = m; is = f(q.kind, m); } q.marks[i] = char16_t(is); }
            setOne(p);
        }
        ended(b.p - a.p + 1);
        marks = -1;
    }
    void mark(int bit) {
        const int other = bit == D::RAISED ? D::LOWERED : bit == D::LOWERED ? D::RAISED : 0;
        const int kind = para(low().p).kind;
        if (!chosen()) { int m = marksHere() ^ bit; if (doc.marksIn(kind, uint16_t(m)) & bit && doc.marksIn(kind, uint16_t(m)) & other) m ^= other; marks = m; return; }
        const Pos a = low(), b = high();
        bool all = true;                             // if all of it has it already, it goes
        for (int p = a.p; p <= b.p; p++) { const D::Para& q = para(p); const uint32_t e = p == b.p ? b.i : uint32_t(q.text.size()); for (uint32_t i = p == a.p ? a.i : 0; i < e; i++) all &= (doc.marksIn(q.kind, uint16_t(q.marks[i])) & bit) != 0; }
        letters_([&](int k, int m) { const int now = doc.marksIn(k, uint16_t(m)); if (((now & bit) != 0) == all) m ^= bit; if (!all && now & other) m ^= other; return m; });
    }
    template <class F> void ink(F f) {               // f changes what an Ink has
        auto change = [&](int, int m) { D::Ink k = doc.inkOf(uint16_t(m)); f(k); return (m & D::MARKS) | doc.addInk(k); };
        if (!chosen()) { marks = change(0, marksHere()); return; }
        letters_(change);
    }
    template <class F> void shape(F f) {             // the paragraphs that are chosen, or the one with the cursor
        if (!allowed()) return;
        const int a = low().p, b = high().p;
        begin(a, b - a + 1);
        for (int p = a; p <= b; p++) { f(para(p)); setOne(p); }
        ended(b - a + 1);
    }
    void kind(int k) { shape([&](D::Para& p) { p.kind = uint8_t(k); p.own = {}; if (heads(k)) { p.list = D::NONE; p.level = 0; } }); }
    void list(int l) { const bool off = para(low().p).list == l; shape([&](D::Para& p) { p.list = uint8_t(off ? 0 : l); if (off) p.level = 0; else if (heads(p.kind)) p.kind = D::BODY; }); }
    void align(int a) { shape([&](D::Para& p) { p.own.align = uint8_t(a); }); }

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
    bool same = false, whole = false;                // finding: only with the same capitals, and only whole words
    bool wholes[2] = {false, true};                  // what whole was last, for finding and for changing
    std::string instead;
    // Where it's next, from there on: chosen, or false. all: on past the end and round to where it was.
    bool seek(Pos start, bool all) {
        for (int k = 0; k <= (all ? paras() : paras() - 1 - start.p); k++) {
            const int n = (start.p + k) % paras();
            const std::string& t = para(n).text;
            for (auto i = t.begin() + (k ? 0 : long(start.i));; ++i) {
                i = same ? std::search(i, t.end(), sought.begin(), sought.end()) : std::search(i, t.end(), sought.begin(), sought.end(), [](char a, char b) { return lower(a) == lower(b); });
                if (i == t.end()) break;
                const size_t a = size_t(i - t.begin()), b = a + sought.size();
                if (whole && ((a && letter(t[a - 1]) && letter(t[a])) || (b < t.size() && letter(t[b]) && letter(t[b - 1])))) continue;
                from = {n, uint32_t(a)}; at = {n, uint32_t(b)};
                marks = goal = -1; together = false;
                return true;
            }
        }
        return false;
    }
    void missing() { says = "\u201C" + sought + "\u201D isn't in it"; status(); }
    // What to look for, and perhaps what to change it to.
    bool askFind(bool change) {
        Field f[2];
        f[0].set(chosen() && low().p == high().p ? para(at.p).text.substr(low().i, high().i - low().i) : sought);
        f[1].set(instead);
        whole = wholes[change];
        const int fields = change ? 2 : 1, rows = fields + 2;
        int on = 0;
        fill(0, 0, W, H, 0);
        ui::text(10, 0, change ? "Find and change" : "Find", ::BOLD);
        invert(0, 0, W, TOP - 1);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Enter starts    Up and down move    Space ticks    Esc doesn't", SMALL, 2);
        const char* start = change ? "Start" : "Find it";
        ui::text(W - 14 - width(start, SMALL), FOOT + 1, start, SMALL);
        for (;;) {
            for (int i = 0; i < rows; i++) {
                const int y = 40 + i * 38;
                const bool tick = i >= fields, yes = i == fields ? same : whole;
                if (!tick) { ui::text(24, y, i ? "Change to" : "Find", ::BOLD); f[i].draw(140, y - 1, 420, i == on, i ? "Nothing: take it out" : ""); }
                else {
                    fill(130, y - 3, 360, 30, 0);
                    frame(142, y + 3, 18, 18, 3);
                    if (yes) for (int k = 0; k < 10; k++) { fill(146 + k, y + 7 + k, 2, 2, 3); fill(146 + k, y + 16 - k, 2, 2, 3); }
                    ui::text(172, y, i == fields ? "Only with the same capitals" : "Only whole words");
                    if (i == on) frame(134, y - 2, 350, 28, 2);
                }
            }
            Event e = wait();
            if (e.kind == Event::PEN) {
                if (e.y >= FOOT) { if (e.x < W - 100) continue; e = {Event::KEY, ENTER}; }
                else { const int i = (e.y - 34) / 38; if (e.y < 34 || i >= rows) continue; on = i; if (i < fields) continue; e = {Event::KEY, ' '}; }
            }
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
            if (!e.key) continue;
            if (e.key == ESC || isGo(e.key)) return false;
            if (e.key == UP || (e.key == TAB && e.shift)) on = (on + rows - 1) % rows;
            else if (e.key == DOWN || e.key == TAB) on = (on + 1) % rows;
            else if (e.key == ENTER) { if (f[0].text.empty()) { on = 0; continue; } sought = f[0].text; if (change) instead = f[1].text; wholes[change] = whole; return true; }
            else if (on < fields) f[on].key(e);
            else if (e.key == ' ') { bool& b = on == fields ? same : whole; b = !b; }
        }
    }
    void find(bool again) {
        if (!again || sought.empty()) { const bool yes = askFind(false); draw(); if (!yes) return; }
        if (seek(high(), true)) show(); else missing();
    }

    // What's chosen becomes s, which has the looks of its first letter. Whoever calls it has called begin.
    void swapFor(std::string s) {
        const Pos a = low(), b = high();
        const std::string& t = para(a.p).text;
        // One that began with a capital still does, unless what's asked for is exact.
        if (!same && !s.empty() && t[a.i] >= 'A' && t[a.i] <= 'Z' && s[0] >= 'a' && s[0] <= 'z' && sought[0] >= 'a' && sought[0] <= 'z') s[0] = char(s[0] - 32);
        const int m = uint16_t(para(a.p).marks[a.i]);
        cut(a, b);
        put(s, m);
    }
    void change() {
        const bool yes = askFind(true);
        draw();
        if (!yes) return;
        int n = 0;
        Pos from_ = low();
        if (!allowed()) return;
        while (seek(from_, false)) {
            show();
            says = "Change it to \u201C" + instead + "\u201D?"; status();
            static const Item I[] = {{"Change it", 1}, {"Leave it", 2}, {"Change all the rest", 3}, {"Stop", 4}};
            const int x = xOf(low().p, lineAt(low().p, low().i), low().i);
            const Event e = menu(I, 4, x < W / 2);
            says.clear();
            if (isGo(e.key)) { then = e.key; done = true; return; }
            if (e.key == 2) { from_ = high(); continue; }
            if (e.key != 1 && e.key != 3) break;
            if (!roomFor(instead.size())) break;
            if (e.key == 1) { begin(at.p, 1); swapFor(instead); ended(1); from_ = at; n++; continue; }
            // All of them, as one change.
            const int p = at.p, many = paras() - p;
            size_t room = D::MOST - std::min(D::MOST, doc.size());
            begin(p, many);
            do { if (instead.size() > sought.size()) { if (room < instead.size()) break; room -= instead.size() - sought.size(); } swapFor(instead); if (!(++n & 15)) poll(); } while (seek(at, false));
            ended(many);
            from = at;
            break;
        }
        show();
        says = n ? "Changed " + std::to_string(n) + " of them" : ""; 
        if (!n) { if (!chosen()) missing(); } else status();
    }

    // ------------------------------------------------ spelling

    // The next mistake from there on, chosen. False if there isn't one.
    bool mistake(Pos p) {
        for (int n = p.p; n < paras(); n++) {
            if (!(n & 15)) poll();
            size_t i = n == p.p ? p.i : 0;
            spell::Bit b;
            const std::string& t = para(n).text;
            while (spell::next(t, i, b)) if (!spell::right(std::string_view(t).substr(b.from, b.to - b.from))) { from = {n, uint32_t(b.from)}; at = {n, uint32_t(b.to)}; marks = goal = -1; together = false; return true; }
        }
        return false;
    }
    void check() {
        Pos p = low();
        while (p.i && letter(para(p.p).text[p.i - 1])) p.i--;    // from the start of the word that it's in
        int seen = 0;
        while (mistake(p)) {
            seen++;
            show();
            const std::string word = para(at.p).text.substr(low().i, high().i - low().i);
            says = "\u201C" + word + "\u201D: is that right?"; status();
            auto ideas = spell::ideas(word);
            if (ideas.size() > 6) ideas.resize(6);
            std::vector<Item> I;
            for (size_t i = 0; i < ideas.size(); i++) I.push_back({ideas[i].c_str(), int(100 + i)});
            for (const Item& x : {Item{"Leave it", 1}, Item{"Leave them all", 2}, Item{"Add it to my words", 3}, Item{"Stop", 4}}) I.push_back(x);
            const Event e = menu(I.data(), int(I.size()), xOf(low().p, lineAt(low().p, low().i), low().i) < W / 2);
            says.clear();
            if (isGo(e.key)) { then = e.key; done = true; return; }
            p = high();
            if (e.key >= 100) {
                if (!allowed()) return;
                const std::string& to = ideas[size_t(e.key - 100)];
                const Pos a = low(), b = high();
                const int m = uint16_t(para(a.p).marks[a.i]);
                begin(a.p, 1); cut(a, b); put(to, m); ended(1);
                p = at;
            } else if (e.key == 2) { spell::ignore(word); forget(); }
            else if (e.key == 3) { if (!spell::add(card, word)) { says = "It couldn't be kept on the card"; } forget(); }
            else if (e.key != 1) { from = at; show(); return; }
        }
        from = at;
        show();
        says = seen ? "That's all of them" : "No mistakes from here on"; status();
    }

    // ------------------------------------------------ the outline

    int levelOf(int p) const { const int k = para(p).kind; return k == D::TITLE ? 1 : doc.styles[size_t(k)].outline ? doc.styles[size_t(k)].outline + 1 : 0; }           // 0 for what isn't a heading
    int endOf(int p) const { const int l = levelOf(p); int e = p + 1; while (e < paras() && (!levelOf(e) || levelOf(e) > l)) e++; return e; }                            // of all that's under it
    void outline() {
        struct Head { int p, level; bool more; };
        std::vector<Head> l;
        static constexpr int ROW = 24, ROWS = 8;
        std::vector<int> folded;                     // paragraphs, by number
        int on = 0, top = 0;
        auto shut = [&](int p) { return std::find(folded.begin(), folded.end(), p) != folded.end(); };
        auto list = [&](int want) {
            l.clear();
            for (int p = 0; p < paras(); p++) if (const int v = levelOf(p)) { const int e = endOf(p); bool more = false; for (int k = p + 1; k < e; k++) more |= levelOf(k) > 0; l.push_back({p, v, more}); if (shut(p)) p = e - 1; }
            on = 0;
            for (size_t i = 0; i < l.size(); i++) if (l[i].p <= want) on = int(i);
        };
        list(low().p);
        if (l.empty()) { says = "It hasn't any headings yet: Styles makes them"; status(); return; }
        auto page = [&] {
            fill(0, 0, W, H, 0);
            ui::text(10, 0, "Outline", ::BOLD); invert(0, 0, W, TOP - 1);
            fill(0, FOOT, W, 1, 2);
            ui::text(10, FOOT + 1, "Enter goes there   Left and right fold   Tab: level   Ctrl+up, down: move   Esc", SMALL, 2);
        };
        auto rows = [&] {
            const int n = int(l.size());
            top = std::clamp(top, std::max(0, on - ROWS + 1), on);
            for (int i = 0; i < ROWS; i++) {
                const int y = TOP + 2 + i * ROW, k = top + i;
                fill(0, y, W - 6, ROW, 0);
                if (k >= n) continue;
                const Head& h = l[size_t(k)];
                const int x = 34 + (h.level - 1) * 24;
                if (h.more) { frame(x - 20, y + 6, 11, 11, 3); fill(x - 18, y + 11, 7, 1, 3); if (shut(h.p)) fill(x - 15, y + 8, 1, 7, 3); } else fill(x - 16, y + 10, 3, 3, 2);
                std::string s = para(h.p).text;
                for (char& c : s) if (c == '\n' || c == '\t') c = ' ';
                ui::text(x, y, s.empty() ? "(nothing yet)" : fitted(s, W - 30 - x, h.level < 3 ? ::BOLD : TEXT), h.level < 3 ? ::BOLD : TEXT, s.empty() ? 2 : 3);
                if (k == on) invert(6, y, W - 16, ROW);
            }
            fill(W - 5, TOP, 5, FOOT - TOP, 0);
            if (n > ROWS) { const int tall = ROWS * ROW, h = std::max(12, tall * ROWS / n); fill(W - 5, TOP + 2 + (tall - h) * top / (n - ROWS), 3, h, 2); }
        };
        page(); rows();
        for (;;) {
            const Event e = wait();
            const int n = int(l.size()), p = l[size_t(on)].p;
            if (e.kind == Event::PEN) {
                const int k = top + (e.y - TOP - 2) / ROW;
                if (e.y >= FOOT) break;
                if (e.y < TOP + 2 || k >= n) continue;
                const Head h = l[size_t(k)];
                const int x = 34 + (h.level - 1) * 24;
                if (h.more && e.x < x) { if (shut(h.p)) std::erase(folded, h.p); else folded.push_back(h.p); list(h.p); rows(); continue; }
                if (k == on) { go({p, 0}); break; }
                on = k; rows();
                continue;
            }
            if (e.kind != Event::KEY || !e.key) continue;
            if (e.key == ESC) break;
            if (isGo(e.key)) { then = e.key; done = true; return; }
            if (e.key == ENTER) { go({p, 0}); break; }
            if (e.key == LEFT) { if (l[size_t(on)].more && !shut(p)) folded.push_back(p); else for (int k = on; k--;) if (l[size_t(k)].level < l[size_t(on)].level) { on = k; break; } list(l[size_t(on)].p); }
            else if (e.key == RIGHT) { std::erase(folded, p); list(p); }
            else if (e.key == TAB) {
                const int k = para(p).kind;
                if (k == D::TITLE || k >= D::OWN || !allowed()) { page(); rows(); continue; }
                begin(p, 1);
                para(p).kind = uint8_t(std::clamp(k + (e.shift ? -1 : 1), 1, 3));
                setOne(p); ended(1);
                list(p); page();
            } else if (e.ctrl && (e.key == UP || e.key == DOWN)) {
                // It changes places with the one before or after it that's at the same level.
                const int end = endOf(p), v = levelOf(p);
                int a, m, b, to;
                if (e.key == DOWN) { if (end >= paras() || levelOf(end) != v) continue; a = p; m = end; b = endOf(end); to = p + b - end; }
                else { int q = p - 1; while (q >= 0 && (!levelOf(q) || levelOf(q) > v)) q--; if (q < 0 || levelOf(q) != v) continue; a = q; m = p; b = end; to = q; }
                if (!allowed()) { page(); rows(); continue; }
                folded.clear();
                begin(a, b - a);
                std::rotate(doc.paras.begin() + a, doc.paras.begin() + m, doc.paras.begin() + b);
                std::rotate(set.begin() + a, set.begin() + m, set.begin() + b);
                at = from = {to, 0};
                ended(b - a);
                list(to); page();
            } else if (e.key == UP) on = std::max(0, on - 1);
            else if (e.key == DOWN) on = std::min(n - 1, on + 1);
            else if (e.key == PAGEUP) on = std::max(0, on - ROWS + 1);
            else if (e.key == PAGEDOWN) on = std::min(n - 1, on + ROWS - 1);
            else if (e.key == HOME) on = 0;
            else if (e.key == END) on = n - 1;
            else continue;
            rows();
        }
        if (first.p != at.p) { first = {at.p, 0}; }
        draw();
    }

    // ------------------------------------------------ choosing looks

    struct Colour { const char* name; int32_t colour; };
    static constexpr Colour COLOURS[] = {{"Black", D::AUTO}, {"Dark grey", 0x6A6A6A}, {"Grey", 0x909090}, {"White", 0xFFFFFF}, {"Red", 0xC00000}, {"Orange", 0xE36C0A}, {"Green", 0x00803C}, {"Blue", 0x1F4E9E}, {"Purple", 0x7030A0}};
    static constexpr Colour BEHIND[] = {{"Nothing", D::AUTO}, {"Yellow", 0xFFFF00}, {"Bright green", 0x00FF00}, {"Light blue", 0x00FFFF}, {"Pink", 0xFF00FF}, {"Light grey", 0xD9D9D9}, {"Grey", 0xA6A6A6}, {"Dark grey", 0x595959}, {"Black", 0x000000}};
    static constexpr int SIZES[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36, 48, 72};
    // The names of some colours, and which of them is now. One that's none of them is put last.
    template <size_t N> static std::vector<std::string> colours(const Colour (&l)[N], int32_t now, int& on) {
        std::vector<std::string> v;
        on = -1;
        for (size_t i = 0; i < N; i++) { v.push_back(l[i].name); if (l[i].colour == now) on = int(i); }
        if (on < 0) { on = int(N); v.push_back("Its own colour"); }
        return v;
    }
    std::vector<std::string> fontNames() const {
        std::vector<std::string> v{"Arial", "Calibri", "Courier New", "Times New Roman"};
        for (size_t i = 1; i < doc.fonts.size(); i++) if (std::find(v.begin(), v.end(), doc.fonts[i]) == v.end()) v.push_back(doc.fonts[i]);
        return v;
    }
    static std::string half(int n) { return std::to_string(n / 2) + (n & 1 ? ".5" : ""); }
    static std::vector<std::string> sizeNames(int now, int& on) {
        std::vector<std::string> v;
        on = -1;
        for (int n : SIZES) { if (n * 2 == now) on = int(v.size()); v.push_back(std::to_string(n) + " points"); }
        if (on < 0) { on = int(v.size()); v.push_back(half(now) + " points"); }
        return v;
    }
    D::Ink inkHere() const { return doc.inkIn(para(low().p).kind, uint16_t(marksHere())); }

    void chooseFont() {
        const auto v = fontNames();
        const int n = pick("Which font", v, int(std::find(v.begin(), v.end(), doc.fonts[inkHere().font]) - v.begin()));
        if (n >= 0) { const uint8_t f = doc.addFont(v[size_t(n)]); ink([&](D::Ink& k) { k.font = f; }); }
        draw();
    }
    void chooseSize() {
        int on;
        const auto v = sizeNames(inkHere().size, on);
        const int n = pick("What size", v, on);
        if (n >= 0 && n < int(std::size(SIZES))) ink([&](D::Ink& k) { k.size = uint16_t(SIZES[n] * 2); });
        draw();
    }
    void sizeBy(int way) {                           // to the next of them
        int n = inkHere().size;
        if (way > 0) { for (int z : SIZES) if (z * 2 > n) { n = z * 2; break; } } else for (int i = int(std::size(SIZES)); i--;) if (SIZES[i] * 2 < n) { n = SIZES[i] * 2; break; }
        ink([&](D::Ink& k) { k.size = uint16_t(n); });
    }
    void chooseColour(bool behind) {
        int on;
        const auto v = behind ? colours(BEHIND, inkHere().behind, on) : colours(COLOURS, inkHere().colour, on);
        const int n = pick(behind ? "The colour behind it" : "The colour of the letters", v, on);
        const int most = int(behind ? std::size(BEHIND) : std::size(COLOURS));
        if (n >= 0 && n < most) ink([&](D::Ink& k) { (behind ? k.behind : k.colour) = behind ? BEHIND[n].colour : COLOURS[n].colour; });
        draw();
    }

    static int cm(int t) { return (t * 100 + (t < 0 ? -283 : 283)) / 567; }                    // hundredths of one, from 20ths of a point
    static int16_t fromCm(int c) { return int16_t((c * 567 + (c < 0 ? -50 : 50)) / 100); }
    static std::string showCm(int c) { char b[24]; snprintf(b, sizeof b, "%s%d.%02d cm", c < 0 ? "-" : "", std::abs(c) / 100, std::abs(c) % 100); return b; }
    static std::string showPoints(int n) { return std::to_string(n) + (n == 1 ? " point" : " points"); }
    static std::string showStop(int c) { return c ? showCm(c) : "None"; }
    static constexpr int SPACES[] = {240, 264, 276, 360, 480, 720};
    static std::vector<std::string> spaceNames(const D::Shape& s, int& on) {
        std::vector<std::string> v{"Single", "Usual: 1.1", "1.15", "One and a half", "Double", "Triple"};
        on = -1;
        for (size_t i = 0; i < std::size(SPACES); i++) if (!s.rule && SPACES[i] == s.line) on = int(i);
        if (on < 0) { on = int(v.size()); v.push_back(s.rule ? (s.rule == 1 ? "Exactly " : "At least ") + half(s.line / 10) + " points" : std::to_string(s.line * 100 / 240) + "%"); }
        return v;
    }
    inline static const std::vector<std::string> SIDES_{"Left", "Centre", "Right", "Straight on both sides"}, YES{"No", "Yes"};

    // The first of the rows for what a paragraph does, and putting what's changed in them back.
    static constexpr int SHAPES = 7;
    std::vector<FormRow> shapeRows(const D::Shape& s) const {
        int on;
        auto spaces = spaceNames(s, on);
        std::vector<FormRow> r;
        r.push_back({"Lined up", s.align & 3, 0, 0, 1, nullptr, SIDES_});
        r.push_back({"Left edge in by", cm(s.left), -200, 1500, 25, showCm});
        r.push_back({"Right edge in by", cm(s.right), -200, 1500, 25, showCm});
        r.push_back({"First line in by", cm(s.first), -1000, 1000, 25, showCm});
        r.push_back({"Space above", s.before / 20, 0, 200, 3, showPoints});
        r.push_back({"Space below", s.after / 20, 0, 200, 3, showPoints});
        r.push_back({"Between lines", on, 0, 0, 1, nullptr, std::move(spaces)});
        return r;
    }
    static void shapeFrom(const std::vector<FormRow>& was, const std::vector<FormRow>& r, D::Shape& s) {
        auto changed = [&](int i) { return was[size_t(i)].value != r[size_t(i)].value; };
        if (changed(0)) s.align = uint8_t(r[0].value);
        if (changed(1)) s.left = fromCm(r[1].value);
        if (changed(2)) s.right = fromCm(r[2].value);
        if (changed(3)) s.first = fromCm(r[3].value);
        if (changed(4)) s.before = int16_t(r[4].value * 20);
        if (changed(5)) s.after = int16_t(r[5].value * 20);
        if (changed(6) && r[6].value < int(std::size(SPACES))) { s.line = int16_t(SPACES[r[6].value]); s.rule = 0; }
    }
    void spacing() {
        const D::Shape s = doc.shapeOf(para(low().p));
        auto r = shapeRows(s);
        r.push_back({"Keep with the next one", s.keep & 1, 0, 0, 1, nullptr, YES});
        r.push_back({"Keep all on one page", s.keep >> 1 & 1, 0, 0, 1, nullptr, YES});
        const auto was = r;
        if (form("This paragraph", r)) shape([&](D::Para& p) {
            shapeFrom(was, r, p.own);
            for (int i = 0; i < 2; i++) if (const size_t k = size_t(SHAPES + i); was[k].value != r[k].value) p.own.keep = uint8_t(r[k].value ? p.own.keep | 1 << i : p.own.keep & ~(1 << i));
        });
        draw();
    }
    void stops() {
        static const std::vector<std::string> KINDS{"Left", "Centre", "Right", "Decimal points", "Left, dots before it", "Centre, dots before it", "Right, dots before it", "Decimal points, dots before"};
        const auto t = doc.tabs[doc.shapeOf(para(low().p)).tabs];
        std::vector<FormRow> r;
        for (size_t i = 0; i < std::max<size_t>(5, t.size() + 1); i++) {
            const D::Tab one = i < t.size() ? t[i] : D::Tab();
            r.push_back({"Tab stop at", cm(one.at), 0, 2500, 50, showStop});
            r.push_back({"    which lines up", (one.way & 3) + (one.leader ? 4 : 0), 0, 0, 1, nullptr, KINDS});
        }
        const auto was = r;
        if (form("Tab stops", r)) {
            std::vector<D::Tab> n;
            for (size_t i = 0; i < r.size(); i += 2) {
                if (!r[i].value) continue;
                D::Tab one = i / 2 < t.size() ? t[i / 2] : D::Tab();
                if (r[i].value != was[i].value) one.at = fromCm(r[i].value);
                if (r[i + 1].value != was[i + 1].value) { one.way = uint8_t(r[i + 1].value & 3); one.leader = r[i + 1].value > 3 ? '.' : 0; }
                std::erase_if(n, [&](const D::Tab& o) { return o.at == one.at; });
                n.push_back(one);
            }
            std::sort(n.begin(), n.end(), [](const D::Tab& a, const D::Tab& b) { return a.at < b.at; });
            const uint8_t k = doc.addTabs(n);
            shape([&](D::Para& p) { p.own.tabs = k; });
        }
        draw();
    }
    void bordering() {
        static const std::vector<std::string> WHERE{"None", "All round it", "Above", "Below", "Above and below", "Left side"}, KINDS{"Plain", "Double", "Dots", "Dashes"}, THICK{"\u00BD point", "\u00BE point", "1 point", "1\u00BD points", "2\u00BC points", "3 points"};
        static const uint8_t SIDES[] = {0, 15, 1, 4, 5, 2}, EIGHTHS[] = {4, 6, 8, 12, 18, 24};     // a bit for each side
        const D::Shape s = doc.shapeOf(para(low().p));
        const D::Border b = doc.borders[s.border];
        int on = 0, where = 0, line = 1, thick = 0;
        uint8_t have = 0;
        for (int i = 0; i < 4; i++) if (b.side[i].line) { have |= uint8_t(1 << i); line = b.side[i].line; for (int k = 0; k < 6; k++) if (b.side[i].size >= EIGHTHS[k]) thick = k; }
        for (int i = 0; i < 6; i++) if (SIDES[i] == have) where = i;
        std::vector<FormRow> r;
        auto behind = colours(BEHIND, s.shade < 0 ? int32_t(D::AUTO) : s.shade, on);
        r.push_back({"Lines", where, 0, 0, 1, nullptr, WHERE});
        r.push_back({"Kind of line", line - 1, 0, 0, 1, nullptr, KINDS});
        r.push_back({"How thick", thick, 0, 0, 1, nullptr, THICK});
        r.push_back({"Behind the words", on, 0, 0, 1, nullptr, std::move(behind)});
        const auto was = r;
        if (form("Borders and shading", r)) {
            const bool lines = r[0].value != was[0].value || r[1].value != was[1].value || r[2].value != was[2].value, shade = r[3].value != was[3].value && r[3].value < int(std::size(BEHIND));
            D::Border n;
            for (int i = 0; i < 4; i++) if (SIDES[r[0].value] >> i & 1) n.side[i] = {uint8_t(r[1].value + 1), EIGHTHS[r[2].value], uint8_t(i & 1 ? 4 : 1), D::AUTO};
            const uint8_t k = lines ? doc.addBorder(n) : uint8_t(0);
            if (lines || shade) shape([&](D::Para& p) { if (lines) p.own.border = k; if (shade) p.own.shade = BEHIND[r[3].value].colour; });
        }
        draw();
    }

    void editStyle(int k) {
        const D::Style& now = doc.styles[size_t(k)];
        int size, colour;
        auto fonts = fontNames(), sizes = sizeNames(now.all.ink.size, size), inks = colours(COLOURS, now.all.ink.colour, colour);
        const int font = int(std::find(fonts.begin(), fonts.end(), doc.fonts[now.all.ink.font]) - fonts.begin());
        auto r = shapeRows(now.all.shape);
        r.push_back({"Font", font, 0, 0, 1, nullptr, fonts});
        r.push_back({"Size", size, 0, 0, 1, nullptr, sizes});
        r.push_back({"Bold", now.all.on & D::BOLD ? 1 : 0, 0, 0, 1, nullptr, YES});
        r.push_back({"Italic", now.all.on & D::SLOPE ? 1 : 0, 0, 0, 1, nullptr, YES});
        r.push_back({"Underlined", now.all.on & D::UNDER ? 1 : 0, 0, 0, 1, nullptr, YES});
        r.push_back({"Colour", colour, 0, 0, 1, nullptr, inks});
        if (k >= D::OWN) r.push_back({"A heading?", std::min<int>(now.outline, 3), 0, 0, 1, nullptr, {"No", "Yes, a main one", "Yes, under those", "Yes, under those too"}});
        std::rotate(r.begin(), r.begin() + SHAPES, r.end());      // the letters first
        const auto was = r;
        const size_t extra = r.size() - SHAPES;
        if (form(now.name.c_str(), r)) {
            bool any = false;
            for (size_t i = 0; i < r.size(); i++) any |= r[i].value != was[i].value;
            if (any && allowed()) {
                beginStyles();
                D::Style& s = doc.styles[size_t(k)];
                auto changed = [&](size_t i) { return was[i].value != r[i].value; };
                if (changed(0)) s.own.ink.font = doc.addFont(fonts[size_t(r[0].value)]);
                if (changed(1) && r[1].value < int(std::size(SIZES))) s.own.ink.size = uint16_t(SIZES[r[1].value] * 2);
                for (int i = 0; i < 3; i++) if (changed(size_t(2 + i))) { const uint8_t m = uint8_t(1 << i); if (r[size_t(2 + i)].value) { s.own.on |= m; s.own.off = uint8_t(s.own.off & ~m); } else { s.own.off |= m; s.own.on = uint8_t(s.own.on & ~m); } }
                if (changed(5) && r[5].value < int(std::size(COLOURS))) s.own.ink.colour = COLOURS[r[5].value].colour;
                if (extra > 6 && changed(6)) s.outline = uint8_t(r[6].value);
                shapeFrom({was.begin() + long(extra), was.end()}, {r.begin() + long(extra), r.end()}, s.own.shape);
                restyled();
            }
        }
        draw();
    }
    void newStyle() {
        std::string name;
        if (doc.styles.size() >= D::STYLES) { says = "It has as many styles as it can"; draw(); return; }
        if (!askWords("A new style", "What to call it", name)) { draw(); return; }
        for (auto& s : doc.styles) if (s.name == name) { says = "There's one called that already"; draw(); return; }
        if (allowed()) {
            const D::Para& p = para(low().p);
            const uint16_t m = uint16_t(marksHere());
            const uint8_t has = doc.styles[p.kind].all.on;
            D::Style s;
            s.name = name; s.based = p.kind; s.outline = doc.styles[p.kind].outline;
            s.own.on = uint8_t(m & D::MARKS & ~has); s.own.off = uint8_t(m & D::MARKS & has); s.own.ink = doc.inkOf(m); s.own.shape = p.own;
            beginStyles();
            doc.styles.push_back(s);
            restyled();
            const uint8_t k = uint8_t(doc.styles.size() - 1);
            shape([&](D::Para& q) { q.kind = k; q.own = {}; for (char16_t& c : q.marks) if (uint16_t(c) == m) c = 0; });
        }
        draw();
    }
    void chooseStyle() {
        std::vector<std::string> v;
        std::vector<int> which;
        const int now = para(low().p).kind;
        int on = 0;
        for (size_t i = 0; i < doc.styles.size(); i++) if (!doc.styles[i].name.empty()) { if (int(i) == now) on = int(v.size()); v.push_back(doc.styles[i].name); which.push_back(int(i)); }
        const int own = int(v.size());
        v.push_back("Change \u201C" + doc.styles[size_t(now)].name + "\u201D\u2026"); v.push_back("Make a new style like this\u2026");
        if (now >= D::OWN) v.push_back("Delete \u201C" + doc.styles[size_t(now)].name + "\u201D");
        const int n = pick("Which style", v, on);
        if (n < 0) { draw(); return; }
        if (n < own) { kind(which[size_t(n)]); draw(); return; }
        if (n == own) { editStyle(now); return; }
        if (n == own + 1) { newStyle(); return; }
        if (allowed()) {                             // it stays in the list with no name, so that the others keep their places
            beginStyles();
            D::Style& s = doc.styles[size_t(now)];
            const uint8_t based = s.based;
            for (auto& o : doc.styles) if (o.based == now) o.based = based;
            s = {}; s.based = 0;
            restyled();
        }
        draw();
    }

    static constexpr int UNDO = 0x120000, REDO = UNDO + 1, FIND = UNDO + 2, AGAIN = UNDO + 3, SAVE_AS = UNDO + 4, LOOKS = UNDO + 5, SHAPE = UNDO + 6, PAGE = UNDO + 7, CLOSE = UNDO + 8,
                         FONT = UNDO + 9, SIZE = UNDO + 10, INK = UNDO + 11, HIGHLIGHT = UNDO + 12, STYLE = UNDO + 13, SPACING = UNDO + 14, STOPS = UNDO + 15, BORDERS = UNDO + 16, NOTHING = UNDO + 17, SEARCH = UNDO + 18, CHANGE = UNDO + 19, CHECK = UNDO + 20, MISTAKES = UNDO + 21, OUTLINE = UNDO + 22, TEMPLATE = UNDO + 23,
                         KIND = UNDO + 24, MARK = UNDO + 32, LIST = UNDO + 96, SIDE = UNDO + 104;

    void key(Event e) {
        if (e.key == DO_MENU) {
            static const Item I[] = {{"Undo", UNDO}, {"Letters: font, size, bold\u2026", LOOKS}, {"Paragraphs: lists, edges\u2026", SHAPE}, {"Styles and headings\u2026", STYLE}, {"Outline", OUTLINE}, {"Find, change, spelling\u2026", SEARCH}, {"Templates\u2026", TEMPLATE}, {"Save as\u2026", SAVE_AS}, {"Bigger on the screen", DO_BIGGER}, {"Smaller on the screen", DO_SMALLER}, {"Close it", CLOSE}};
            e = menu(I, 11);
        }
        if (e.key == SEARCH) {
            const Item I[] = {{"Find\u2026", FIND}, {"Find it again", AGAIN}, {"Find and change\u2026", CHANGE}, {"Check the spelling", CHECK}, {settings.spelling ? "Don't show mistakes" : "Show mistakes", MISTAKES}};
            e = menu(I, 5);
        }
        if (e.key == LOOKS) {
            static const Item I[] = {{"Font\u2026", FONT}, {"Size\u2026", SIZE}, {"Colour\u2026", INK}, {"Highlight\u2026", HIGHLIGHT}, {"Bold", MARK + D::BOLD}, {"Italic", MARK + D::SLOPE}, {"Underlined", MARK + D::UNDER}, {"Struck out", MARK + D::STRUCK}, {"Raised, as in x\u00B2", MARK + D::RAISED}, {"Lowered, as in H2O", MARK + D::LOWERED}, {"None of these", NOTHING}};
            e = menu(I, 11);
        }
        if (e.key == SHAPE) {
            static const Item I[] = {{"Bullets", LIST + D::BULLET}, {"Numbers", LIST + D::NUMBER}, {"Left", SIDE}, {"Centre", SIDE + D::CENTRE}, {"Right", SIDE + D::RIGHT}, {"Straight on both sides", SIDE + D::BOTH}, {"Edges and spacing\u2026", SPACING}, {"Tab stops\u2026", STOPS}, {"Borders and shading\u2026", BORDERS}, {"New page here", PAGE}};
            e = menu(I, 10);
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
            refit(); letters::forget();
            setAll();
            first.i = uint32_t(lineAt(first.p, i));
            draw();
            return;
        }
        if (e.key >= KIND && e.key < KIND + D::OWN) { kind(e.key - KIND); show(); return; }
        if (e.key >= MARK && e.key < MARK + 64) { mark(e.key - MARK); show(); return; }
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
            case ' ': e.key = NOTHING; break;
            case ']' | 32: sizeBy(1); show(); return;
            case '[' | 32: sizeBy(-1); show(); return;
            case 'd': e.key = FONT; break;
            case 't': e.key = STYLE; break;
            case 'h': e.key = CHANGE; break;
            case 'k': e.key = CHECK; break;
            case 'o': e.key = OUTLINE; break;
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
            case FONT: chooseFont(); return;
            case CHANGE: change(); return;
            case CHECK: check(); return;
            case MISTAKES: settings.spelling = !settings.spelling; settingsChanged = true; forget(); break;
            case OUTLINE: outline(); return;
            case TEMPLATE: templates(); return;
            case SIZE: chooseSize(); return;
            case INK: case HIGHLIGHT: chooseColour(e.key == HIGHLIGHT); return;
            case STYLE: chooseStyle(); return;
            case SPACING: spacing(); return;
            case STOPS: stops(); return;
            case BORDERS: bordering(); return;
            case NOTHING: if (chosen()) letters_([](int, int) { return 0; }); else marks = 0; break;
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
                else if (!at.i && (para(at.p).list || para(at.p).page || (heads(para(at.p).kind) && para(at.p).text.empty()))) shape([](D::Para& p) { if (p.list) { if (p.level) p.level--; else p.list = 0; } else if (p.page) p.page = false; else { p.kind = 0; p.own = {}; } });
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
                static const int DOES[TOOLS] = {FONT, SIZE, MARK + D::BOLD, MARK + D::SLOPE, MARK + D::UNDER, STYLE, LIST + D::BULLET, LIST + D::NUMBER, 0};
                k.key = DOES[i];
                if (i == 8) k.key = SIDE + (doc.shapeOf(para(low().p)).align + 1) % 4;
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
            y += tall(l);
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

    static constexpr int TOOLS = 9;
    struct Tool { int x, w; };
    static constexpr Tool TOOL[TOOLS] = {{186, 98}, {286, 34}, {324, 22}, {348, 22}, {372, 22}, {398, 96}, {498, 22}, {522, 22}, {546, 22}};
    std::string state;                               // what the tools show

    void draw() { head.clear(); foot.clear(); state.clear(); fill(0, 0, W, H, 0); fill(0, FOOT, W, 1, 2); forget(); show(); }

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        const D::Para& p = para(low().p);
        const int m = marksHere(), align = doc.shapeOf(p).align & 3;
        const D::Ink k = doc.inkIn(p.kind, uint16_t(m));
        const uint16_t shown = doc.marksIn(p.kind, uint16_t(m));
        const std::string& style = doc.styles[p.kind].name;
        const std::string want = doc.fonts[k.font] + '\n' + style + '\n' + char(1 + shown) + char(1 + p.list) + char(1 + align) + std::to_string(k.size);
        const std::string h = (file.name.empty() ? "New document" : file.name.substr(0, file.name.rfind('.'))) + '\n' + c;
        if (h == head && want == state) return;
        const bool all = h != head;
        head = h; state = want;
        if (all) {
            fill(0, 0, W, TOP - 1, 3);
            white(10, 0, fitted(h.substr(0, h.size() - 6), TOOL[0].x - 20, ::BOLD), ::BOLD);
            white(W - 14 - width(c), 0, c, TEXT);
        }
        for (int i = 0; i < TOOLS; i++) {
            const int x = TOOL[i].x, w = TOOL[i].w;
            const bool on = i == 2 ? shown & D::BOLD : i == 3 ? shown & D::SLOPE : i == 4 ? shown & D::UNDER : i == 5 ? p.kind : i == 6 ? p.list == D::BULLET : i == 7 ? p.list == D::NUMBER : i == 8 ? align : 0;
            fill(x, 1, w, TOP - 3, 0);
            auto words = [&](const std::string& s) { const std::string f = fitted(s, w - 6, SMALL); ui::text(x + (w - width(f, SMALL)) / 2, 2, f, SMALL); };
            if (i == 0) words(doc.fonts[k.font]);
            else if (i == 1) words(half(k.size));
            else if (i == 2) ui::text(x + 6, 0, "B", ::BOLD);
            else if (i == 3) ui::text(x + 8, 1, "I", letters::font(2, 2, 18));
            else if (i == 4) { ui::text(x + 6, -1, "U"); fill(x + 6, 18, 11, 1, 3); }
            else if (i == 5) words(style.empty() ? "Ordinary" : style);
            else if (i == 6) for (int k = 0; k < 3; k++) { fill(x + 4, 5 + k * 5, 2, 2, 3); fill(x + 9, 5 + k * 5, 9, 2, 3); }
            else if (i == 7) { ui::text(x + 2, 1, "1.", SMALL); for (int k = 0; k < 3; k++) fill(x + 13, 5 + k * 5, 6, 2, 3); }
            else for (int k = 0; k < 4; k++) { const int l = k % 2 && align != D::BOTH ? 9 : 14; fill(x + 4 + (align == D::CENTRE ? (14 - l) / 2 : align == D::RIGHT ? 14 - l : 0), 4 + k * 4, l, 2, 3); }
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
        ui::text(66, FOOT + 1, l.empty() ? "Menu has fonts, styles, lists and so on" : fitted(l, 400, SMALL), SMALL, l.empty() ? 2 : 3);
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

    static void rule(const D::Side& s, int x, int y, int w, int h) {                 // along the top of that, or down the left of it if it's narrower
        const int t = thick(s);
        const bool across = w > h;
        const int shade = s.colour >= 0 ? std::max(1, shadeOf(s.colour)) : 3;
        if (s.line == 2) { if (across) { fill(x, y, w, 1, shade); fill(x, y + 3, w, 1, shade); } else { fill(x, y, 1, h, shade); fill(x + 3, y, 1, h, shade); } return; }
        if (s.line < 3) { fill(x, y, across ? w : t, across ? t : h, shade); return; }
        const int on = s.line == 3 ? std::max(1, t) : 6, each = s.line == 3 ? on * 2 : 9;
        // (In the same places all the way down, whatever row of the screen this is.)
        if (across) { for (int k = 0; k < w; k += each) fill(x + k, y, std::min(on, w - k), t, shade); } else for (int k = y; k < y + h; k++) if (k % each < on) fill(x, k, t, 1, shade);
    }

    void line(int n, int l, int y, int full) {
        const D::Para& p = para(n);
        const Geo g = geo(p);
        const Line& li = set[size_t(n)][size_t(l)];
        const bool last = l + 1 >= lines(n);
        if (!l && p.page) for (int x = LEFT_EDGE; x < RIGHT_EDGE; x += 6) fill(x, y, 3, 1, 2);
        if (g.shade || g.border) {
            const bool up = joined(n), down = joined(n + 1);
            const int x0 = std::max(1, std::min(g.left, g.first) - PAD - 2), x1 = std::min(W - 9, g.right + PAD), y0 = y + (l || up ? 0 : g.before), y1 = y + full - (last && !down ? std::max(1, g.after) : 0);
            if (g.shade) fill(x0, y0, x1 - x0, y1 - y0, g.shade);
            if (g.border) {
                const D::Side* s = g.border->side;
                if (s[0].line && !l && !up) rule(s[0], x0, y0, x1 - x0, 1);
                if (s[2].line && last && !down) rule(s[2], x0, y1 - thick(s[2]), x1 - x0, 1);
                if (s[1].line) rule(s[1], x0, y0, 0, y1 - y0);
                if (s[3].line) rule(s[3], x1 - thick(s[3]), y0, 0, y1 - y0);
            }
        }
        y += l ? 0 : lead(n, g);
        const int base = y + li.up, dark = g.shade;
        auto dab = [&](int x, int top, int w, int h, int shade) { const int a = std::max(y, top), b = std::min(y + li.h, top + h); if (b > a) fill(x, a, w, b - a, shade); };     // nothing outside its line
        if (!l && p.list) {
            const Face& f = face(p.kind, p.text.empty() ? 0 : uint16_t(p.marks[0]) & ~D::MARKS);
            if (p.list == D::BULLET) { const int z = f.f->up, d = std::max(3, z / 4), cy = base - z * 3 / 10; if (p.level % 2) dab(g.left - 14, cy, 6, std::max(1, z / 10), 3); else dab(g.left - 10 - d / 2, cy - d / 2, d, d, 3); }
            else { const std::string s = numberOf(n); ui::text(std::max(0, g.left - 5 - width(s, *f.f)), base - f.f->up, s, *f.f); }
        }
        // As many at a time as there can be: until the look changes, or there's a gap that isn't a letter's own.
        uint32_t s = 0; int sx = 0, was = -1, wantX = 0;
        auto out = [&](uint32_t e, int x, char leader = 0) {         // leader: it's a tab, which might have one
            if (was < 0 || (e <= s && leader != '\t')) return;
            const Face f = face(p.kind, was);
            x = std::max(sx, std::min(x, W - 10));
            const int thin = std::max(1, f.f->up / 13), shade = f.shade ? dark == 3 ? 0 : f.shade : 0;
            const bool white = !shade;
            if (white) fill(sx, y, x - sx, li.h, 0); else if (f.back) dab(sx, base - f.f->up - f.rise, x - sx, f.f->line, f.back);
            const int ink = white ? 3 : shade;
            if (leader != '\t') ui::text(sx, base - f.f->up - f.rise, std::string_view(p.text).substr(s, e - s), *f.f, ink);
            if (f.marks & D::UNDER) dab(sx, std::min(y + li.h - 1, base + 2 - f.rise), x - sx, thin, ink);
            if (f.marks & D::STRUCK && leader != '\t') dab(sx, base - f.rise - f.f->up / 3 + 1, x - sx, thin, ink);
            if (white) invert(sx, y, x - sx, li.h);
        };
        along(n, l, [&](uint32_t c, uint32_t k, uint32_t after, int x, int w) {
            const int m = c ? uint16_t(p.marks[k]) : -1;
            if (m != was || x != wantX || c == '\t' || !c) {
                out(k, wantX);
                s = k; sx = x; was = m;
                if (c == '\t') {
                    out(k, x + w, '\t');
                    char with = 0;
                    tab(p, g, after, x, &with);
                    if (with) for (int q = (x + 5) / 4 * 4; q < std::min(x + w - 3, W - 10); q += with == '-' ? 6 : 4) dab(q, base - (with == '-' ? 4 : 1), with == '_' ? 4 : with == '-' ? 3 : 1, 1, 3);
                    was = -1; wantX = -1;
                    return true;
                }
            }
            wantX = x + (c ? advance(c, *face(p.kind, m).f) : 0);
            return c != 0;
        });
        if (!settings.spelling) return;
        // Dots under what isn't in the dictionary, but not while it's still being typed.
        const uint32_t from_ = startOf(n, l), to_ = endOf(n, l);
        const std::string_view t = std::string_view(p.text).substr(from_, to_ - from_);
        spell::Bit b;
        for (size_t i = 0; spell::next(t, i, b);) {
            if (together && n == at.p && at.i == from_ + b.to && lineAt(n, at.i) == l) continue;
            if (spell::right(t.substr(b.from, b.to - b.from))) continue;
            const int x0 = xOf(n, l, uint32_t(from_ + b.from)), x1 = std::min(xOf(n, l, uint32_t(from_ + b.to)), W - 10);
            for (int x = x0; x < x1; x += 3) dab(x, std::min(base + 3, y + li.h - 1), 2, 1, dark > 1 ? 0 : 2);
        }
    }

    void show(bool follow = true) {
        // Is the cursor's line on the screen?
        const Pos want{at.p, uint32_t(lineAt(at.p, at.i))};
        if (first.p >= paras()) first = {paras() - 1, 0};
        if (int(first.i) >= lines(first.p)) first.i = uint32_t(lines(first.p) - 1);
        if (follow) {
            if (want < first) first = want;
            else {
                Pos q = want;                        // as far back from there as fits
                int h = (want.i ? 0 : lead(want.p, geo(para(want.p)))) + set[size_t(want.p)][want.i].h;
                while (q > first) { Pos b = q; if (b.i) b.i--; else { b.p--; b.i = uint32_t(lines(b.p) - 1); } h += tall(b); if (h > TALL) { first = q; break; } q = b; }
            }
        }
        const Pos a = low(), b = high();
        Pos q = first;
        int y = VIEW, k = 0;
        for (; k < MOST_ROWS && q.p < paras(); k++) {
            const D::Para& p = para(q.p);
            const Geo g = geo(p);
            const Line& li = set[size_t(q.p)][q.i];
            const int above_ = q.i ? 0 : lead(q.p, g), h = li.h, full = tall(q);
            if (k && y + above_ + h > VIEW + TALL) break;
            const uint32_t s = startOf(q.p, int(q.i)), e = endOf(q.p, int(q.i));
            Drawn d{y, full, -1, 2166136261u};
            auto add = [&](uint32_t v) { d.check = (d.check ^ v) * 16777619u; d.check ^= d.check >> 15; };
            for (uint32_t i = s; i < e; i++) add(uint32_t(uint8_t(p.text[i]) | uint16_t(p.marks[i]) << 8));
            add(uint32_t(p.kind | g.align << 8 | p.list << 12 | p.level << 16 | p.page << 20 | g.shade << 24)); add(q.i ? 1 : 0); add(uint32_t(g.align && int(q.i) + 1 < lines(q.p) && e == startOf(q.p, int(q.i) + 1)));
            add(uint32_t(g.left | g.first << 16)); add(uint32_t(g.right | li.h << 16)); add(uint32_t(li.up | above_ << 16));
            if (g.border || g.shade) { add(uint32_t(g.border - doc.borders.data()) << 8 | uint32_t(joined(q.p)) | uint32_t(joined(q.p + 1)) << 1); add(uint32_t(g.before | g.after << 12)); add(uint32_t(int(q.i) + 1 >= lines(q.p))); }
            if (doc.shapeOf(p).tabs) { for (auto& t : *g.tabs) add(uint32_t(t.at | t.way << 16 | t.leader << 24)); for (uint32_t i = e; i < p.text.size() && i < e + 100; i++) add(uint8_t(p.text[i])); }
            if (!q.i && p.list == D::NUMBER) for (char c : numberOf(q.p)) add(uint8_t(c));
            if (settings.spelling && q == want) add(together ? at.i + 1 : 0);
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
                line(q.p, int(q.i), y, full);
                above = 0; below = H;
                if (x1 > x0) invert(x0, y + above_, x1 - x0, std::min(h, FOOT - y - above_));
                if (d.cursor >= 0) { const int t = std::min(h, FOOT - y - above_) - 2; if (g.shade > 1) invert(d.cursor - 1, y + above_ + 1, 2, t); else fill(d.cursor - 1, y + above_ + 1, 2, t, 3); }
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
D Words::kept;
std::string Words::keptAs;
}

int words(Fat& card) { return Words(card).run(); }
