// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "preview.h"
#include "hardware.h"
#include "outlines.h"
#include "pages.h"
#include "picture.h"
#include "ui.h"
#include <algorithm>
#include <cstring>
using namespace ui;

namespace {
constexpr int TOP = 24, FOOT = 220;
using D = Document;

struct Screen : pages::Taker {
    int ox = 0, oy = 0, big = 1, small = 1;          // where the paper's corner is, and big / small dots to a 20th of a point
    struct Seen { std::shared_ptr<const D::Object> o; int w, h; std::vector<uint8_t> dots; };
    std::vector<Seen> seen;

    int px(int t) const { return int(int64_t(t) * big / small); }
    static int light(int32_t c) { return ((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }
    static void paint(int x, int y, int w, int h, int shade) {
        const int y0 = std::max(y, above), y1 = std::min(y + h, below), x0 = std::max(0, x), x1 = std::min(W, x + w);
        if (y1 > y0 && x1 > x0) fill(x0, y0, x1 - x0, y1 - y0, shade);
    }
    void words(const Words& w) override {
        const int size = px(w.size), base = oy + px(w.y), l = light(w.colour);
        if (base < above - 4 || base - size > below || l > 235) return;
        const Outline& o = OUTLINES[w.face][w.style];
        const Font* f = size >= letters::LEAST ? &letters::font(w.face, w.style, size) : nullptr;
        int64_t at = int64_t(w.x) * 2048;
        for (size_t i = 0; i < w.text.size();) {     // each word where it really is, as dots are too coarse for the letters' own widths
            const size_t from = i;
            const int64_t start = at;
            bool space = false;
            while (i < w.text.size()) { size_t k = i; const uint32_t c = next(w.text, k); if (c == ' ' && i > from) break; space = c == ' '; at += int64_t(o.wide[&glyph(c, TEXT) - TEXT.glyphs]) * w.size + (space ? w.stretch : 0); i = k; if (space) break; }
            if (space) continue;
            const int x = ox + px(int(start / 2048));
            if (f) ui::text(x, base - f->up, w.text.substr(from, i - from), *f, l > 110 ? 2 : 3);
            else paint(x, base - std::max(1, size / 2), std::max(1, px(int((at - start) / 2048))), std::max(1, size / 2), w.style & 1 ? 3 : 2);
        }
    }
    void box(int x, int y, int w, int h, int32_t c) override {
        const int l = light(c), x0 = px(x), y0 = px(y);
        if (l > 243) return;
        paint(ox + x0, oy + y0, std::max(1, px(x + w) - x0), std::max(1, px(y + h) - y0), l < 70 ? (w < 40 || h < 40) && big * 24 < small ? 2 : 3 : l < 150 ? 2 : 1);
    }
    void picture(const std::shared_ptr<const D::Object>& o, int x, int y, int w, int h) override {
        const int pw = std::max(1, px(w)), ph = std::max(1, px(h)), x0 = ox + px(x), y0 = oy + px(y), row = (pw + 3) / 4;
        if (y0 > below || y0 + ph < above) return;
        const Seen* s = nullptr;
        for (auto& k : seen) if (k.o == o && k.w == pw && k.h == ph) s = &k;
        if (!s) {
            if (seen.size() > 5) seen.erase(seen.begin());
            picture::Grey g;
            std::vector<uint8_t> d;
            if (picture::read(o->picture.data, pw, ph, g)) d = picture::shown(g, pw, ph);
            seen.push_back({o, pw, ph, std::move(d)});
            s = &seen.back();
        }
        if (s->dots.empty()) { paint(x0, y0, pw, ph, 1); return; }
        for (int j = std::max(0, above - y0); j < ph && y0 + j < below; j++) for (int i = 0; i < pw; i++) {
            const int at = x0 + i, v = s->dots[size_t(j * row + i / 4)] >> (i & 3) * 2 & 3;
            if (at < 0 || at >= W || !v) continue;
            uint8_t& b = hw::screen[(y0 + j) * hw::LINE + at / 4];
            b = uint8_t((b & ~(3 << (at & 3) * 2)) | v << (at & 3) * 2);
        }
    }
};
}

int preview(const Document& d, const std::string& date) {
    fill(0, FOOT + 1, W, H - FOOT - 1, 0);
    ui::text(10, FOOT + 1, "Setting out the pages", SMALL);
    pages::breathe = poll;
    struct Of : pages::Source {
        const Document& d; const std::string& date; std::vector<pages::Start> s;
        Of(const Document& q, const std::string& t) : d(q), date(t), s(pages::starts(q)) { w = d.page.w; h = d.page.h; }
        int count() const override { return int(s.size()); }
        void page(int i, pages::Taker& to) const override { pages::lay(d, s[size_t(i)], i + 1, int(s.size()), date, &to); }
    };
    return preview(Of(d, date));
}

int preview(const pages::Source& d) {
    const int n = d.count();
    Screen s;
    int on = 0, down = 0;
    bool close = false;                              // near enough to read
    const int tall = FOOT - TOP - 10, wide = std::max(20, d.w * tall / d.h), each = wide + 14, across = std::max(1, (W - 10) / each);
    auto one = [&](int i) { d.page(i, s); };
    auto draw = [&] {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, "The pages", BOLD);
        const std::string p = "Page " + std::to_string(on + 1) + " of " + std::to_string(n);
        ui::text(W - 14 - width(p), 0, p);
        invert(0, 0, W, TOP - 1);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, close ? "Up and down move    Left and right turn the page    Esc for all of them" : "Enter looks closer    Left and right move    Esc when you've seen them", SMALL, 2);
        above = TOP; below = FOOT;
        if (!close) {
            s.big = tall; s.small = d.h;
            const int first = on / across * across, count = std::min(across, n - first), left = (W - count * each + 14) / 2;
            for (int i = 0; i < count; i++) {
                s.ox = left + i * each; s.oy = TOP + 4;
                one(first + i);
                frame(s.ox - 1, s.oy - 1, wide + 2, tall + 2, 2);
                if (first + i == on) { frame(s.ox - 3, s.oy - 3, wide + 6, tall + 6, 3); frame(s.ox - 4, s.oy - 4, wide + 8, tall + 8, 3); }
                poll();
            }
        } else {
            s.big = W - 40; s.small = d.w;
            const int all = s.px(d.h);
            down = std::clamp(down, 0, std::max(0, all - (FOOT - TOP) + 12));
            s.ox = 16; s.oy = TOP + 6 - down;
            one(on);
            Screen::paint(s.ox - 2, s.oy - 1, 1, all + 2, 2); Screen::paint(s.ox + s.big + 1, s.oy - 1, 1, all + 2, 2);
            Screen::paint(s.ox - 2, s.oy - 1, s.big + 4, 1, 2); Screen::paint(s.ox - 2, s.oy + all + 1, s.big + 4, 1, 2);
            const int h = (FOOT - TOP) * (FOOT - TOP) / std::max(all, FOOT - TOP);
            fill(W - 5, TOP + (FOOT - TOP - h) * down / std::max(1, all - (FOOT - TOP) + 12), 3, h, 2);
        }
        above = 0; below = H;
    };
    draw();
    int from = -1, was = 0;
    for (;;) {
        Event e = wait();
        if (e.kind == Event::PEN) {
            if (e.y >= FOOT) { if (!close) return 0; close = false; draw(); continue; }
            if (close) { from = e.y; was = down; continue; }
            const int first = on / across * across, count = std::min(across, n - first), left = (W - count * each + 14) / 2, i = (e.x - left + 7) / each;
            if (e.x < left - 7 || i >= count) continue;
            if (first + i == on) { close = true; down = 0; } else on = first + i;
            draw();
            continue;
        }
        if (e.kind == Event::UP) { if (close && from >= 0 && std::abs(e.y - from) > 4) { down = was + from - e.y; draw(); } from = -1; continue; }
        if (e.kind != Event::KEY || !e.key) continue;
        if (isGo(e.key)) return e.key;
        const int view = FOOT - TOP;
        switch (e.key) {
            case ESC: if (!close) return 0; close = false; break;
            case ENTER: case DO_BIGGER: if (close) continue; close = true; down = 0; break;
            case DO_SMALLER: if (!close) continue; close = false; break;
            case LEFT: on = std::max(0, on - 1); down = 0; break;
            case RIGHT: on = std::min(n - 1, on + 1); down = 0; break;
            case UP: if (close) down = down ? std::max(0, down - 40) : 0; else on = std::max(0, on - across); break;
            case DOWN: if (close) down += 40; else on = std::min(n - 1, on + across); break;
            case PAGEUP: if (!close) on = std::max(0, on - across); else if (down) down = std::max(0, down - view + 24); else if (on) { on--; down = 100000; } break;
            case PAGEDOWN: case ' ': if (!close) on = std::min(n - 1, on + across); else if (down + view < s.px(d.h)) down += view - 24; else if (on + 1 < n) { on++; down = 0; } break;
            case HOME: on = 0; down = 0; break;
            case END: on = n - 1; down = 0; break;
            default: continue;
        }
        draw();
    }
}
