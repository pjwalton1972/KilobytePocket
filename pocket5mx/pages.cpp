// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pages.h"
#include "outlines.h"
#include "picture.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace pages {
static void nothing() {}
void (*breathe)() = nothing;
namespace {
using D = Document;
constexpr int EM = 2048;

struct Look { uint8_t face = 0, style = 0; uint8_t marks = 0; int size = 220, rise = 0; int32_t colour = 0, behind = D::AUTO; const Outline* o = nullptr; };
int glyphOf(uint32_t c) {                            // in the order that ui::glyph has them
    if (c >= 32 && c < 127) return int(c - 32);
    if (c >= 160 && c < 256) return int(c - 160 + 95);
    static const uint16_t EXTRA[] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC};
    for (int i = 0; i < 9; i++) if (EXTRA[i] == c) return 191 + i;
    return 200;
}

struct Layout {
    const D& d;
    int number, many;
    const std::string& date;
    Taker* to;
    std::vector<uint8_t> faces;                      // of each of the document's fonts

    Layout(const D& doc, int n, int m, const std::string& t, Taker* k) : d(doc), number(n), many(m), date(t), to(k) { for (auto& f : d.fonts) faces.push_back(uint8_t(letters::faceOf(f.c_str()))); }

    struct Kept { uint32_t key = 0xFFFFFFFF; Look l; };
    Kept kept[32];
    const Look& look(int kind, uint16_t mark) {
        const uint32_t key = uint32_t(kind) << 16 | mark;
        Kept& k = kept[(mark ^ mark >> 6 ^ kind * 5) & 31];
        if (k.key == key) return k.l;
        k.key = key;
        const D::Ink i = d.inkIn(kind, mark);
        Look& l = k.l;
        l = {};
        l.marks = uint8_t(d.marksIn(kind, mark));
        l.face = faces[i.font]; l.style = l.marks & 3; l.size = i.size * 10;
        if (l.marks & D::RAISED) { l.rise = l.size * 35 / 100; l.size = l.size * 62 / 100; } else if (l.marks & D::LOWERED) { l.rise = -l.size * 14 / 100; l.size = l.size * 62 / 100; }
        l.colour = std::max<int32_t>(0, i.colour); l.behind = i.behind;
        l.o = &OUTLINES[l.face][l.style];
        return l;
    }
    std::string special(uint32_t c) const { return c == D::PAGE ? std::to_string(number) : c == D::PAGES ? std::to_string(many) : date; }
    // How wide a letter is, in 2048ths.
    int wide(uint32_t c, const Look& l) const {
        if (c >= D::PAGE && c <= D::DATE) { int w = 0; const std::string s = special(c); for (size_t i = 0; i < s.size();) w += l.o->wide[glyphOf(ui::next(s, i))] * l.size; return w; }
        return l.o->wide[glyphOf(c)] * l.size;
    }

    struct Edge { int left, first, right; };
    Edge edges(const D::Para& p, const D::Shape& s, int x0, int x1) const {
        Edge e;
        e.left = x0 + (p.list ? 720 + p.level * 360 : s.left);
        e.first = p.list ? e.left : e.left + s.first;
        e.right = std::max(e.left + 300, x1 - s.right);
        return e;
    }
    // Where a tab at x (in 2048ths) goes.
    int tab(const D::Para& p, const D::Shape& s, const Edge& e, int x0, size_t k, int x, char* leader = nullptr) {
        const D::Tab* t = nullptr;
        int at = 0;
        for (auto& o : d.tabs[s.tabs]) if ((x0 + o.at) * EM > x) { t = &o; at = x0 + o.at; break; }
        if (e.first < e.left && x < e.left * EM && (!t || at > e.left)) return e.left * EM;
        if (!t || at > e.right) return std::max(x0, x0 + (x / EM - x0 + 720) / 720 * 720) * EM;
        if (leader) *leader = t->leader;
        int w = 0;
        if (t->way != D::LEFT) {
            for (size_t n = 0; k < p.text.size() && n < 200 && p.text[k] != '\t' && p.text[k] != '\n' && !(t->way == D::BOTH && p.text[k] == '.'); n++) { const Look& l = look(p.kind, uint16_t(p.marks[k])); w += wide(ui::next(p.text, k), l); }
            if (t->way == D::CENTRE) w /= 2;
        }
        return std::max(x + 40 * EM, at * EM - w);
    }

    struct Line { uint32_t from, to, next; int up, tall, end; bool more; };         // end: where its last letter that isn't a space ends, in 2048ths
    Line line(const D::Para& p, const D::Shape& s, const Edge& e, int x0, uint32_t from) {
        const std::string_view t = p.text;
        const Look* l = &look(p.kind, from < t.size() ? uint16_t(p.marks[from]) : 0);
        int was = -1, x = (from ? e.left : e.first) * EM, up = 0, down = 0, spaceEnd = x, spaceUp = 0, spaceDown = 0, solid = x;
        auto tall = [&] { up = std::max(up, l->o->up * l->size / 1024 + l->rise); down = std::max(down, l->o->down * l->size / 1024 - l->rise); };
        tall();
        uint32_t space = 0;
        Line r{from, uint32_t(t.size()), uint32_t(t.size() + 1), 0, 0, 0, false};
        for (size_t k = from; k < t.size();) {
            const size_t here = k;
            const int upWas = up, downWas = down;
            if (const int m = uint16_t(p.marks[k]); m != was) { was = m; l = &look(p.kind, uint16_t(m)); tall(); }
            const uint32_t c = ui::next(t, k);
            if (c == '\n') { r.to = uint32_t(here); r.next = uint32_t(k); break; }
            const int end = c == '\t' ? tab(p, s, e, x0, k, x) : x + wide(c, *l);
            if (c == ' ') { if (solid != spaceEnd || !space) { spaceEnd = solid; } spaceUp = up; spaceDown = down; space = uint32_t(k); x = end; continue; }
            if (end > e.right * EM + EM / 2) {
                r.more = true;
                if (space > from) { r.to = r.next = space; solid = spaceEnd; up = spaceUp; down = spaceDown; }
                else if (here > from) { r.to = r.next = uint32_t(here); up = upWas; down = downWas; }
                else { r.to = r.next = uint32_t(k); solid = end; }
                break;
            }
            x = solid = end;
        }
        r.end = solid;
        r.tall = up + down;
        if (s.rule == 1) r.tall = s.line; else if (s.rule == 2) r.tall = std::max<int>(r.tall, s.line); else r.tall = r.tall * s.line / 240;
        r.tall = std::max(20, r.tall);
        r.up = up + r.tall - (up + down);
        return r;
    }

    void out(int x, int y, const Look& l, std::string_view t, int w, int stretch = 0) { to->words({x / EM, y, l.size, w / EM, stretch, l.face, l.style, l.colour, t}); }
    void draw(const D::Para& p, const D::Shape& s, const Edge& e, int x0, const Line& r, int y) {
        int x = (r.from ? e.left : e.first) * EM, stretch = 0;
        const int room = std::max(0, e.right * EM - r.end), start = x;
        const std::string_view t = p.text;
        if (s.align == D::CENTRE) x += room / 2; else if (s.align == D::RIGHT) x += room;
        else if (s.align == D::BOTH && r.more) {
            size_t end = r.to;
            while (end > r.from && t[end - 1] == ' ') end--;
            const auto spaces = std::count(t.begin() + r.from, t.begin() + long(end), ' ');
            if (spaces && t.substr(r.from, end - r.from).find('\t') == t.npos) stretch = room / int(spaces);
        }
        const int moved = x - start, base = y + r.up;
        for (size_t k = r.from; k < r.to;) {
            const uint16_t m = uint16_t(p.marks[k]);
            const Look l = look(p.kind, m);
            const size_t a = k;
            int w = 0;
            char leader = 0;
            size_t after = k;
            const uint32_t c = ui::next(t, after);
            std::string own;
            if (c == '\t') { w = tab(p, s, e, x0, after, x - moved, &leader) + moved - x; k = after; }
            else if (c >= D::PAGE && c <= D::DATE) { own = special(c); w = wide(c, l); k = after; }
            else while (k < r.to && uint16_t(p.marks[k]) == m && t[k] != '\t') { size_t n = k; const uint32_t q = ui::next(t, n); if (q >= D::PAGE && q <= D::DATE) break; w += wide(q, l) + (q == ' ' ? stretch : 0); k = n; }
            if (l.behind >= 0) to->box(x / EM, base - l.rise - l.o->up * l.size / 1024, w / EM, (l.o->up + l.o->down) * l.size / 1024, l.behind);
            if (c != '\t') out(x, base - l.rise, l, own.empty() ? t.substr(a, k - a) : std::string_view(own), w, stretch);
            else if (leader) for (int q = (x / EM / 60 + 1) * 60; q < (x + w) / EM - 40; q += leader == '_' ? 60 : 80) to->box(q, base - (leader == '-' ? l.size / 4 : 14), leader == '.' ? 14 : leader == '-' ? 40 : 60, leader == '.' ? 14 : 8, l.colour);
            const int thin = std::max(8, l.size / 18);
            // (Not under the spaces that hang over the end.)
            const int until = std::min((x + w) / EM, std::max(x / EM, (r.end + moved) / EM + (stretch ? e.right : 0)));
            if (l.marks & D::UNDER || d.inkOf(m).link) to->box(x / EM, base - l.rise + l.size / 10, std::max(0, std::min(until, e.right + 20) - x / EM), thin, l.colour);
            if (l.marks & D::STRUCK) to->box(x / EM, base - l.rise - l.size / 4, std::max(0, std::min(until, e.right + 20) - x / EM), thin, l.colour);
            x += w;
        }
    }
    void bullet(const std::vector<D::Para>& v, size_t n, const Edge& e, const Line& r, int y) {
        const D::Para& p = v[n];
        const Look l = look(p.kind, p.text.empty() ? 0 : uint16_t(p.marks[0] & ~D::MARKS));
        if (p.list == D::BULLET) { const int z = l.size / 5; if (p.level % 2) to->box(e.left - 340, y + r.up - l.size / 4, z * 2, std::max(10, z / 4), l.colour); else out((e.left - 360) * EM, y + r.up, l, "\u2022", l.o->wide[glyphOf(0x2022)] * l.size); return; }
        int k = 1;
        for (size_t i = n; i--;) { const D::Para& q = v[i]; if (!q.list || q.level < p.level || (q.level == p.level && q.list != p.list)) break; if (q.level == p.level) k++; }
        const std::string s = std::to_string(k) + ".";
        int w = 0;
        for (char c : s) w += l.o->wide[c - 32] * l.size;
        out((e.left - 360) * EM, y + r.up, l, s, w);
    }

    static int thick(const D::Side& s) { return s.line ? std::max(5, s.size * 5 / 2) : 0; }
    void side(const D::Side& s, int x, int y, int w, int h) {
        const int t = thick(s);
        const int32_t c = std::max<int32_t>(0, s.colour);
        const bool across = w > h;
        if (s.line == 2) { if (across) { to->box(x, y, w, t, c); to->box(x, y + t * 2, w, t, c); } else { to->box(x, y, t, h, c); to->box(x + t * 2, y, t, h, c); } return; }
        if (s.line < 3) { to->box(x, y, across ? w : t, across ? t : h, c); return; }
        const int on = s.line == 3 ? t : 80, each = s.line == 3 ? t * 2 : 120;
        for (int k = 0; k < (across ? w : h); k += each) to->box(across ? x + k : x, across ? y : y + k, across ? std::min(on, w - k) : t, across ? t : std::min(on, h - k), c);
    }

    int cell(const D::Cell& c, int x0, int x1, int y, bool ink) { return column(c.paras, x0 + 108, std::max(x0 + 200, x1 - 108), y, ink); }
    int rowTall(const D::Table& t, const std::vector<int>& x, size_t row) {
        int h = 240;
        each(t, x, row, [&](const D::Cell& c, int x0, int x1) { if (!c.joined) h = std::max(h, cell(c, x0, x1, 0, false)); });
        return h;
    }
    template <class F> static void each(const D::Table& t, const std::vector<int>& x, size_t row, F f) { size_t k = 0; for (auto& c : t.rows[row]) { const size_t e = std::min(k + c.span, x.size() - 1); f(c, x[std::min(k, x.size() - 1)], x[e]); k = e; } }
    std::vector<int> columnsOf(const D::Table& t, int x0, int x1) const {
        int all = 0;
        for (uint16_t w : t.widths) all += w;
        std::vector<int> x{x0};
        int at = 0;
        const int room = x1 - x0 + 216;
        for (uint16_t w : t.widths) { at += w; x.push_back(x0 + (all > room ? int(int64_t(at) * room / all) : at)); }
        return x;
    }
    void row(const D::Table& t, const std::vector<int>& x, size_t r, int y, int h) {
        each(t, x, r, [&](const D::Cell& c, int x0, int x1) {
            if (c.shade >= 0) to->box(x0, y, x1 - x0, h, c.shade);
            if (!c.joined) cell(c, x0, x1, y, true);
            if (!t.lines) return;
            if (!c.joined) to->box(x0, y, x1 - x0 + 10, 10, 0);
            to->box(x0, y, 10, h, 0); to->box(x1, y, 10, h, 0);
            if (r + 1 == t.rows.size()) to->box(x0, y + h, x1 - x0 + 10, 10, 0);
        });
    }
    static void size(const D::Picture& p, int room, int tall, int& w, int& h) {
        w = p.w; h = p.h;
        if (w > room) { h = int(int64_t(h) * room / w); w = room; }
        if (h > tall) { w = int(int64_t(w) * tall / h); h = tall; }
        w = std::max(20, w); h = std::max(20, h);
    }
    int along(const D::Shape& s, int x0, int x1, int w) const { return s.align == D::CENTRE ? x0 + (x1 - x0 - w) / 2 : s.align == D::RIGHT ? x1 - w : x0; }

    // Paragraphs one after another with no end to the page, for a cell or the top or bottom of a page. Where it ends.
    int column(const std::vector<D::Para>& v, int x0, int x1, int y, bool ink) {
        for (size_t n = 0; n < v.size(); n++) {
            const D::Para& p = v[n];
            const D::Shape s = d.shapeOf(p);
            const Edge e = edges(p, s, x0, x1);
            if (n) y += s.before;
            if (p.object) {
                if (p.object->isTable()) { const auto x = columnsOf(p.object->table, x0, x1); for (size_t r = 0; r < p.object->table.rows.size(); r++) { const int h = rowTall(p.object->table, x, r); if (ink) row(p.object->table, x, r, y, h); y += h; } }
                else { int w, h; size(p.object->picture, x1 - x0, 14000, w, h); if (ink) to->picture(p.object, along(s, x0, x1, w), y, w, h); y += h; }
            }
            for (uint32_t i = 0; i <= p.text.size();) {
                const Line r = line(p, s, e, x0, i);
                if (ink) { if (!i && p.list) bullet(v, n, e, r, y); draw(p, s, e, x0, r, y); }
                y += r.tall;
                i = r.next;
            }
            y += s.after;
        }
        return y;
    }

    Start page(Start at) {
        const D::Page& g = d.page;
        const int x0 = g.left, x1 = std::max(g.left + 400, g.w - g.right), top = g.top, bottom = std::max(top + 600, g.h - g.bottom);
        if (to) {
            if (!d.header.empty()) column(d.header, x0, x1, std::min(708, top / 2), true);
            if (!d.footer.empty()) { const int h = column(d.footer, x0, x1, 0, false); column(d.footer, x0, x1, std::max(bottom, g.h - std::min(708, g.bottom / 2) - h), true); }
        }
        int y = top;
        bool any = false;                            // whether there's something on it yet
        for (; at.p < int(d.paras.size()); at = {at.p + 1}) {
            const D::Para& p = d.paras[size_t(at.p)];
            const D::Shape s = d.shapeOf(p);
            const Edge e = edges(p, s, x0, x1);
            const bool fresh = !at.i && !at.row && !at.object;
            if (fresh && p.page && any) return at;
            const D::Border* b = s.border ? &d.borders[s.border] : nullptr;
            auto same = [&](int n) { return n >= 0 && n < int(d.paras.size()) && b && d.shapeOf(d.paras[size_t(n)]).border == s.border; };
            if (fresh && !at.p) y += s.before;
            if (fresh && any) {
                y += s.before;
                // What's to be kept together, or not left on its own at the bottom.
                if (s.keep && !p.object) {
                    int h = 0;
                    for (uint32_t i = 0; i <= p.text.size();) { const Line r = line(p, s, e, x0, i); h += r.tall; i = r.next; if (!(s.keep & 2) && h > 1000) break; }
                    if (s.keep & 1 && at.p + 1 < int(d.paras.size())) {
                        const D::Para& q = d.paras[size_t(at.p + 1)];
                        const D::Shape t = d.shapeOf(q);
                        h += s.after + t.before + line(q, t, edges(q, t, x0, x1), x0, 0).tall;
                    }
                    if (y + h > bottom && h < bottom - top) return at;
                }
            }
            if (p.object && !at.object) {
                if (p.object->isTable()) {
                    const D::Table& t = p.object->table;
                    const auto x = columnsOf(t, x0 - 108, x1);
                    for (; at.row < int(t.rows.size()); at.row++) {
                        const int h = rowTall(t, x, size_t(at.row));
                        if (y + h > bottom && any) return at;
                        if (to) { row(t, x, size_t(at.row), y, h); if (t.lines) to->box(x.front(), y, x.back() - x.front() + 10, 10, 0); if (t.lines && y + h * 2 > bottom) to->box(x.front(), y + h, x.back() - x.front() + 10, 10, 0); }
                        y += h; any = true;
                    }
                } else {
                    int w, h;
                    size(p.object->picture, x1 - x0, bottom - top, w, h);
                    if (y + h > bottom && any) return at;
                    if (to) to->picture(p.object, along(s, x0, x1, w), y, w, h);
                    y += h; any = true;
                }
                at.object = true; at.row = 0;
            }
            if (b && b->side[0].line && !at.i && !same(at.p - 1)) y += thick(b->side[0]) + b->side[0].space * 20;
            for (;;) {
                const Line r = line(p, s, e, x0, at.i);
                if (y + r.tall > bottom + 20 && any) return at;
                const bool first = !at.i, last = r.next > p.text.size();
                if (to) {
                    const int a = std::min(e.left, e.first) - 80, w = e.right + 80 - a;
                    if (s.shade >= 0) to->box(a, y, w, r.tall + (last && same(at.p + 1) ? s.after : 0), s.shade);
                    if (b) {
                        if (first && !same(at.p - 1)) side(b->side[0], a, y - thick(b->side[0]) - b->side[0].space * 20, w, 1);
                        side(b->side[1], a, y, 1, r.tall); side(b->side[3], a + w - thick(b->side[3]), y, 1, r.tall);
                        if (last && !same(at.p + 1)) side(b->side[2], a, y + r.tall + b->side[2].space * 20, w, 1);
                    }
                    if (first && p.list) bullet(d.paras, size_t(at.p), e, r, y);
                    draw(p, s, e, x0, r, y);
                }
                y += r.tall; any = true;
                at.i = r.next;
                if (last) break;
            }
            if (b && b->side[2].line && !same(at.p + 1)) y += thick(b->side[2]) + b->side[2].space * 20;
            y += s.after;
        }
        return at;
    }
};
}

Start lay(const Document& d, Start from, int number, int many, const std::string& date, Taker* to) { return Layout(d, number, many, date, to).page(from); }

std::vector<Start> starts(const Document& d) {
    std::vector<Start> l{{}};
    Layout o(d, 1, 1, "", nullptr);
    for (;;) {
        const Start n = o.page(l.back());
        if (n.p >= int(d.paras.size()) || n == l.back() || l.size() > 3000) return l;
        l.push_back(n);
        breathe();
    }
}

// ------------------------------------------------------------ PDF

namespace {
struct Pdf : Taker {
    std::string out = "%PDF-1.5\n%\xE2\xE3\xCF\xD3\n", page;
    std::vector<size_t> at;                          // where each thing in it starts
    int tall = 0;
    struct Face { bool used = false; uint8_t letters[26] = {}; } faces[4][4];
    std::vector<std::pair<std::shared_ptr<const D::Object>, int>> pictures;
    std::string names;                               // the pictures on this page

    int add(const std::string& s) { at.push_back(out.size()); out += std::to_string(at.size()) + " 0 obj\n" + s + "\nendobj\n"; return int(at.size()); }
    int stream(const std::string& more, std::string_view data) { at.push_back(out.size()); out += std::to_string(at.size()) + " 0 obj\n<<" + more + "/Length " + std::to_string(data.size()) + ">>stream\n"; out += data; out += "\nendstream\nendobj\n"; return int(at.size()); }
    int keep() { at.push_back(0); return int(at.size()); }           // a place for something that's written later
    void put(int n, const std::string& s) { at[size_t(n - 1)] = out.size(); out += std::to_string(n) + " 0 obj\n" + s + "\nendobj\n"; }

    static std::string num(int t) { std::string s = t < 0 ? "-" : ""; t = std::abs(t); s += std::to_string(t / 20); if (t % 20) { const int c = t % 20 * 5; s += '.'; s += char('0' + c / 10); if (c % 10) s += char('0' + c % 10); } return s; }
    static std::string colour(int32_t c) { std::string s; for (int i = 16; i >= 0; i -= 8) { const int v = (c >> i & 255) * 100 / 255; s += v == 100 ? "1 " : "0." + std::string(v < 10 ? "0" : "") + std::to_string(v) + " "; } return s + "rg "; }

    void words(const Words& w) override {
        Face& f = faces[w.face][w.style];
        f.used = true;
        page += "BT /F" + std::to_string(w.face * 4 + w.style) + " " + num(w.size) + " Tf " + colour(w.colour) + num(w.x) + " " + num(tall - w.y) + " Td [<";
        for (size_t i = 0; i < w.text.size();) {
            const uint32_t c = ui::next(w.text, i);
            const int g = glyphOf(c) + 1;
            f.letters[g / 8] = uint8_t(f.letters[g / 8] | 1 << (g & 7));
            for (int k = 12; k >= 0; k -= 4) page += "0123456789ABCDEF"[g >> k & 15];
            if (c == ' ' && w.stretch) page += "> " + std::to_string(-int(int64_t(w.stretch) * 1000 / 2048 / w.size)) + " <";
        }
        page += ">] TJ ET\n";
    }
    void box(int x, int y, int w, int h, int32_t c) override { if (w > 0 && h > 0) page += colour(c) + num(x) + " " + num(tall - y - h) + " " + num(w) + " " + num(h) + " re f\n"; }
    void picture(const std::shared_ptr<const D::Object>& o, int x, int y, int w, int h) override {
        size_t i = 0;
        while (i < pictures.size() && pictures[i].first != o) i++;
        if (i == pictures.size()) { const int n = image(o->picture); if (!n) return; pictures.push_back({o, n}); }
        const std::string n = "/I" + std::to_string(i);
        if (names.find(n + " ") == names.npos) names += n + " " + std::to_string(pictures[i].second) + " 0 R ";
        page += "q " + num(w) + " 0 0 " + num(h) + " " + num(x) + " " + num(tall - y - h) + " cm " + n + " Do Q\n";
    }

    static uint32_t big32(const std::string& s, size_t i) { return uint32_t(uint8_t(s[i])) << 24 | uint32_t(uint8_t(s[i + 1])) << 16 | uint32_t(uint8_t(s[i + 2])) << 8 | uint8_t(s[i + 3]); }
    int image(const D::Picture& p) {
        int w = 0, h = 0;
        const std::string& f = p.data;
        if (!picture::size(f, w, h)) return 0;
        std::string s = "/Type/XObject/Subtype/Image";
        auto shape = [&](int a, int b, int bits) { s += "/Width " + std::to_string(a) + "/Height " + std::to_string(b) + "/BitsPerComponent " + std::to_string(bits); };
        if (f[0] == '\xFF') {
            // As it is, if it has one part or three.
            int parts = 0;
            for (size_t i = 2; i + 9 < f.size() && f[i] == '\xFF';) { const int m = uint8_t(f[i + 1]); if (m >= 0xC0 && m <= 0xC2) { parts = f[i + 9]; break; } i += 2 + (size_t(uint8_t(f[i + 2])) << 8 | uint8_t(f[i + 3])); }
            if (parts == 1 || parts == 3) { shape(w, h, 8); return stream(s + (parts == 1 ? "/ColorSpace/DeviceGray" : "/ColorSpace/DeviceRGB") + "/Filter/DCTDecode", f); }
        } else {
            const int depth = f[24], kind = f[25];
            if (!f[28] && (kind == 0 || kind == 2 || kind == 3)) {          // a PDF can take these as they are too
                std::string data, colours;
                bool clear = false;
                for (size_t i = 8; i + 12 <= f.size();) { const size_t n = big32(f, i); if (n > f.size() - i - 12) break; if (!f.compare(i + 4, 4, "IDAT")) data.append(f, i + 8, n); else if (!f.compare(i + 4, 4, "PLTE")) colours = f.substr(i + 8, n); else if (!f.compare(i + 4, 4, "tRNS")) clear = true; i += n + 12; }
                if (!clear && (kind != 3 || !colours.empty())) {
                    shape(w, h, depth);
                    if (kind == 3) { s += "/ColorSpace[/Indexed/DeviceRGB " + std::to_string(colours.size() / 3 - 1) + "<"; for (char c : colours) { s += "0123456789ABCDEF"[uint8_t(c) >> 4]; s += "0123456789ABCDEF"[c & 15]; } s += ">]"; } else s += kind ? "/ColorSpace/DeviceRGB" : "/ColorSpace/DeviceGray";
                    return stream(s + "/Filter/FlateDecode/DecodeParms<</Predictor 15/Colors " + (kind == 2 ? "3" : "1") + "/BitsPerComponent " + std::to_string(depth) + "/Columns " + std::to_string(w) + ">>", data);
                }
            }
        }
        picture::Grey g;
        if (!picture::read(f, 600, 600, g)) return 0;
        shape(g.w, g.h, 8);
        return stream(s + "/ColorSpace/DeviceGray", {reinterpret_cast<const char*>(g.dots.data()), g.dots.size()});
    }

    // A TrueType font with the letters that are used, made from their shapes, which are in 1024ths.
    int font(int face, int style) {
        const Outline& o = OUTLINES[face][style];
        const Face& f = faces[face][style];
        auto b16 = [](std::string& s, int v) { s += char(v >> 8); s += char(v); };
        auto b32 = [&](std::string& s, uint32_t v) { b16(s, int(v >> 16)); b16(s, int(v & 0xFFFF)); };
        std::string glyf, loca, hmtx, widths, codes;
        int n = 0, mostPoints = 0, mostParts = 0;
        b32(loca, 0); b32(loca, 0); b16(hmtx, 512); b16(hmtx, 0);  // the first's for what isn't there
        for (int g = 1; g < 202; g++) {
            b16(hmtx, o.wide[g - 1] / 2);
            int left = 0;
            if (f.letters[g / 8] >> (g & 7) & 1) {
                const uint8_t* p = o.bits + o.at[g - 1];
                auto number = [&] { int v = *p++; if (v & 128) v = (v & 127) << 8 | *p++; return v; };
                auto back = [](int v) { return v & 1 ? -(v + 1) / 2 : v / 2; };
                std::string ends, flags, xs, ys;
                const int parts = *p++;
                int x = 0, y = 0, x0 = 32767, y0 = 32767, x1 = -32768, y1 = -32768, points = 0;
                for (int k = parts; k--;) {
                    for (int m = number(); m--; points++) { const int a = number(), dx = back(a >> 1), dy = back(number()); x += dx; y += dy; flags += char(a & 1); b16(xs, dx); b16(ys, dy); x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
                    b16(ends, points - 1);
                }
                if (parts) {
                    b16(glyf, parts); b16(glyf, x0); b16(glyf, y0); b16(glyf, x1); b16(glyf, y1);
                    glyf += ends; b16(glyf, 0); glyf += flags; glyf += xs; glyf += ys;
                    while (glyf.size() & 3) glyf += '\0';
                    left = x0;
                    mostPoints = std::max(mostPoints, points); mostParts = std::max(mostParts, parts);
                }
                const uint32_t c = codeOf(g - 1);
                char t[40];
                snprintf(t, sizeof t, "<%04X> <%04X>\n", g, unsigned(c));
                codes += t; n++;
                widths += std::to_string(g) + "[" + std::to_string(o.wide[g - 1] * 1000 / 2048) + "]";
            }
            b16(hmtx, left);
            b32(loca, uint32_t(glyf.size()));
        }
        std::string head, hhea, maxp;
        b32(head, 0x10000); b32(head, 0x10000); b32(head, 0); b32(head, 0x5F0F3CF5); b16(head, 3); b16(head, 1024); b32(head, 0); b32(head, 0); b32(head, 0); b32(head, 0); b16(head, -300); b16(head, -o.down); b16(head, 1400); b16(head, o.up); b16(head, style); b16(head, 8); b16(head, 2); b16(head, 1); b16(head, 0);
        b32(hhea, 0x10000); b16(hhea, o.up); b16(hhea, -o.down); b16(hhea, 0); b16(hhea, 1400); for (int i = 0; i < 3; i++) b16(hhea, 0); b16(hhea, 1); for (int i = 0; i < 7; i++) b16(hhea, 0); b16(hhea, 202);
        b32(maxp, 0x10000); b16(maxp, 202); b16(maxp, mostPoints); b16(maxp, mostParts); b16(maxp, 0); b16(maxp, 0); b16(maxp, 1); for (int i = 0; i < 8; i++) b16(maxp, 0);
        const std::pair<const char*, const std::string*> TABLES[] = {{"glyf", &glyf}, {"head", &head}, {"hhea", &hhea}, {"hmtx", &hmtx}, {"loca", &loca}, {"maxp", &maxp}};
        std::string ttf;
        b32(ttf, 0x10000); b16(ttf, 6); b16(ttf, 64); b16(ttf, 2); b16(ttf, 32);
        uint32_t where = 12 + 6 * 16;
        for (auto& [name, data] : TABLES) {
            uint32_t sum = 0;
            for (size_t i = 0; i < data->size(); i++) sum += uint32_t(uint8_t((*data)[i])) << (24 - (i & 3) * 8);
            ttf += name; b32(ttf, sum); b32(ttf, where); b32(ttf, uint32_t(data->size()));
            where += uint32_t((data->size() + 3) & ~size_t(3));
        }
        for (auto& [name, data] : TABLES) { ttf += *data; while (ttf.size() & 3) ttf += '\0'; }
        static const char* const NAMES[] = {"PocketSans", "PocketArialLike", "PocketTimesLike", "PocketCourierLike"};
        static const char* const STYLES[] = {"", "-Bold", "-Italic", "-BoldItalic"};
        const std::string name = std::string("PKTAAA+") + NAMES[face] + STYLES[style];
        const int file = stream("/Length1 " + std::to_string(ttf.size()), ttf);
        auto k = [](int v) { return std::to_string(v * 1000 / 1024); };
        const int about = add("<</Type/FontDescriptor/FontName/" + name + "/Flags " + std::to_string(4 | (face == 3 ? 1 : 0) | (face == 2 ? 2 : 0) | (style & 2 ? 64 : 0)) + "/FontBBox[-300 -300 1400 1100]/ItalicAngle " + (style & 2 ? "-12" : "0") + "/Ascent " + k(o.up) + "/Descent -" + k(o.down) + "/CapHeight " + k(o.cap) + "/StemV " + (style & 1 ? "140" : "80") + "/FontFile2 " + std::to_string(file) + " 0 R>>");
        const int cid = add("<</Type/Font/Subtype/CIDFontType2/BaseFont/" + name + "/CIDSystemInfo<</Registry(Adobe)/Ordering(Identity)/Supplement 0>>/FontDescriptor " + std::to_string(about) + " 0 R/CIDToGIDMap/Identity/DW 500/W[" + widths + "]>>");
        // What each letter is, so that words can be found and copied. (No more than 100 at a time.)
        std::string map = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapName /P def /CMapType 2 def 1 begincodespacerange <0000> <FFFF> endcodespacerange\n";
        for (size_t i = 0; i < codes.size();) { const int m = std::min(n, 100); size_t e = i; for (int q = 0; q < m; q++) e = codes.find('\n', e) + 1; map += std::to_string(m) + " beginbfchar\n" + codes.substr(i, e - i) + "endbfchar\n"; i = e; n -= m; }
        const int uni = stream("", map + "endcmap end end");
        return add("<</Type/Font/Subtype/Type0/BaseFont/" + name + "/Encoding/Identity-H/DescendantFonts[" + std::to_string(cid) + " 0 R]/ToUnicode " + std::to_string(uni) + " 0 R>>");
    }
    static uint32_t codeOf(int g) { static const uint16_t EXTRA[] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x25A1}; return g < 95 ? uint32_t(g + 32) : g < 191 ? uint32_t(g - 95 + 160) : EXTRA[g - 191]; }
};
}

int wide(int face, int style, std::string_view s) { int w = 0; const Outline& o = OUTLINES[face][style]; for (size_t i = 0; i < s.size();) w += o.wide[glyphOf(ui::next(s, i))]; return w; }

std::string pdf(const Document& d, const std::string& title, const std::string& date) {
    struct Of : Source {
        const Document& d; const std::string& date; std::vector<Start> s;
        Of(const Document& q, const std::string& t) : d(q), date(t), s(starts(q)) { w = d.page.w; h = d.page.h; }
        int count() const override { return int(s.size()); }
        void page(int i, Taker& to) const override { lay(d, s[size_t(i)], i + 1, int(s.size()), date, &to); }
    };
    return pdf(Of(d, date), title);
}

std::string pdf(const Source& d, const std::string& title) {
    Pdf p;
    p.tall = d.h;
    const int many = d.count();
    // Room for it all at once, as making room bit by bit takes three times as much.
    constexpr size_t MOST = 1048576;
    if (many > 4) { void* room = malloc(MOST + 1000); if (!room) return ""; free(room); p.out.reserve(MOST); }
    const int tree = p.keep(), what = p.keep();
    std::string kids;
    for (int i = 0; i < many; i++) {
        p.page.clear(); p.names.clear();
        d.page(i, p);
        const int c = p.stream("", p.page);
        kids += std::to_string(p.add("<</Type/Page/Parent " + std::to_string(tree) + " 0 R/MediaBox[0 0 " + Pdf::num(d.w) + " " + Pdf::num(d.h) + "]/Contents " + std::to_string(c) + " 0 R/Resources<</Font " + std::to_string(what) + " 0 R" + (p.names.empty() ? "" : "/XObject<<" + p.names + ">>") + ">>>>")) + " 0 R ";
        breathe();
        if (p.out.size() > MOST - 40000) return "";       // (nothing that big goes on the card)
    }
    std::string fonts = "<<";
    for (int f = 0; f < 4; f++) for (int k = 0; k < 4; k++) if (p.faces[f][k].used) { const int n = p.font(f, k); fonts += "/F" + std::to_string(f * 4 + k) + " " + std::to_string(n) + " 0 R"; breathe(); }
    p.put(what, fonts + ">>");
    p.put(tree, "<</Type/Pages/Kids[" + kids + "]/Count " + std::to_string(many) + ">>");
    std::string t = "<FEFF";
    for (size_t i = 0; i < title.size();) { const uint32_t c = ui::next(title, i); char b[12]; snprintf(b, sizeof b, "%04X", unsigned(c > 0xFFFF ? 0xFFFD : c)); t += b; }
    const int info = p.add("<</Title " + t + ">/Producer(Kilobyte Pocket)>>"), root = p.add("<</Type/Catalog/Pages " + std::to_string(tree) + " 0 R>>");
    const size_t where = p.out.size();
    p.out += "xref\n0 " + std::to_string(p.at.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t a : p.at) { char b[24]; snprintf(b, sizeof b, "%010u 00000 n \n", unsigned(a)); p.out += b; }
    p.out += "trailer<</Size " + std::to_string(p.at.size() + 1) + "/Root " + std::to_string(root) + " 0 R/Info " + std::to_string(info) + " 0 R>>\nstartxref\n" + std::to_string(where) + "\n%%EOF\n";
    return std::move(p.out);
}
}
