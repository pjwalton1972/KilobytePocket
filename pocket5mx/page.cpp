// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "page.h"
#include "hardware.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int NONE_ = -1;
enum { F_SMALL, F_TEXT, F_BIG, F_HUGE };
bool number3(std::string_view b, size_t at, size_t& n) {
    if (at + 3 > b.size()) return false;
    n = 0;
    for (size_t i = 0; i < 3; i++) { const int v = uint8_t(b[at + i]) - 48; if (v < 0 || v > 63) return false; n = n << 6 | size_t(v); }
    return true;
}
}

const Font& Page::font(int f) { return f == F_SMALL ? SMALL : f == F_TEXT ? TEXT : f == F_BIG ? BIG : HUGE_; }

bool Page::parse(const std::string& s) {
    size_t at = 4;
    if (s.size() < 8) return false;
    bool good = true;
    auto word = [&]() -> size_t { if (at + 2 > s.size()) { good = false; return 0; } const size_t v = size_t(uint8_t(s[at]) | uint8_t(s[at + 1]) << 8); at += 2; return v; };
    auto str = [&]() -> std::string { const size_t e = s.find('\0', at); if (e == std::string::npos) { good = false; return {}; } std::string v = s.substr(at, e - at); at = e + 1; return v; };
    memcpy(&number, s.data(), 4);
    title = str(); url = str();
    links.clear(); boxes.clear(); pictures.clear();
    for (size_t n = word(); good && n--;) links.push_back(str());
    for (size_t n = word(); good && n--;) {
        Box b;
        b.number = uint16_t(word());
        if (at >= s.size()) return false;
        b.kind = s[at++];
        b.value = str(); b.hint = str();
        const std::string o = str();
        for (size_t i = 0; b.kind == 's' && i <= o.size();) { const size_t e = std::min(o.find('\n', i), o.size()); b.options.push_back(o.substr(i, e - i)); i = e + 1; }
        if (!strchr("tcrsb", b.kind) || !b.kind) return false;
        boxes.push_back(std::move(b));
    }
    for (size_t n = word(); good && n--;) { Picture p; p.w = int(word()); p.h = int(word()); p.alt = str(); if (p.w > 600 || p.h > 400) return false; pictures.push_back(std::move(p)); }
    if (!good) return false;
    body = s.substr(at);
    return true;
}

int Page::boxWidth(const Box& b) {
    if (b.kind == 't') return 250;
    if (b.kind == 'c' || b.kind == 'r') return 20;
    if (b.kind == 'b') return std::min(300, std::max(50, ui::width(b.value) + 24));
    int w = 60;
    for (auto& o : b.options) w = std::max(w, ui::width(o) + 36);
    return std::min(w, 340);
}

void Page::picture(size_t n, int w, int h, std::string dots) {
    if (n >= pictures.size() || w < 1 || h < 1 || w > 600 || h > 400 || dots.size() != size_t((w + 3) / 4 * h)) return;
    pictures[n].w = w; pictures[n].h = h; pictures[n].dots = std::move(dots);
}

void Page::setOut(int size) {
    runs.clear(); lines.clear();
    const std::string_view b = body;
    int x = LEFT, indent = LEFT, link = NONE_;
    uint8_t face = F_TEXT; bool bold = false, strong = false;
    char kind = 'p';
    uint32_t firstRun = 0;
    auto height = [&] { return font(face).line - (face == F_HUGE ? 4 : 2); };
    auto gap = [&](int h) { if (!lines.empty() && h) lines.push_back({uint32_t(runs.size()), 0, uint16_t(h), 0, 'g'}); };
    auto end = [&] {                                 // of a line
        if (runs.size() == firstRun) return;
        int h = height();
        for (size_t i = firstRun; i < runs.size(); i++) if (runs[i].box >= 0) h = std::max(h, 28);
        lines.push_back({firstRun, uint16_t(runs.size() - firstRun), uint16_t(h), 0, kind});
        firstRun = uint32_t(runs.size());
        x = indent;
    };
    auto put = [&](size_t at, size_t n, int w) {
        // Added to the one before, if it's more of the same.
        if (runs.size() > firstRun) { Run& r = runs.back(); if (r.box < 0 && r.link == link && r.bold == (bold || strong) && r.at + r.size == at && r.size + n < 60000) { r.size = uint16_t(r.size + n); r.w = int16_t(r.w + w); x += w; return; } }
        runs.push_back({uint32_t(at), uint16_t(n), int16_t(x), int16_t(w), face, bold || strong, int16_t(link), NONE_, NONE_});
        x += w;
    };
    auto start = [&](char k) {
        const char was = kind;
        end();
        kind = k; bold = false; link = NONE_;
        face = uint8_t(size); strong = false;
        int space = size ? 8 : 6;
        indent = LEFT;
        switch (k) {
            case '1': face = uint8_t(std::min(size + 1, 3)); strong = true; space = 10; break;
            case '2': face = uint8_t(size < 2 ? size + 1 : size); strong = true; space = 12; break;
            case '3': strong = true; space = 10; break;
            case 'A': case 'B': case 'C': case 'D': indent = LEFT + (k - 'A') * 20 + 20; space = (was >= 'A' && was <= 'D') || was == 'n' ? 2 : 6; break;
            case 'q': indent = LEFT + 24; break;
            case 'n': space = 0; if (was >= 'A' && was <= 'D') { indent = LEFT + (was - 'A') * 20 + 20; kind = 'm'; } else if (was == 'q') { indent = LEFT + 24; kind = 'q'; } break;
            case 'c': face = F_SMALL; space = was == 'c' ? 0 : 8; indent = LEFT + 8; break;
            case 'h': gap(8); lines.push_back({uint32_t(runs.size()), 0, 2, 0, 'h'}); space = 0; break;
        }
        gap(space);
        x = indent;
    };
    for (size_t i = 0; i < b.size();) {
        const uint8_t c = uint8_t(b[i]);
        if (c == '\n') { i++; continue; }
        if (c == 1) { if (i + 1 >= b.size()) break; start(b[i + 1]); i += 2; continue; }
        if (c == 3) { link = NONE_; i++; continue; }
        if (c == 4 || c == 5) { bold = c == 4; i++; continue; }
        if (c == 2 || c == 6 || c == 7) {
            size_t n;
            if (!number3(b, i + 1, n)) { i++; continue; }
            i += 4;
            if (c == 2) { link = n < links.size() ? int(n) : NONE_; continue; }
            if (c == 6 && n < boxes.size()) {
                const int w = boxWidth(boxes[n]);
                if (x + w > RIGHT && x > indent) end();
                runs.push_back({0, 0, int16_t(x), int16_t(w), face, false, NONE_, int16_t(n), NONE_});
                x += w + 6;
            } else if (c == 7 && n < pictures.size()) {
                end();
                const Picture& p = pictures[n];
                if (p.dots.empty()) {                // where it'll be, or what it's of
                    if (p.alt.empty() && link < 0) continue;
                    runs.push_back({0, 0, int16_t(x), int16_t(RIGHT - x), F_SMALL, false, int16_t(link), NONE_, int16_t(n)});
                    lines.push_back({firstRun, 1, 22, -1, 'i'});
                    firstRun = uint32_t(runs.size());
                } else for (int y = 0; y < p.h; y += SLICE) {
                    runs.push_back({0, 0, int16_t(x), int16_t(p.w), F_SMALL, false, int16_t(link), NONE_, int16_t(n)});
                    lines.push_back({firstRun, 1, uint16_t(std::min(SLICE, p.h - y)), int16_t(y), 'i'});
                    firstRun = uint32_t(runs.size());
                }
                x = indent;
            }
            continue;
        }
        if (c < 32) { i++; continue; }
        // A word, or a space.
        const Font& f = font(face);
        if (c == ' ') {
            if (x > indent || kind == 'c') { const int w = ui::glyph(' ', f).advance; if (x + w <= RIGHT) put(i, 1, w); }
            i++;
            continue;
        }
        size_t j = i; int w = 0;
        while (j < b.size() && uint8_t(b[j]) > 32) { const char was = b[j]; w += ui::glyph(ui::next(b, j), f).advance; if (was == '-' || was == '/') break; }
        if (x + w > RIGHT && x > indent) end();
        if (indent + w > RIGHT) {                    // longer than a line
            w = 0; size_t k = i;
            while (k < j) { size_t m = k; const int a = ui::glyph(ui::next(b, m), f).advance; if (w + a > RIGHT - indent) break; w += a; k = m; }
            j = k;
        }
        put(i, j - i, w);
        i = j;
    }
    end();
    gap(10);
}

void Page::draw(const Line& l, int y, int link, int box) const {
    using namespace ui;
    if (l.kind == 'h') { fill(LEFT, y, RIGHT - LEFT, 1, 2); return; }
    if (!l.runs) return;
    if (l.kind == 'q') fill(LEFT + 8, y, 3, l.h, 1);
    if (l.kind >= 'A' && l.kind <= 'D' && runs[l.first].x == LEFT + (l.kind - 'A') * 20 + 20) {
        // The first of its lines has the dot. (A numbered one has its number.)
        const bool first = &l == lines.data() || (&l)[-1].kind != l.kind;
        if (first && runs[l.first].size && !(body[runs[l.first].at] >= '0' && body[runs[l.first].at] <= '9')) fill(runs[l.first].x - 11, y + l.h / 2 - 1, 4, 4, 3);
    }
    for (uint32_t i = l.first; i < l.first + l.runs; i++) {
        const Run& r = runs[i];
        const bool chosen = (r.link >= 0 && r.link == link) || (r.box >= 0 && r.box == box);
        if (r.picture >= 0) {
            const Picture& p = pictures[size_t(r.picture)];
            if (l.slice < 0) {
                frame(r.x, y + 1, 20, 17, 2); fill(r.x + 4, y + 11, 12, 4, 2); fill(r.x + 12, y + 4, 4, 4, 2);
                ui::text(r.x + 26, y, fitted(p.alt.empty() ? "A picture" : p.alt, r.w - 30, SMALL), SMALL, 2);
                if (r.link >= 0) fill(r.x + 26, y + 18, std::min(r.w - 30, width(p.alt.empty() ? "A picture" : p.alt, SMALL)), 1, 2);
                if (chosen) invert(r.x, y, r.w, l.h);
                continue;
            }
            const int each = (p.w + 3) / 4;
            for (int j = 0; j < l.h; j++) memcpy(hw::screen + (y + j) * hw::LINE + r.x / 4, p.dots.data() + (l.slice + j) * each, size_t(each));
            if (chosen) { fill(r.x, y, 3, l.h, 3); fill(r.x + p.w - 3, y, 3, l.h, 3); }
            continue;
        }
        if (r.box >= 0) {
            const Box& b = boxes[size_t(r.box)];
            const int top = y + 2, h = 24;
            switch (b.kind) {
                case 'c': case 'r':
                    frame(r.x + 2, top + 4, 16, 16, 3);
                    if (b.kind == 'r') { fill(r.x + 2, top + 4, 2, 2, 0); fill(r.x + 16, top + 4, 2, 2, 0); fill(r.x + 2, top + 18, 2, 2, 0); fill(r.x + 16, top + 18, 2, 2, 0); }
                    if (b.value == "1") { if (b.kind == 'r') fill(r.x + 6, top + 8, 8, 8, 3); else for (int k = 0; k < 10; k++) { fill(r.x + 5 + k, top + 7 + k, 2, 1, 3); fill(r.x + 13 - k, top + 7 + k, 2, 1, 3); } }
                    if (chosen) frame(r.x, top + 2, 20, 20, 3);
                    break;
                case 'b':
                    frame(r.x, top, r.w, h, 3); fill(r.x + 2, top + h, r.w - 1, 1, 2);
                    ui::text(r.x + 12, top, fitted(b.value, r.w - 16));
                    if (chosen) invert(r.x + 2, top + 2, r.w - 4, h - 4);
                    break;
                default: {
                    frame(r.x, top, r.w, h, chosen ? 3 : 2); if (chosen) frame(r.x + 1, top + 1, r.w - 2, h - 2, 3);
                    const size_t n = b.kind == 's' ? size_t(atoi(b.value.c_str())) : 0;
                    const std::string v = b.kind == 's' ? n < b.options.size() ? b.options[n] : "" : b.value;
                    ui::text(r.x + 7, top, fitted(v.empty() ? b.hint : v, r.w - (b.kind == 's' ? 30 : 14)), TEXT, v.empty() ? 2 : 3);
                    if (b.kind == 's') for (int k = 0; k < 5; k++) fill(r.x + r.w - 18 + k, top + 10 + k, 9 - k * 2, 1, 3);
                }
            }
            continue;
        }
        const Font& f = font(r.font);
        const std::string_view s = std::string_view(body).substr(r.at, r.size);
        const int down = l.h == 28 ? 2 : 0;          // beside a box
        ui::text(r.x, y + down, s, f);
        if (r.bold) ui::text(r.x + 1, y + down, s, f);
        if (r.link >= 0) fill(r.x, y + down + f.up + 2, r.w, 1, chosen ? 3 : 2);
        if (chosen) invert(r.x - 1, y, r.w + 2, l.h);
    }
}
