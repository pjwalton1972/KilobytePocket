// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "code.h"
#include "screen.h"
#include <algorithm>
#include <cstring>
using namespace ui;

namespace {
const char* const WORDS[] = {"absolute", "and", "array", "asm", "begin", "case", "const", "constructor", "destructor", "div", "do", "downto", "else", "end", "external", "file", "for", "forward", "function", "goto", "if", "implementation", "in", "inherited", "inline", "interface", "label", "mod",
    "nil", "not", "object", "of", "or", "packed", "private", "procedure", "program", "record", "repeat", "set", "shl", "shr", "string", "then", "to", "type", "unit", "until", "uses", "var", "virtual", "while", "with", "xor"};
bool letter(char c) { return uint8_t(c) >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '_'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
bool reserved(std::string_view w) {
    if (w.size() < 2 || w.size() > 14) return false;
    char b[16];
    for (size_t i = 0; i < w.size(); i++) b[i] = lower(w[i]);
    const std::string_view s(b, w.size());
    return std::binary_search(std::begin(WORDS), std::end(WORDS), s, [](std::string_view a, std::string_view c) { return a < c; });
}
constexpr int TAB_STOP = 8, IN = 2, MARGIN = 6;
constexpr size_t KEPT = 60000;
}

// How much room each letter has. The smallest could do with a little more between its lines.
void CodeEditor::cell(int& w, int& h) const { Screen::letterSize(size, w, h); h += size < 2; }

int CodeEditor::lineOf(size_t p) const { return int(std::upper_bound(lines.begin(), lines.end(), uint32_t(p)) - lines.begin()) - 1; }
int CodeEditor::columnOf(int l, size_t p) const { int c = 0; for (size_t i = lines[size_t(l)]; i < p;) { if (text[i] == '\t') { c += TAB_STOP - c % TAB_STOP; i++; } else { next(text, i); c++; } } return c; }
size_t CodeEditor::nearest(int l, int column) const {
    const size_t e = endOf(l);
    size_t i = lines[size_t(l)];
    for (int c = 0; i < e && c < column;) { size_t n = i; const int w = text[i] == '\t' ? TAB_STOP - c % TAB_STOP : 1; next(text, n); if (c + w > column) break; c += w; i = std::min(n, e); }
    return i;
}

// Goes through a line to see how each of its bytes looks, and says what the next one begins in the middle of.
uint8_t CodeEditor::read(int l, uint8_t in, std::vector<uint8_t>* looks) const {
    size_t i = lines[size_t(l)];
    const size_t first = i, e = endOf(l);
    if (looks) looks->assign(e - i, 0);
    auto look = [&](size_t a, size_t b, uint8_t v) { if (looks) for (; a < b; a++) (*looks)[a - first] = v; };
    while (i < e) {
        const size_t a = i;
        if (in) {
            const size_t n = in == 1 ? text.find('}', i) : text.find("*)", i);
            const bool ends = n < e;
            i = ends ? n + in : e;
            look(a, i, Screen::DIM);
            if (!ends) return in;
            in = 0;
            continue;
        }
        const char c = text[i];
        if (c == '{') { in = 1; look(i, i + 1, Screen::DIM); i++; continue; }
        if (c == '(' && i + 1 < e && text[i + 1] == '*') { in = 2; look(i, i + 2, Screen::DIM); i += 2; continue; }
        if (c == '\'') { i++; while (i < e && text[i] != '\'') i++; i += i < e; continue; }
        if (letter(c)) { while (i < e && letter(text[i])) i++; if (looks && reserved(std::string_view(text).substr(a, i - a))) look(a, i, Screen::BOLD); continue; }
        i++;
    }
    return in;
}
void CodeEditor::readFrom(int l, int to) {
    for (; size_t(l) + 1 < lines.size(); l++) {
        const uint8_t n = read(l, inside[size_t(l)], nullptr);
        if (l >= to && inside[size_t(l) + 1] == n) break;
        inside[size_t(l) + 1] = n;
    }
}

void CodeEditor::set(std::string s, size_t cursor) {
    text = std::move(s);
    lines.assign(1, 0);
    for (size_t i = 0; (i = text.find('\n', i)) != text.npos;) lines.push_back(uint32_t(++i));
    inside.assign(lines.size(), 0);
    readFrom(0, int(lines.size()));
    at = from = std::min(cursor, text.size());
    top = left = 0; goal = -1; changed = false;
    changes.clear(); undone = kept = 0;
    marks.clear(); here = -1;
    again();
}
void CodeEditor::place(int a, int b) { y0 = a; y1 = b; again(); }

bool CodeEditor::marked(int l) const { return std::binary_search(marks.begin(), marks.end(), l); }
void CodeEditor::mark(int l) { auto i = std::lower_bound(marks.begin(), marks.end(), l); if (i != marks.end() && *i == l) marks.erase(i); else marks.insert(i, l); }

void CodeEditor::change(size_t a, size_t b, std::string_view with) {
    const int la = lineOf(a), lb = lineOf(b);
    const int64_t by = int64_t(with.size()) - int64_t(b - a);
    text.replace(a, b - a, with);
    if (by) for (size_t i = size_t(lb) + 1; i < lines.size(); i++) lines[i] = uint32_t(int64_t(lines[i]) + by);
    std::vector<uint32_t> made;
    for (size_t i = 0; (i = with.find('\n', i)) != with.npos;) made.push_back(uint32_t(a + ++i));
    if (!marks.empty() && (la != lb || !made.empty())) {
        const bool before_ = a == lines[size_t(la)] && la == lb;      // it's all pushed down
        std::vector<int> now;
        for (int m : marks) { if (m > la || (m == la && before_)) m = m <= lb && !(m == la && before_) ? la : m + int(made.size()) - (lb - la); if (now.empty() || now.back() != m) now.push_back(m); }
        marks = std::move(now);
    }
    const size_t gone = size_t(lb - la), n = made.size(), first = size_t(la) + 1;
    if (gone > n) { lines.erase(lines.begin() + long(first + n), lines.begin() + long(first + gone)); inside.erase(inside.begin() + long(first + n), inside.begin() + long(first + gone)); }
    else if (n > gone) { lines.insert(lines.begin() + long(first + gone), n - gone, 0); inside.insert(inside.begin() + long(first + gone), n - gone, 0); }
    std::copy(made.begin(), made.end(), lines.begin() + long(first));
    readFrom(la, la + int(n));
    at = from = a + with.size();
    goal = -1;
    changed = true;
}
void CodeEditor::replace(size_t a, size_t b, std::string_view with, bool typing) {
    if (a == b && with.empty()) return;
    if (text.size() - (b - a) + with.size() > MOST) return;
    changes.resize(changes.size() - undone); undone = 0;
    // One letter after another is all one change.
    if (typing && a == b && !changes.empty() && changes.back().typing && changes.back().at + changes.back().is.size() == a && changes.back().is.size() < 60) { changes.back().is += with; kept += with.size(); }
    else { changes.push_back({a, text.substr(a, b - a), std::string(with), typing}); kept += b - a + with.size() + 40; }
    while (kept > KEPT && changes.size() > 1) { kept -= std::min(kept, changes[0].was.size() + changes[0].is.size() + 40); changes.erase(changes.begin()); }
    change(a, b, with);
}
void CodeEditor::undo(bool back) {
    if (back ? undone >= changes.size() : !undone) return;
    const Change& c = changes[changes.size() - (back ? undone + 1 : undone)];
    const std::string s = back ? c.was : c.is;
    const size_t a = c.at, n = back ? c.is.size() : c.was.size();
    if (back) undone++; else undone--;
    change(a, a + n, s);
}

void CodeEditor::go(int l, int column) {
    l = std::clamp(l, 0, count() - 1);
    go(std::min(size_t(lines[size_t(l)]) + size_t(std::max(0, column)), endOf(l)));
}

bool CodeEditor::find(const std::string& what, bool fromHere) {
    if (what.empty() || what.size() > text.size()) return false;
    const size_t start = std::min(at, from) + (fromHere ? 0 : 1), last = text.size() - what.size();
    const char a = lower(what[0]);
    for (size_t k = 0; k <= last; k++) {
        const size_t p = (start + k) % (last + 1);
        if (lower(text[p]) != a) continue;
        size_t i = 1;
        while (i < what.size() && lower(text[p + i]) == lower(what[i])) i++;
        if (i == what.size()) { from = p; at = p + i; goal = -1; return true; }
    }
    return false;
}

bool CodeEditor::key(const Event& e) {
    const int l = lineOf(at);
    const size_t a = std::min(at, from), b = std::max(at, from), start = lines[size_t(l)];
    int w, h;
    cell(w, h);
    const int page = std::max(1, (y1 - y0) / h - 1), last = count() - 1;
    const bool vertical = e.key == UP || e.key == DOWN || e.key == PAGEUP || e.key == PAGEDOWN;
    if (vertical && goal < 0) goal = columnOf(l, at);
    auto move = [&](size_t p) { at = p; if (!e.shift) from = p; };
    auto wordLeft = [&](size_t p) { while (p && !letter(text[p - 1])) p--; while (p && letter(text[p - 1])) p--; return p; };
    auto wordRight = [&](size_t p) { while (p < text.size() && letter(text[p])) p++; while (p < text.size() && !letter(text[p])) p++; return p; };
    size_t dent = start;                             // where what's written on this line begins
    while (dent < endOf(l) && text[dent] == ' ') dent++;
    if (e.ctrl) switch (e.key | 32) {
        case 'a': from = 0; at = text.size(); goal = -1; return true;
        case 'c': case 'x': if (a != b) { clip = text.substr(a, b - a); if ((e.key | 32) == 'x') replace(a, b, ""); } return true;
        case 'v': { std::string s; for (char c : clip) if (c != '\r') s += c; replace(a, b, s); return true; }
        case 'z': undo(); return true;
        case 'y': undo(false); return true;
    }
    switch (e.key) {
        case UP: move(l ? nearest(l - 1, goal) : 0); break;
        case DOWN: move(l < last ? nearest(l + 1, goal) : text.size()); break;
        case PAGEUP: top = std::max(0, top - page); move(nearest(std::max(0, l - page), goal)); break;
        case PAGEDOWN: top = std::min(std::max(0, last - page), top + page); move(nearest(std::min(last, l + page), goal)); break;
        case LEFT: move(a != b && !e.shift ? a : e.ctrl ? wordLeft(at) : before(text, at)); break;
        case RIGHT: { size_t p = at; if (p < text.size()) next(text, p); move(a != b && !e.shift ? b : e.ctrl ? wordRight(at) : p); break; }
        case HOME: move(e.ctrl ? 0 : at == dent ? start : dent); break;
        case END: move(e.ctrl ? text.size() : endOf(l)); break;
        case BACK:
            if (a != b) replace(a, b, "");
            else if (e.ctrl) replace(wordLeft(at), at, "");
            else if (at > start && at == dent) {     // back to under whatever this is in
                const size_t n = at - start;
                size_t to = 0;
                for (int k = l - 1; k >= 0; k--) { size_t d = lines[size_t(k)]; const size_t s = d, z = endOf(k); while (d < z && text[d] == ' ') d++; if (d < z && d - s < n) { to = d - s; break; } }
                replace(start + to, at, "");
            } else if (at) replace(before(text, at), at, "");
            break;
        case FORWARD: if (a != b) replace(a, b, ""); else if (at < text.size()) { size_t p = at; next(text, p); replace(at, p, ""); } break;
        case TAB: {
            // Everything that's chosen goes in, or comes out again with Shift.
            if (a != b && text.find('\n', a) < b) {
                const int l0 = lineOf(a); int l1 = lineOf(b); if (l1 > l0 && b == lines[size_t(l1)]) l1--;
                const size_t s = lines[size_t(l0)], z = endOf(l1);
                std::string n;
                for (int k = l0; k <= l1; k++) {
                    size_t p = lines[size_t(k)]; const size_t q = endOf(k);
                    if (e.shift) for (int i = 0; i < IN && p < q && text[p] == ' '; i++) p++; else if (p < q) n += std::string(IN, ' ');
                    n += text.substr(p, q - p);
                    if (k < l1) n += '\n';
                }
                replace(s, z, n);
                from = s;
                break;
            }
            if (e.shift) break;
            replace(a, b, std::string(size_t(IN - columnOf(lineOf(a), a) % IN), ' '));
            break;
        }
        case ENTER: {
            const size_t la = lines[size_t(lineOf(a))];
            size_t d = la;
            while (d < a && text[d] == ' ') d++;
            replace(a, b, "\n" + std::string(d - la, ' '));
            break;
        }
        default:
            if (e.ctrl || e.key < ' ' || e.key >= UP) return false;
            replace(a, b, utf8(uint32_t(e.key)), true);
    }
    if (!vertical) goal = -1;
    return true;
}

void CodeEditor::pen(const Event& e) {
    int w, h;
    cell(w, h);
    int l = top + (e.y < y0 ? -1 : (e.y - y0) / h);
    l = std::clamp(l, 0, count() - 1);
    at = nearest(l, std::max(0, left + (e.x - MARGIN + w / 2) / w));
    if (e.kind == Event::PEN && !e.shift) from = at;
    goal = -1;
}

void CodeEditor::middle() { int w, h; cell(w, h); top = std::max(0, line() - (y1 - y0) / h / 2); }

void CodeEditor::draw() {
    int w, h;
    cell(w, h);
    const int rows = std::min((y1 - y0) / h, 32), cols = (W - MARGIN) / w, l = lineOf(at), c = columnOf(l, at);
    if (l < top) top = l;
    if (l >= top + rows) top = l - rows + 1;
    top = std::clamp(top, 0, std::max(0, count() - 1));
    if (c < left) left = std::max(0, c - 8) / 8 * 8;
    if (c >= left + cols - 1) left = (c - cols + 9) / 8 * 8;
    if (c < cols - 1 && left && from == at) left = 0;
    const size_t a = std::min(at, from), b = std::max(at, from);
    std::vector<uint8_t> looks;
    for (int i = 0; i < rows; i++) {
        const int k = top + i, y = y0 + i * h;
        uint32_t check = 2166136261u + uint32_t(left) * 31;
        size_t s = 0, e = 0;
        if (k < count()) {
            s = lines[size_t(k)]; e = endOf(k);
            for (size_t q = s; q < e; q++) check = (check ^ uint8_t(text[q])) * 16777619u;
            check = (check ^ inside[size_t(k)]) * 16777619u;
            if (k == l) check = (check ^ uint32_t(c + 7)) * 16777619u;
            check = (check ^ uint32_t((k == here) * 2 + marked(k))) * 16777619u;
            if (a < b && a <= e && b > s) check = (check ^ uint32_t((a > s ? a - s : 0) * 997 + (std::min(b, e + 1) - s) * 13 + 3)) * 16777619u;
        } else check = 5;
        if (check < 2) check = 2;
        if (check == drawn[i].check) continue;
        drawn[i].check = check;
        fill(0, y, W, h, 0);
        if (k >= count()) continue;
        read(k, inside[size_t(k)], &looks);
        int x = -left;
        for (size_t q = s; q < e && x < cols;) {
            const bool in = q >= a && q < b;
            const uint8_t look = uint8_t(looks[q - s] | (in ? Screen::REVERSE : 0));
            const int n = text[q] == '\t' ? TAB_STOP - (x + left) % TAB_STOP : 1;
            const uint32_t ch = next(text, q);
            for (int j = 0; j < n; j++, x++) if (x >= 0 && x < cols && (ch > ' ' || in)) Screen::drawLetter(size, MARGIN + x * w, y, ch == '\t' ? ' ' : uint16_t(ch > 0xFFFF ? 0xFFFD : ch), look);
        }
        if (e >= a && e < b && x >= 0 && x < cols) fill(MARGIN + x * w, y, w / 2, h, 3);
        if (marked(k)) fill(0, y + 2, 4, h - 4, 3);
        if (k == here) { invert(MARGIN - 1, y, W, h); continue; }
        if (k == l) fill(MARGIN + (c - left) * w - 1, y, 2, h, 3);
    }
    if (const int under = y0 + rows * h; under < y1) fill(0, under, W, y1 - under, 0);
}
