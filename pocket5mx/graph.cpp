// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "graph.h"
#include "hardware.h"
#include "ui.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
using namespace ui;

namespace graph {
const char* const KINDS[] = {"Columns", "Bars across", "Lines", "Areas", "Pie", "Points"};
namespace {
using B = Book;
using G = Book::Graph;
constexpr int LETTERS = 18;                          // a line of small ones

inline void dot(int x, int y, int shade) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    uint8_t& p = hw::screen[y * hw::LINE + x / 4];
    const int s = (x & 3) * 2;
    p = uint8_t((p & ~(3 << s)) | shade << s);
}
inline void darken(int x, int y, int shade) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    uint8_t& p = hw::screen[y * hw::LINE + x / 4];
    const int s = (x & 3) * 2;
    if ((p >> s & 3) < shade) p = uint8_t((p & ~(3 << s)) | shade << s);
}
// The patterns, so that those next to each other are easy to tell apart.
inline int tone(int k, int x, int y) {
    switch (k & 7) {
        case 0: return 3;
        case 1: return 1;
        case 2: return (x + y) % 5 < 2 ? 3 : 0;
        case 3: return 2;
        case 4: return 0;
        case 5: return (x - y + 1000) % 6 < 1 ? 3 : 1;
        case 6: return y % 4 < 1 ? 3 : 0;
        default: return x % 4 < 2 && y % 4 < 2 ? 2 : 0;
    }
}
void block(int x, int y, int w, int h, int k) {
    if (w <= 0 || h <= 0) return;
    k &= 7;
    if (k == 0 || k == 1 || k == 3 || k == 4) fill(x, y, w, h, tone(k, 0, 0));
    else for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) dot(i, j, tone(k, i, j));
    if (w > 2 && h > 1) frame(x, y, w, h, 3); else if (k == 4 || k == 1) fill(x, y, w, h, 2);
}

struct P { float x, y; };
// thick: in dots. on and off: how long its dashes are and what's between.
void line(P a, P b, float thick, int shade, int on = 0, int off = 0, int* gone = nullptr) {
    const bool steep = std::fabs(b.y - a.y) > std::fabs(b.x - a.x);
    if (steep) { std::swap(a.x, a.y); std::swap(b.x, b.y); }
    if (a.x > b.x) std::swap(a, b);
    const float run = b.x - a.x, slope = run > 0.01f ? (b.y - a.y) / run : 0;
    // In 256ths from here, as it's a dot at a time.
    const int half = int(thick * std::sqrt(1 + slope * slope) * 128), step = int(slope * 65536);
    const int x0 = int(std::floor(a.x + 0.5f)), x1 = int(std::floor(b.x + 0.5f));
    int64_t y = int64_t((a.y + (float(x0) - a.x) * slope) * 65536);
    int n = gone ? *gone : 0;
    for (int x = x0; x <= x1; x++, y += step, n++) {
        if (on && n % (on + off) >= on) continue;
        const int c = int(y >> 8) + 128, top = c - half, bottom = c + half;
        for (int j = top >> 8; j <= (bottom - 1) >> 8; j++) {
            const int cover = std::min(bottom, (j + 1) << 8) - std::max(top, j << 8), s = (cover * shade + 100) >> 8;
            if (s > 0) steep ? darken(j, x, s) : darken(x, j, s);
        }
    }
    if (gone) *gone = n;
}
struct Pen { float thick; int shade, on, off; };
constexpr Pen PENS[6] = {{2.2f, 3, 0, 0}, {2.4f, 2, 0, 0}, {2, 3, 6, 4}, {1.2f, 3, 0, 0}, {2.4f, 2, 6, 3}, {2, 3, 2, 3}};
void stroke(P a, P b, int k, int* gone = nullptr) { const Pen& p = PENS[k % 6]; line(a, b, p.thick, p.shade, p.on, p.off, gone); }
void mark(int x, int y, int k) {
    static const char* const SHAPES[4][7] = {{"..###..", ".#####.", "#######", "#######", "#######", ".#####.", "..###.."}, {"#######", "#ooooo#", "#ooooo#", "#ooooo#", "#ooooo#", "#ooooo#", "#######"}, {"...#...", "..###..", "..###..", ".#####.", ".#####.", "#######", "#######"}, {"...#...", "..#o#..", ".#ooo#.", "#ooooo#", ".#ooo#.", "..#o#..", "...#..."}};
    for (int j = 0; j < 7; j++) for (int i = 0; i < 7; i++) if (const char c = SHAPES[k & 3][j][i]; c != '.') dot(x + i - 3, y + j - 3, c == '#' ? 3 : 0);
}

double sane(double v) { return std::fabs(v) > 1e100 ? NAN : std::fabs(v) < 1e-100 ? 0 : v; }        // so that nothing below can get out of hand

struct Data { std::vector<double> n; std::string name; };
struct Scale {
    double least = 0, most = 1, step = 1;
    int from = 0, size = 1;                          // where it begins on the screen, and how far it goes: back, if that's below 0
    float at(double v) const { return float(from + (v - least) / (most - least) * size); }
    void choose(double lo, double hi, int gaps, bool nought) {
        if (!(lo <= hi)) { lo = 0; hi = 1; }
        if (nought) { lo = std::min(lo, 0.0); hi = std::max(hi, 0.0); }
        else if (lo > 0 && lo < hi * 5 / 6) lo = 0; else if (hi < 0 && hi > lo * 5 / 6) hi = 0;
        if (hi - lo < 1e-12 * std::max(1.0, std::fabs(hi))) { if (hi == 0) hi = 1; else if (lo > 0) nought ? lo = 0 : (lo -= std::fabs(lo) * 0.1, hi += std::fabs(hi) * 0.1); else { hi = nought ? 0 : hi + std::fabs(hi) * 0.1; lo -= std::fabs(lo) * 0.1; } }
        step = nice((hi - lo) / std::max(1, gaps));
        least = std::floor(lo / step + 1e-9) * step; most = std::ceil(hi / step - 1e-9) * step;
        if (most <= least) most = least + step;
    }
    static double nice(double x) { const double p = std::pow(10.0, std::floor(std::log10(x))), m = x / p; return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 2.5001 ? 2.5 : m <= 5.0001 ? 5 : 10) * p; }
    void set(double lo, double hi, int gaps) {       // what someone's asked for
        if (lo != lo && hi != hi) return;
        double a = lo == lo ? lo : least, b = hi == hi ? hi : most;
        if (!(a < b)) return;
        least = a; most = b; step = nice((b - a) / std::max(1, gaps));
    }
    template <class F> void each(F f) const { const double first = std::ceil(least / step - 1e-9); for (int i = 0; i < 60; i++) { double v = (first + i) * step; if (v > most + step * 1e-6) break; if (std::fabs(v) < step * 1e-9) v = 0; f(v); } }
};

struct Drawing {
    const B& b; int t; const G& g;
    std::vector<Data> data;
    std::vector<std::string> labels;
    std::vector<double> along;                       // for points
    B::Look look, under;                             // how its numbers are written
    int n = 0;

    Drawing(const B& book, int table, const G& graph) : b(book), t(table), g(graph) {
        bool looked = false;
        for (auto& s : g.series) {
            Data d;
            B::Range r;
            if (b.range(t, s.values, r)) {
                const int m = std::min(r.size(), 2000);
                d.n.reserve(size_t(m));
                for (int i = 0; i < m; i++) { const B::Cell* c = b.in(r, i); const bool is = c && c->type == B::NUMBER && std::isfinite(c->n); d.n.push_back(is ? sane(c->n) : NAN); if (is && !looked) { looked = true; look = c->look; } }
                n = std::max(n, m);
            }
            d.name = b.wordsOf(t, s.name);
            data.push_back(std::move(d));
            if (g.kind == G::PIE) break;
        }
        B::Range r;
        if (!g.series.empty() && b.range(t, g.series[0].labels, r)) {
            const int across = r.c1 - r.c0 + 1, down = r.r1 - r.r0 + 1;
            const bool layers = across > 1 && down >= n && n > 1 && r.size() > n;             // two or more columns of them
            for (int i = 0; i < n; i++) {
                const B::Cell* c = layers ? b.tables[size_t(r.t)].at(r.r0 + i, r.c1) : i < r.size() ? b.in(r, i) : nullptr;
                const bool is = c && c->type != B::EMPTY;
                if (g.kind == G::POINTS) { along.push_back(is && c->type == B::NUMBER ? sane(c->n) : is ? i + 1 : NAN); if (is && !i) under = c->look; }
                else labels.push_back(is ? b.show(*c) : "");
            }
        } else for (int i = 0; i < n; i++) { if (g.kind == G::POINTS) along.push_back(i + 1); else labels.push_back(std::to_string(i + 1)); }
        if (g.kind == G::POINTS && n && along.size() == size_t(n) && std::all_of(along.begin(), along.end(), [](double v) { return v != v; })) for (int i = 0; i < n; i++) along[size_t(i)] = i + 1;
    }

    static std::string written(double v, B::Look l, const Scale& on) {
        const double step = on.step;
        if (l.format == B::DATE || l.format == B::TIME) return B::showNumber(v, l);
        double s = l.format == B::PERCENT ? step * 100 : step;
        int places = 0;
        while (places < 6 && std::fabs(s - std::round(s)) > 1e-6 * s) { s *= 10; places++; }
        if (l.format == B::PLAIN) { if (std::max(std::fabs(on.least), std::fabs(on.most)) < 10000 && !places) return B::showNumber(v, l); if (std::fabs(v) >= 1e12 || step < 1e-5) { char c[32]; snprintf(c, sizeof c, "%.4g", v); return c; } l.format = B::FIXED; }
        l.places = uint8_t(places);
        return B::showNumber(v, l);
    }
    static std::string value(double v, const B::Look& l) { if (l.format != B::PLAIN) return B::showNumber(v, l); char c[32]; snprintf(c, sizeof c, "%.5g", v); return std::fabs(v) < 1e7 && std::fabs(v) >= 1e5 ? B::showNumber(std::round(v), {}) : c; }

    // The names down the right, each by what it looks like. Returns how wide it is.
    int keyed(int x, int y, int w, int h, const std::vector<std::string>& names) {
        int wide = 0;
        for (auto& s : names) wide = std::max(wide, width(s, SMALL));
        wide = std::min(wide, std::max(60, w / 4));
        const bool lines = g.kind == G::LINES || g.kind == G::POINTS;
        const int swatch = lines ? 26 : 14, all = wide + swatch + 18, l = x + w - all + 6, fit = std::max(1, h / LETTERS), many = std::min(int(names.size()), fit);
        for (int i = 0; i < many; i++) {
            const int k = (g.heap || g.kind == G::SIDEWAYS) && int(names.size()) <= fit ? many - 1 - i : i, ty = y + (h - many * LETTERS) / 2 + i * LETTERS, m = ty + LETTERS / 2 + 1;      // in the order that they're piled
            if (i == many - 1 && int(names.size()) > fit) { ui::text(l + swatch + 4, ty - 1, "\u2026", SMALL); break; }
            if (lines) { if (g.kind == G::LINES || g.joined) stroke({float(l), float(m)}, {float(l + swatch - 2), float(m)}, k); if (g.marks) mark(l + swatch / 2 - 1, m, k); } else block(l, m - 5, 11, 11, k);
            ui::text(l + swatch + 4, ty - 1, fitted(names[size_t(k)], wide, SMALL), SMALL);
        }
        return all;
    }

    void pie(int x, int y, int w, int h) {
        double sum = 0;
        std::vector<double> v = data[0].n;
        if (v.size() > 60) v.resize(60);
        for (double& a : v) { a = a == a ? std::fabs(a) : 0; sum += a; }
        if (!(sum > 0)) { ui::text(x + 20, y + h / 2 - 10, "There's nothing above nought to share out", SMALL); return; }
        std::vector<std::string> names;
        for (size_t i = 0; i < v.size(); i++) { std::string s = labels[i]; if (g.numbers) { char c[16]; snprintf(c, sizeof c, "%.*f%%", v[i] / sum < 0.0995 && v[i] > 0 ? 1 : 0, v[i] / sum * 100); s += std::string("  ") + c; } names.push_back(s); }
        if (g.key) w -= keyed(x, y, w, h, names);
        const int r = std::max(10, std::min(w / 2 - (g.key ? 6 : 90), h / 2 - (g.key ? 3 : LETTERS))), cx = x + w / 2, cy = y + h / 2;
        // Which way each edge is, going round from the top, as something that's quick to find for any dot: 0 to 4 << 12.
        auto turn = [](float a, float c) { const float s = std::fabs(a) + std::fabs(c), q = a / s; return int((c <= 0 ? (a >= 0 ? q : 4 + q) : 2 - q) * 4096); };
        std::vector<int> edge;
        std::vector<P> to;
        double at = 0;
        for (double a : v) { at += a; const float f = float(at / sum * 6.283185307); to.push_back({std::sin(f), -std::cos(f)}); edge.push_back(at >= sum * (1 - 1e-12) ? 5 << 12 : turn(to.back().x, to.back().y)); }
        const int in = r * r, rim = (r - 1) * (r - 1);
        for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
            const int d = i * i + j * j;
            if (d > in) continue;
            if (d >= rim) { dot(cx + i, cy + j, 3); continue; }
            int a = 0;
            if (i || j) { const int s = std::abs(i) + std::abs(j), q = (i << 12) / s; a = j <= 0 ? (i >= 0 ? q : (4 << 12) + q) : (2 << 12) - q; }
            size_t k = 0;
            while (k + 1 < edge.size() && a >= edge[k]) k++;
            dot(cx + i, cy + j, tone(int(k), cx + i, cy + j));
        }
        at = 0;
        for (size_t k = 0; k < v.size(); k++) {
            if (v[k] > 0 && v[k] < sum) for (int side = 0; side < 2; side++) line({float(cx), float(cy)}, {float(cx) + to[k].x * float(r), float(cy) + to[k].y * float(r)}, 1.4f, 3);
            at += v[k];
            if (g.key || !(v[k] > 0)) continue;
            const float f = float((at - v[k] / 2) / sum * 6.283185307), px = float(cx) + std::sin(f) * float(r + 8), py = float(cy) - std::cos(f) * float(r + 10);
            const std::string s = fitted(names[k], 84, SMALL);
            const int tw = width(s, SMALL);
            ui::text(std::clamp(int(px) - (std::sin(f) < -0.3f ? tw : std::sin(f) > 0.3f ? 0 : tw / 2), x, x + w - tw), int(py) - LETTERS / 2 - 1, s, SMALL);
        }
    }

    void draw(int x, int y, int w, int h) {
        const bool single = data.size() < 2, sideways = g.kind == G::SIDEWAYS, points = g.kind == G::POINTS, bars = sideways || g.kind == G::UPRIGHT;
        std::string title = g.title;
        if (title.empty() && single && !data.empty()) title = data[0].name;
        if (!title.empty()) { const std::string s = fitted(title, w - 20, BOLD); ui::text(x + (w - width(s, BOLD)) / 2, y, s, BOLD); y += 25; h -= 25; } else { y += 4; h -= 4; }
        if (!n) { ui::text(x + 20, y + h / 2 - 10, "What it showed isn't there any more", SMALL); return; }
        if (g.kind == G::PIE) { pie(x, y, w, h); return; }
        std::vector<std::string> names;
        for (size_t i = 0; i < data.size(); i++) names.push_back(data[i].name.empty() ? "Series " + std::to_string(i + 1) : data[i].name);
        if (g.key && !single) w -= keyed(x, y, w, h, names);
        const std::string &left = sideways ? g.along : g.up, &below = sideways ? g.up : g.along;
        if (!below.empty()) { const std::string s = fitted(below, w - 40, SMALL); ui::text(x + (w - width(s, SMALL)) / 2 + 10, y + h - LETTERS - 1, s, SMALL); h -= LETTERS - 1; }
        if (!left.empty()) { ui::text(x + 6, y - 4, fitted(left, w - 20, SMALL), SMALL, 2); y += LETTERS + 5; h -= LETTERS + 5; } else { y += 6; h -= 6; }       // sideways words would be hard to read here
        h -= LETTERS + 3;                            // for what's under it

        // How far it all goes.
        double lo = 1e300, hi = -1e300;
        const int k = int(data.size());
        auto get = [&](int s, int i) { const auto& v = data[size_t(s)].n; return i < int(v.size()) ? v[size_t(i)] : NAN; };
        std::vector<double> share;                   // for SHARES: what each is out of
        if (g.heap == G::SHARES) for (int i = 0; i < n; i++) { double a = 0; for (int s = 0; s < k; s++) if (const double v = get(s, i); v == v) a += std::fabs(v); share.push_back(a > 0 ? a : 1); }
        auto valued = [&](int s, int i) { const double v = get(s, i); return g.heap == G::SHARES ? v / share[size_t(i)] : v; };
        for (int i = 0; i < n; i++) {
            double up = 0, down = 0; bool any = false;
            for (int s = 0; s < k; s++) {
                const double v = valued(s, i);
                if (v != v) continue;
                any = true;
                if (g.heap && !points) { if (g.kind != G::LINES && v < 0) down += v; else { up += v; if (g.kind == G::LINES) { lo = std::min(lo, up); hi = std::max(hi, up); } } } else { lo = std::min(lo, v); hi = std::max(hi, v); }
            }
            if (g.heap && !points && any && g.kind != G::LINES) { lo = std::min(lo, down); hi = std::max(hi, up); }
        }
        if (g.heap == G::SHARES) { look = {}; look.format = B::PERCENT; }
        Scale v, c;                                  // up the side, and along the bottom if it's numbers
        const int gaps = std::clamp(sideways ? w / 90 : h / 30, 2, 8);
        v.choose(lo, hi, gaps, bars || g.kind == G::AREAS);
        if (g.heap == G::SHARES) { if (v.most > 1) v.most = 1; if (v.least < -1) v.least = -1; }
        v.set(g.least, g.most, gaps);
        int margin = 0, wide = 0;
        std::vector<int> wides;
        for (auto& s : labels) { wides.push_back(width(s, SMALL)); wide = std::max(wide, wides.back()); }
        if (sideways) margin = std::min(wide, 150) + 8; else v.each([&](double a) { margin = std::max(margin, width(written(a, look, v), SMALL) + 8); });
        const int l = x + margin + 2, right = x + w - (sideways || points ? 22 : 10), top = y, bottom = y + h;
        if (right - l < 20 || bottom - top < 20) return;
        if (sideways) { v.from = l; v.size = right - l; } else { v.from = bottom; v.size = top - bottom; }

        v.each([&](double a) {
            const int p = int(v.at(a) + 0.5f);
            const std::string s = written(a, look, v);
            if (sideways) { if (g.grid) fill(p, top, 1, bottom - top, 1); fill(p, bottom, 1, 4, 3); ui::text(p - width(s, SMALL) / 2, bottom + 2, s, SMALL); }
            else { if (g.grid) fill(l, p, right - l, 1, 1); fill(l - 4, p, 4, 1, 3); ui::text(l - 7 - width(s, SMALL), p - LETTERS / 2 - 2, s, SMALL); }
        });
        const double nought = std::clamp(0.0, v.least, v.most);
        const int base = int(v.at(nought) + 0.5f);
        const float band = float(sideways ? bottom - top : right - l) / float(n);
        const bool edges = g.kind == G::AREAS && n > 1;                // from one side to the other, not in the middle of a space each
        const float each = edges ? float(right - l - 1) / float(n - 1) : band;
        auto middle = [&](int i) { return sideways ? float(bottom) - (float(i) + 0.5f) * band : edges ? float(l) + float(i) * each : float(l) + (float(i) + 0.5f) * band; };

        // What's along the bottom.
        if (points) {
            double a = 1e300, z = -1e300;
            for (double q : along) if (q == q) { a = std::min(a, q); z = std::max(z, q); }
            const int many = std::clamp((right - l) / 80, 2, 8);
            c.choose(a, z, many, false);
            c.from = l; c.size = right - l;
            c.each([&](double q) { const int p = int(c.at(q) + 0.5f); const std::string s = written(q, under, c); if (g.grid) fill(p, top, 1, bottom - top, 1); fill(p, bottom, 1, 4, 3); ui::text(p - width(s, SMALL) / 2, bottom + 2, s, SMALL); });
        } else if (sideways) {
            const int skip = std::max(1, int(std::ceil(float(LETTERS - 1) / band)));
            for (int i = 0; i < n; i += skip) { const std::string s = fitted(labels[size_t(i)], 150, SMALL); ui::text(l - 6 - width(s, SMALL), int(middle(i)) - LETTERS / 2 - 1, s, SMALL); }
        } else {
            const int skip = std::max(1, int(std::ceil(float(std::min(wide, 96) + 8) / each)));
            for (int i = 0; i < n; i += skip) { const std::string s = fitted(labels[size_t(i)], int(float(skip) * each) - 4, SMALL); const int sw = width(s, SMALL); if (each > 6) fill(int(middle(i)), bottom, 1, 3, 3); ui::text(std::clamp(int(middle(i)) - sw / 2, x, std::max(x, x + w - sw)), bottom + 2, s, SMALL); }
        }

        std::vector<double> ups(size_t(n), 0.0), downs(size_t(n), 0.0);
        struct Note { int x, y; std::string s; };
        std::vector<Note> notes;                     // the numbers, which go on top of everything
        auto pin = [&](double a) { return std::clamp(a, v.least, v.most); };
        if (bars) {
            const float room = std::max(1.0f, band * 0.78f), thin = g.heap ? room : room / float(k);
            for (int i = 0; i < n; i++) for (int s = 0; s < k; s++) {
                const double a = valued(s, i);
                if (a != a) continue;
                double from = 0, till = a;
                if (g.heap) { double& p = a < 0 ? downs[size_t(i)] : ups[size_t(i)]; from = p; p += a; till = p; }
                const int p = int(v.at(pin(from ? from : nought)) + 0.5f), q = int(v.at(pin(till)) + 0.5f);
                const float start = middle(i) - room / 2 + (g.heap ? 0 : thin * float(sideways ? k - 1 - s : s));
                const int e0 = int(start + 0.5f), e1 = std::max(e0 + 1, int(start + thin + 0.5f)), size = std::abs(q - p) + 1;
                if (sideways) block(std::min(p, q), k == 1 || g.heap ? e0 : e0, size, e1 - e0 + (g.heap || e1 - e0 < 3 ? 0 : 1), s); else block(e0, std::min(p, q), e1 - e0 + (g.heap || e1 - e0 < 3 ? 0 : 1), size, s);
                if (!g.numbers) continue;
                const std::string w0 = value(g.heap == G::SHARES ? a : get(s, i), look);
                const int tw = width(w0, SMALL);
                if (sideways) { if (e1 - e0 >= LETTERS - 5 && (!g.heap || tw + 4 < size)) notes.push_back({g.heap ? (p + q - tw) / 2 : a < 0 ? q - tw - 3 : q + 4, (e0 + e1 - LETTERS) / 2 - 1, w0}); }
                else if (tw <= (g.heap || k == 1 ? band : float(e1 - e0)) + 1 && (!g.heap || size > LETTERS)) notes.push_back({(e0 + e1 - tw) / 2, g.heap ? (p + q - LETTERS) / 2 - 1 : a < 0 ? q : q - LETTERS + 1, w0});
            }
        } else if (g.kind == G::AREAS) {
            std::vector<double> was(size_t(n), 0.0);
            std::vector<double> now(size_t(n), 0.0);
            for (int s = 0; s < k; s++) {
                for (int i = 0; i < n; i++) { const double a = valued(s, i); now[size_t(i)] = (g.heap ? was[size_t(i)] : 0) + (a == a ? a : 0); if (!g.heap) was[size_t(i)] = nought; }
                P last{};
                for (int px = l; px < right; px++) {
                    const float f = n > 1 ? float(px - l) / each : 0;
                    const int i = std::min(int(f), std::max(0, n - 2)), j = std::min(i + 1, n - 1);
                    const double part = f - float(i), a = now[size_t(i)] + (now[size_t(j)] - now[size_t(i)]) * part, u = was[size_t(i)] + (was[size_t(j)] - was[size_t(i)]) * part;
                    const int p = int(v.at(pin(a)) + 0.5f), q = int(v.at(pin(u)) + 0.5f);
                    for (int r = std::min(p, q); r <= std::max(p, q); r++) dot(px, r, tone(s, px, r));
                    const P here{float(px), v.at(pin(a))};
                    if (px > l) line(last, here, 1, 3);
                    last = here;
                }
                was = now;
            }
        } else {
            for (int s = 0; s < k; s++) {
                P last{};
                bool any = false;
                int gone = 0;
                std::vector<P> at;
                for (int i = 0; i < n; i++) {
                    double a = valued(s, i);
                    const double q = points ? along[size_t(i)] : 0;
                    if (a != a || q != q) { any = false; continue; }
                    if (g.heap && !points) a = ups[size_t(i)] += a;
                    if (points && (q < c.least || q > c.most)) { any = false; continue; }
                    const P p{points ? c.at(q) : middle(i), v.at(pin(a))};
                    if (any && (!points || g.joined)) stroke(last, p, s, &gone);
                    if (a >= v.least && a <= v.most) at.push_back(p);
                    if (g.numbers) { const std::string w0 = value(get(s, i), look); if (points || float(width(w0, SMALL)) < each) notes.push_back({int(p.x) - width(w0, SMALL) / 2, int(p.y) - LETTERS - 4, w0}); }
                    last = p; any = true;
                }
                if ((g.marks && (points || each > 9)) || at.size() == 1) for (auto& p : at) mark(int(p.x + 0.5f), int(p.y + 0.5f), s);
            }
        }
        // The sides, over whatever's been drawn.
        if (sideways) { fill(base, top, 1, bottom - top, 3); fill(l, bottom, right - l, 1, 2); } else { fill(l, base, right - l, 1, 3); fill(l - 1, top, 1, bottom - top + 1, 3); if (base != bottom) fill(l, bottom, right - l, 1, 2); }
        for (auto& o : notes) { const int tw = width(o.s, SMALL), nx = std::clamp(o.x, l + 1, std::max(l + 1, x + w - tw)); if (g.heap && bars) fill(nx - 2, o.y + 3, tw + 4, LETTERS - 4, 0); ui::text(nx, std::max(o.y, y - 6), o.s, SMALL); }
    }
};
}

void draw(const Book& b, int t, const G& g, int x, int y, int w, int h) { Drawing(b, t, g).draw(x, y, w, h); }

void sample(int kind, int x, int y, int w, int h) {
    static const int V[] = {4, 7, 5, 9};
    switch (kind) {
        case G::UPRIGHT: for (int i = 0; i < 4; i++) block(x + i * w / 4, y + h - V[i] * h / 9, w / 4 - 1, V[i] * h / 9, i & 1); break;
        case G::SIDEWAYS: for (int i = 0; i < 4; i++) block(x, y + i * h / 4, V[i] * w / 9, h / 4 - 1, i & 1); break;
        case G::LINES: for (int i = 0; i < 3; i++) line({float(x + i * w / 3), float(y + h - V[i] * h / 10)}, {float(x + (i + 1) * w / 3), float(y + h - V[i + 1] * h / 10)}, 2, 3); break;
        case G::AREAS: for (int i = 0; i < w; i++) { const int k = i * 3 / w, a = V[k] * 256 + (V[k + 1] - V[k]) * (i * 768 / w - k * 256), t = a * h / 2560; fill(x + i, y + h - t, 1, t, 1); fill(x + i, y + h - t, 1, 2, 3); } break;
        case G::PIE: { const int r = std::min(w, h) / 2, cx = x + w / 2, cy = y + h / 2; for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) { const int d = i * i + j * j; if (d <= r * r) dot(cx + i, cy + j, d > (r - 1) * (r - 1) || !i || (!j && i > 0) ? 3 : i < 0 ? 1 : j < 0 ? 2 : 0); } break; }
        default: for (int i = 0; i < 6; i++) { static const int A[] = {1, 3, 4, 6, 7, 9}, Z[] = {2, 5, 3, 7, 5, 8}; fill(x + A[i] * w / 10 - 1, y + h - Z[i] * h / 9, 3, 3, 3); }
    }
}

Book::Graph guess(const Book& b, const Book::Range& r, int way) {
    G g;
    const B::Table& t = b.tables[size_t(r.t)];
    auto type = [&](int row, int c) { const B::Cell* x = t.at(row, c); return x ? x->type : B::EMPTY; };
    auto dated = [&](int row, int c) { const B::Cell* x = t.at(row, c); return x && x->type == B::NUMBER && (x->look.format == B::DATE || x->look.format == B::TIME); };
    // Words, dates and years at the start of rows and columns are what the numbers are of.
    auto names = [&](bool across) {
        const int n = across ? r.c1 - r.c0 + 1 : r.r1 - r.r0 + 1;
        int words = 0, numbers = 0, dates = 0, years = 0, any = 0;
        double last = 0; bool rising = true;
        for (int i = 1; i < n; i++) {
            const int row = across ? r.r0 : r.r0 + i, c = across ? r.c0 + i : r.c0;
            const auto k = type(row, c);
            if (k == B::EMPTY) continue;
            any++;
            if (k == B::WORDS) words++; else if (dated(row, c)) dates++; else if (k == B::NUMBER) { numbers++; const double v = t.at(row, c)->n; if (v >= 1000 && v < 3000 && v == std::floor(v)) years++; if (numbers > 1 && v != last + 1) rising = false; last = v; }
        }
        if (!any) return false;
        if (words + dates > numbers) return true;
        // Numbers with nothing over them, where everything else has a name; or years, or 1, 2, 3.
        const auto corner = type(r.r0, r.c0), beside = across ? type(r.r0 + 1, r.c0) : type(r.r0, r.c0 + 1);
        return numbers > 1 && (across ? r.r1 > r.r0 : r.c1 > r.c0) && (years == numbers || rising) && (rising || (corner == B::EMPTY && beside == B::WORDS));
    };
    bool top = r.r1 > r.r0 && names(true), side = r.c1 > r.c0 && names(false);
    // One row or column of numbers with one word at its start.
    if (r.c1 == r.c0 && r.r1 > r.r0) { top = type(r.r0, r.c0) == B::WORDS; side = false; }
    if (r.r1 == r.r0 && r.c1 > r.c0) { side = type(r.r0, r.c0) == B::WORDS; top = false; }
    // Of two columns of numbers under words, or the like, both are lines on it.
    const int r0 = r.r0 + top, c0 = r.c0 + side, rows = r.r1 - r0 + 1, columns = r.c1 - c0 + 1;
    if (rows < 1 || columns < 1) return g;
    const bool byRows = way ? way == 2 : columns > rows;
    const int many = byRows ? rows : columns;
    for (int i = 0; i < many && g.series.size() < B::SERIES; i++) {
        B::Range v = byRows ? B::Range{r.t, r0 + i, c0, r0 + i, r.c1} : B::Range{r.t, r0, c0 + i, r.r1, c0 + i};
        bool any = false;
        for (int k = 0; k < v.size() && !any; k++) any = type(v.row(k), v.column(k)) == B::NUMBER;
        if (!any) continue;
        B::Series s;
        s.values = b.placeOf(v);
        if (byRows ? side : top) s.name = b.placeOf(byRows ? B::Range{r.t, r0 + i, r.c0, r0 + i, r.c0} : B::Range{r.t, r.r0, c0 + i, r.r0, c0 + i});
        if (byRows ? top : side) s.labels = b.placeOf(byRows ? B::Range{r.t, r.r0, c0, r.r0, r.c1} : B::Range{r.t, r0, r.c0, r.r1, r.c0});
        g.series.push_back(std::move(s));
    }
    g.r = r.r0; g.c = std::min(r.c1 + 2, B::COLUMNS - 1);
    // Many of them, or dates, are better as lines.
    const int n = byRows ? columns : rows;
    if (n > 24 || (byRows ? top && dated(r.r0, c0) : side && dated(r0, r.c0))) { g.kind = G::LINES; g.marks = n <= 24; }
    return g;
}

bool whole(const Book& b, int t, const G& g, Book::Range& to, bool& byRows) {
    bool any = false;
    for (auto& s : g.series) for (const std::string* p : {&s.values, &s.labels, &s.name}) {
        B::Range r;
        if (!b.range(t, *p, r)) { if (p == &s.values) return false; continue; }
        if (p == &s.values) byRows = r.c1 > r.c0;
        if (!any) { to = r; any = true; continue; }
        if (r.t != to.t) return false;
        to.r0 = std::min(to.r0, r.r0); to.c0 = std::min(to.c0, r.c0); to.r1 = std::max(to.r1, r.r1); to.c1 = std::max(to.c1, r.c1);
    }
    return any;
}
}
