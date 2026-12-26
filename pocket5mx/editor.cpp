// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "editor.h"
#include <algorithm>
using namespace ui;

namespace {
struct Size { const Font* font; int line, up; };
const Size SIZES[4] = {{&SMALL, 16, -1}, {&TEXT, 20, -2}, {&BIG, 26, -1}, {&HUGE_, 32, -3}};
const Size& size() { return SIZES[std::min<int>(settings.size, 3)]; }
bool letter(char c) { return uint8_t(c) >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '\''; }
}

const Font& Editor::font() { return *size().font; }
int Editor::line() const { return size().line; }
int Editor::shown() const { return std::clamp((h - 2) / line(), 1, MOST_LINES); }
int Editor::advance(uint32_t c, int px) { return c == '\t' ? 40 - px % 40 : glyph(c < 32 ? 0xFFFD : c, font()).advance; }

void Editor::set(std::string s, size_t cursor) { text = std::move(s); at = from = std::min(cursor, text.size()); top = 0; goal = -1; changed = false; wrapAll(); }
void Editor::place(int nx, int ny, int nw, int nh) { const bool wide = nw != w; x = nx; y = ny; w = nw; h = nh; if (wide) wrapAll(); again(); }
void Editor::again() { for (int i = 0; i < MOST_LINES; i++) { drawn[i] = 1; cursors[i] = -9; } }

uint32_t Editor::wrap(uint32_t i) const {
    int px = 0;
    uint32_t space = 0;
    const std::string_view s = text;
    for (size_t p = i; p < s.size();) {
        const size_t here = p;
        if (s[p] == '\n') return uint32_t(p + 1);
        const uint32_t c = next(s, p);
        px += advance(c, px);
        if (c == ' ') { space = uint32_t(p); continue; }                           // they may hang over the edge
        if (px > w - 20) return space > i ? space : uint32_t(here > i ? here : p);
    }
    return uint32_t(s.size() + 1);
}
void Editor::wrapAll() {
    lines.assign(1, 0);
    for (uint32_t i = wrap(0); i <= text.size(); i = wrap(i)) lines.push_back(i);
    if (!text.empty() && text.back() == '\n' && lines.back() != text.size()) lines.push_back(uint32_t(text.size()));
    again();
}
int Editor::lineOf(size_t p) const { return int(std::upper_bound(lines.begin(), lines.end(), uint32_t(p)) - lines.begin()) - 1; }
size_t Editor::endOf(int l) const { if (size_t(l) + 1 >= lines.size()) return text.size(); const size_t e = lines[size_t(l) + 1]; return text[e - 1] == '\n' ? e - 1 : e; }
size_t Editor::lastOn(int l) const { size_t e = endOf(l); if (size_t(l) + 1 < lines.size() && e == lines[size_t(l) + 1]) e = before(text, e); return e; }
int Editor::xOf(int l, size_t p) const { int px = 0; for (size_t i = lines[size_t(l)]; i < p;) px += advance(next(text, i), px); return px; }
size_t Editor::nearest(int l, int px) const {
    size_t i = lines[size_t(l)];
    const size_t e = lastOn(l);
    for (int have = 0; i < e;) { size_t j = i; const int a = advance(next(text, j), have); if (have + a / 2 >= px) break; have += a; i = j; }
    return i;
}

void Editor::replace(size_t a, size_t b, std::string_view with) {
    if (text.size() - (b - a) + with.size() > most) return;
    const int delta = int(with.size()) - int(b - a), l = std::max(0, lineOf(a) - 2);
    text.replace(a, b - a, with);
    // Only the lines from there until they fall as they did before.
    std::vector<uint32_t> made;
    uint32_t i = lines[size_t(l)];
    size_t old = size_t(l) + 1;
    const size_t end = a + with.size();
    for (;;) {
        i = wrap(i);
        if (i > text.size()) { old = lines.size(); break; }
        while (old < lines.size() && int64_t(lines[old]) + delta < int64_t(i)) old++;
        if (i >= end && old < lines.size() && int64_t(lines[old]) + delta == int64_t(i)) break;
        made.push_back(i);
    }
    if (delta) for (size_t k = old; k < lines.size(); k++) lines[k] = uint32_t(int64_t(lines[k]) + delta);
    lines.erase(lines.begin() + l + 1, lines.begin() + long(old));
    lines.insert(lines.begin() + l + 1, made.begin(), made.end());
    at = from = end;
    goal = -1;
    changed = true;
}

bool Editor::key(const Event& e) {
    const int l = lineOf(at);
    const size_t a = std::min(at, from), b = std::max(at, from);
    const bool vertical = e.key == UP || e.key == DOWN || e.key == PAGEUP || e.key == PAGEDOWN;
    if (e.key == UP && !l && !e.shift) return false;
    if (vertical && goal < 0) goal = xOf(l, at);
    auto go = [&](size_t p) { at = p; if (!e.shift) from = p; };
    auto wordLeft = [&](size_t p) { while (p && !letter(text[p - 1])) p--; while (p && letter(text[p - 1])) p--; return p; };
    auto wordRight = [&](size_t p) { while (p < text.size() && letter(text[p])) p++; while (p < text.size() && !letter(text[p])) p++; return p; };
    if (e.ctrl) switch (e.key | 32) {
        case 'a': from = 0; at = text.size(); goal = -1; return true;
        case 'c': case 'x': if (a != b) { clip = text.substr(a, b - a); if ((e.key | 32) == 'x') replace(a, b, ""); } return true;
        case 'v': { std::string s; for (char c : clip) if (c != '\r') s += c; if (!s.empty()) replace(a, b, s); return true; }
    }
    const int last = int(lines.size()) - 1;
    switch (e.key) {
        case UP: go(l ? nearest(l - 1, goal) : 0); break;
        case DOWN: go(l < last ? nearest(l + 1, goal) : text.size()); break;
        case PAGEUP: go(nearest(std::max(0, l - shown() + 1), goal)); break;
        case PAGEDOWN: go(nearest(std::min(last, l + shown() - 1), goal)); break;
        case LEFT: go(a != b && !e.shift ? a : e.ctrl ? wordLeft(at) : before(text, at)); break;
        case RIGHT: { size_t p = at; if (p < text.size()) next(text, p); go(a != b && !e.shift ? b : e.ctrl ? wordRight(at) : p); break; }
        case HOME: go(e.ctrl ? 0 : lines[size_t(l)]); break;
        case END: go(e.ctrl ? text.size() : lastOn(l)); break;
        case BACK: if (a != b) replace(a, b, ""); else if (at) replace(e.ctrl ? wordLeft(at) : before(text, at), at, ""); break;
        case FORWARD: if (a != b) replace(a, b, ""); else if (at < text.size()) { size_t p = at; next(text, p); replace(at, p, ""); } break;
        default:
            if (e.ctrl || !(e.key == ENTER || (e.key >= ' ' && e.key < UP))) return false;
            replace(a, b, e.key == ENTER ? "\n" : utf8(uint32_t(e.key)));
    }
    if (!vertical) goal = -1;
    return true;
}

void Editor::pen(const Event& e) {
    const int l = std::clamp(top + (e.y < y + 1 ? -1 : (e.y - y - 1) / line()), 0, int(lines.size()) - 1);
    at = e.y > y + 1 + (int(lines.size()) - top) * line() ? text.size() : nearest(l, e.x - x - 10);
    if (e.kind == Event::PEN) from = at;
    goal = -1;
}

void Editor::draw(bool on) {
    const int l = lineOf(at), n = shown(), each = line();
    if (l < top) top = l;
    if (l >= top + n) top = l - n + 1;
    top = std::clamp(top, 0, std::max(0, int(lines.size()) - n));
    const size_t a = std::min(at, from), b = std::max(at, from);
    for (int i = 0; i < n; i++) {
        const int k = top + i;
        uint32_t c = 0;
        int cursor = -1, x0 = -1, x1 = -1;
        size_t s = 0, e = 0;
        if (k < int(lines.size())) {
            s = lines[size_t(k)]; e = endOf(k);
            c = 2166136261u;
            for (size_t q = s; q < e; q++) c = (c ^ uint8_t(text[q])) * 16777619u;
            if (on && k == l) cursor = xOf(k, at);
            const size_t stop = size_t(k) + 1 < lines.size() ? lines[size_t(k) + 1] : text.size();
            if (on && a < b && a < stop && b > s) { x0 = a > s ? xOf(k, a) : 0; x1 = b > e ? xOf(k, e) + 5 : xOf(k, b); c ^= uint32_t(x0 * 1021 + x1 * 7 + 13) * 2654435761u; }
        }
        if (c == drawn[i] && cursor == cursors[i]) continue;
        drawn[i] = c; cursors[i] = cursor;
        const int ly = y + 1 + i * each;
        fill(x, ly, w - 6, each, 0);
        for (size_t q = s, p = s; q <= e && s < e; q++) {
            if (q < e && text[q] != '\t') continue;
            ui::text(x + 10 + xOf(k, p), ly + size().up, std::string_view(text).substr(p, q - p), font());
            p = q + 1;
        }
        if (x1 > x0) invert(x + 10 + x0, ly, x1 - x0, each);
        if (cursor >= 0) fill(x + 9 + cursor, ly + 1, 2, each - 2, 3);
    }
    if (const int bottom = y + 1 + n * each; bottom < y + h) fill(x, bottom, w, y + h - bottom, 0);
    fill(x + w - 5, y, 4, h, 0);
    if (const int all = int(lines.size()); all > n) { const int t = std::max(12, (h - 4) * n / all); fill(x + w - 5, y + 2 + (h - 4 - t) * top / (all - n), 3, t, 2); }
}
