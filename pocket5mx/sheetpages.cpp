// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sheetpages.h"
#include "graph.h"
#include "hardware.h"
#include "outlines.h"
#include "picture.h"
#include "ui.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using B = Book;
constexpr int DOT = 15, PAD = 40, HEADS = 480, HEAD = 260;                       // a 96th of an inch, in 20ths of a point
int faceOf(const B& b, const B::Look& l) { return letters::faceOf((l.face ? B::faces[l.face] : b.usualFace).c_str()); }
int sizeOf(const B& b, const B::Look& l) { return (l.size ? l.size : b.usualSize) * 10; }
}

int SheetPages::wide(int c) const { auto i = t.widths.find(c); return ((i == t.widths.end() ? B::USUAL_WIDTH : i->second) * 111 / 10 + 8 * DOT) * b.usualSize / 22; }

SheetPages::SheetPages(const Book& book, int table, std::string n, std::string d, bool graphs) : b(book), t(book.tables[size_t(table)]), name(std::move(n)), date(std::move(d)) {
    const B::Paper& p = t.paper;
    w = p.wide ? p.h : p.w; h = p.wide ? p.w : p.h;
    left = p.left; top = p.top;
    room = std::max(1000, w - p.left - p.right);
    int height = std::max(1500, h - p.top - p.bottom), nr, nc;
    // As far as there's anything to see.
    nr = nc = 0;
    for (auto& [k, c] : t.cells) if (c.type != B::EMPTY || c.look.shade || c.look.lines) { nr = std::max(nr, B::rowOf(k) + 1); nc = std::max(nc, B::columnOf(k) + 1); }
    tall.assign(size_t(nr), uint16_t(b.usualSize * 10 * 300 / 220));
    for (auto& [k, c] : t.cells) if (c.look.size && B::rowOf(k) < nr) { uint16_t& v = tall[size_t(B::rowOf(k))]; v = std::max(v, uint16_t(c.look.size * 10 * 300 / 220)); }
    // Words at the end that go on past the last column want room too, but not a page of their own.
    const int heads = p.heads ? HEADS : 0, head = p.heads ? HEAD : 0;
    int all = heads;
    for (int c = 0; c < nc; c++) all += wide(c);
    if (p.fit && all > room) { scale = std::max(200, int(int64_t(room) * 1024 / all)); while (scale > 200 && sized(all) > room) scale--; }
    const int across = int(int64_t(room) * 1024 / scale) - heads, down = int(int64_t(height) * 1024 / scale) - head;
    // What stays in sight is on every page.
    const int still = std::min(t.stillRows, nr), side = std::min(t.stillColumns, nc);
    int stillTall = 0, stillWide = 0;
    for (int r = 0; r < still; r++) stillTall += tall[size_t(r)];
    for (int c = 0; c < side; c++) stillWide += wide(c);
    auto cut = [](int n, int first, int space, int again, auto size, std::vector<Piece>& o) {
        if (again > space / 2) again = 0;
        int at = 0, used = 0;
        for (int i = 0; i < n; i++) {
            const int s = size(i);
            if (used + s > space && i > at) { o.push_back({at, i}); at = i; used = i >= first ? again : 0; }
            used += s;
        }
        if (n > at) o.push_back({at, n});
    };
    if (nr && nc) { cut(nr, still, down, stillTall, [&](int r) { return int(tall[size_t(r)]); }, rows); cut(nc, side, across, stillWide, [&](int c) { return wide(c); }, columns); }
    if (graphs) {
        // Each is drawn somewhere other than the screen.
        std::vector<uint8_t> dots(hw::LINE * hw::HEIGHT + 64);
        uint8_t* const was = hw::screen;
        for (auto& g : t.graphs) {
            std::fill(dots.begin(), dots.end(), uint8_t(0));
            hw::screen = dots.data();
            graph::draw(b, table, g, 0, 0, ui::W, 216);
            hw::screen = was;
            auto o = std::make_shared<Document::Object>();
            o->picture.data = picture::png(dots.data(), ui::W, 216, hw::LINE);
            o->picture.kind = "png";
            pictures.push_back(std::move(o));
            pages::breathe();
        }
    }
    if (rows.empty() && pictures.empty()) { rows.push_back({0, 0}); columns.push_back({0, 0}); }
}

void SheetPages::edge(const std::string& all, int y, int number, pages::Taker& to) const {
    if (all.empty()) return;
    const int face = letters::faceOf(b.usualFace.c_str());
    for (char side : {'L', 'C', 'R'}) {
        const std::string from = B::partOf(all, side);
        std::string s;
        for (size_t i = 0; i < from.size(); i++) {
            if (from[i] != '&' || i + 1 == from.size()) { if (from[i] != '\n') s += from[i]; else s += ' '; continue; }
            switch (from[++i]) { case 'P': s += std::to_string(number); break; case 'N': s += std::to_string(count()); break; case 'D': s += date; break; case 'A': s += t.name; break; case 'F': s += name; break; default: s += '&'; }
        }
        if (s.empty()) continue;
        const int wd = pages::wide(face, 0, s) * 200 / 2048;
        to.words({side == 'L' ? left : side == 'C' ? left + (room - wd) / 2 : left + room - wd, y, 200, wd, 0, uint8_t(face), 0, 0, s});
    }
}

void SheetPages::page(int i, pages::Taker& to) const {
    edge(t.paper.over, std::max(500, std::min(600, t.paper.top - 200)), i + 1, to);
    edge(t.paper.under, h - std::max(300, std::min(480, t.paper.bottom - 300)), i + 1, to);
    const int tables = int(rows.size() * columns.size());
    if (i >= tables) {
        const int ph = room * 216 / 640, each = std::min(ph, (h - t.paper.top - t.paper.bottom) / 2 - 200), pw = each * 640 / 216;
        for (int k = 0; k < 2; k++) if (const size_t n = size_t((i - tables) * 2 + k); n < pictures.size()) to.picture(pictures[n], left + (room - pw) / 2, top + k * (each + 400), pw, each);
        return;
    }
    const Piece &down = rows[size_t(i) % rows.size()], &along = columns[size_t(i) / rows.size()];
    const bool heads = t.paper.heads;
    // Which rows and columns are on it, and where.
    struct Line { int n, at, size; };
    std::vector<Line> rs, cs;
    int x = heads ? HEADS : 0, y = heads ? HEAD : 0;
    auto row = [&](int r) { rs.push_back({r, y, tall[size_t(r)]}); y += tall[size_t(r)]; };
    auto column = [&](int c) { const int s = wide(c); cs.push_back({c, x, s}); x += s; };
    int again = 0;
    for (int r = 0; r < t.stillRows && r < int(tall.size()); r++) again += tall[size_t(r)];
    if (down.from >= t.stillRows && again * 2 < h - t.paper.top - t.paper.bottom) for (int r = 0; r < t.stillRows; r++) row(r);
    for (int r = down.from; r < down.to; r++) row(r);
    again = 0;
    for (int c = 0; c < t.stillColumns; c++) again += wide(c);
    if (along.from >= t.stillColumns && again * 2 < room) for (int c = 0; c < t.stillColumns; c++) column(c);
    for (int c = along.from; c < along.to; c++) column(c);
    if (rs.empty() || cs.empty()) return;

    auto X = [&](int v) { return left + sized(v); };
    auto Y = [&](int v) { return top + sized(v); };
    auto box = [&](int x0, int y0, int x1, int y1, int32_t c) { if (x1 > x0 && y1 > y0) to.box(x0, y0, x1 - x0, y1 - y0, c); };
    auto write = [&](std::string_view s, int face, int style, int size, int32_t colour, int x0, int base, int wd) { to.words({x0, base, size, wd, 0, uint8_t(face), uint8_t(style), colour, s}); };
    if (heads) {
        box(X(0), Y(0), X(x), Y(HEAD), 0xE8E8E8); box(X(0), Y(0), X(HEADS), Y(y), 0xE8E8E8);
        const int size = std::max(40, sized(170));
        for (auto& c : cs) { const std::string s = B::columnName(c.n); const int wd = pages::wide(0, 0, s) * size / 2048; write(s, 0, 0, size, 0, X(c.at + c.size / 2) - wd / 2, Y(195), wd); }
        for (auto& r : rs) { const std::string s = std::to_string(r.n + 1); const int wd = pages::wide(0, 0, s) * size / 2048; write(s, 0, 0, size, 0, X(HEADS - 60) - wd, Y(r.at + r.size) - sized(70), wd); }
    }
    std::vector<const B::Cell*> cells(cs.size());
    int done = 0;
    for (auto& r : rs) for (auto& c : cs) if (const B::Cell* q = t.at(r.n, c.n); q && q->look.shade) box(X(c.at), Y(r.at), X(c.at + c.size), Y(r.at + r.size), B::colours[q->look.shade]);
    if (t.paper.grid || heads) {
        for (auto& r : rs) box(X(0), Y(r.at + r.size), X(x) + 5, Y(r.at + r.size) + 5, 0x808080);
        for (auto& c : cs) box(X(c.at + c.size), Y(0), X(c.at + c.size) + 5, Y(y), 0x808080);
        box(X(heads ? HEADS : 0), Y(0), X(heads ? HEADS : 0) + 5, Y(y), 0x808080); box(X(0), Y(heads ? HEAD : 0), X(x), Y(heads ? HEAD : 0) + 5, 0x808080);
    }
    for (auto& r : rs) {
        for (size_t k = 0; k < cs.size(); k++) cells[k] = t.at(r.n, cs[k].n);
        for (size_t k = 0; k < cs.size(); k++) {
            const B::Cell* c = cells[k];
            const int x0 = X(cs[k].at), x1 = X(cs[k].at + cs[k].size), y0 = Y(r.at), y1 = Y(r.at + r.size);
            if (!c) continue;
            if (!(++done & 63)) pages::breathe();
            for (int s = 0; s < 4; s++) if (const int l = c->look.lines >> s * 2 & 3) {
                const int th = l == 2 ? 30 : 12;
                auto one = [&](int off) { if (s == 0) box(x0 - 6, y0 + off, x1 + 6, y0 + off + th, 0); else if (s == 1) box(x0 + off, y0, x0 + off + th, y1, 0); else if (s == 2) box(x0 - 6, y1 + off, x1 + 6, y1 + off + th, 0); else box(x1 + off, y0, x1 + off + th, y1, 0); };
                if (l == 3) { one(-24); one(12); } else one(-th / 2);
            }
            if (c->type == B::EMPTY) continue;
            const int face = faceOf(b, c->look), style = (c->look.bold ? 1 : 0) | (c->look.slope ? 2 : 0), size = std::max(20, sized(sizeOf(b, c->look))), pad = sized(PAD);
            std::string s = b.show(*c);
            if (s.empty()) continue;
            const bool words = c->type == B::WORDS;
            const int a = c->look.align ? c->look.align : words ? int(B::LEFT) : c->type == B::NUMBER ? int(B::RIGHT) : int(B::CENTRE);
            int wd = int(int64_t(pages::wide(face, style, s)) * size / 2048), fit = x1 - x0 - pad * 2, at = x0 + pad;
            if (wd > fit && c->type == B::NUMBER) {
                if (c->look.format == B::PLAIN) for (int q = 9; q > 1; q--) { char f[48]; snprintf(f, sizeof f, "%.*g", q, c->n); s = f; wd = int(int64_t(pages::wide(face, style, s)) * size / 2048); if (wd <= fit) break; }
                if (wd > fit) { const int each = std::max(1, int(int64_t(pages::wide(face, style, "#")) * size / 2048)); s.assign(size_t(std::max(1, fit / each)), '#'); wd = int(s.size()) * each; }
            }
            if (wd <= fit) at = a == B::RIGHT ? x1 - pad - wd : a == B::CENTRE ? (x0 + x1 - wd) / 2 : at;
            else {
                // On over what's empty beside it, and then no further.
                int stop = x1;
                if (words) for (size_t m = k + 1; m <= cs.size() && at + wd > stop - pad; m++) { if (m == cs.size()) { stop = std::max(stop, left + room); break; } if (cells[m] && cells[m]->type != B::EMPTY) break; stop = X(cs[m].at + cs[m].size); }
                while (!s.empty() && at + wd > stop) { s.resize(ui::before(s, s.size())); wd = int(int64_t(pages::wide(face, style, s)) * size / 2048); }
            }
            const int base = y1 - size * 27 / 100;
            const int32_t ink = std::max<int32_t>(0, B::colours[c->look.ink]);
            write(s, face, style, size, ink, at, base, wd);
            if (c->look.under) box(at, base + size / 12, at + wd, base + size / 12 + std::max(8, size / 18), ink);
        }
    }
}
