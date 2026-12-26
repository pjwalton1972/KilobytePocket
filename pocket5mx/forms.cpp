// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "forms.h"
#include <algorithm>
#include <cstdlib>
using namespace ui;

namespace {
constexpr int TOP = 24, FOOT = 220, ROW = 24, ROWS = 8;
void page(const char* title, const char* foot, const char* does) {
    fill(0, 0, W, H, 0);
    ui::text(10, 0, title, BOLD);
    invert(0, 0, W, TOP - 1);
    fill(0, FOOT, W, 1, 2);
    ui::text(10, FOOT + 1, foot, SMALL, 2);
    if (does) ui::text(W - 14 - width(does, SMALL), FOOT + 1, does, SMALL);
}
void bar(int n, int top) {
    fill(W - 5, TOP, 5, FOOT - TOP, 0);
    if (n <= ROWS) return;
    const int tall = ROWS * ROW, h = std::max(12, tall * ROWS / n);
    fill(W - 5, TOP + 2 + (tall - h) * top / (n - ROWS), 3, h, 2);
}
}

int pick(const char* title, const std::vector<std::string>& names, int on) {
    const int n = int(names.size());
    if (!n) return -1;
    int top = 0;
    on = std::clamp(on, 0, n - 1);
    page(title, "Enter chooses    Esc doesn't", nullptr);
    auto draw = [&] {
        top = std::clamp(top, std::max(0, on - ROWS + 1), on);
        for (int i = 0; i < ROWS; i++) {
            const int y = TOP + 2 + i * ROW, k = top + i;
            fill(0, y, W - 6, ROW, 0);
            if (k >= n) continue;
            ui::text(24, y, fitted(names[size_t(k)], W - 60));
            if (k == on) invert(6, y, W - 16, ROW);
        }
        bar(n, top);
    };
    draw();
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::PEN) {
            const int k = top + (e.y - TOP - 2) / ROW;
            if (e.y >= FOOT) return -1;
            if (e.y >= TOP + 2 && k < n) return k;
        }
        if (e.kind != Event::KEY || !e.key) continue;
        const int was = on;
        switch (e.key) {
            case ESC: return -1;
            case ENTER: case ' ': return on;
            case UP: on = std::max(0, on - 1); break;
            case DOWN: case TAB: on = std::min(n - 1, on + 1); break;
            case PAGEUP: on = std::max(0, on - ROWS + 1); break;
            case PAGEDOWN: on = std::min(n - 1, on + ROWS - 1); break;
            case HOME: on = 0; break;
            case END: on = n - 1; break;
            default:
                if (isGo(e.key)) return -1;
                for (int k = 1; k <= n; k++) if (const std::string& s = names[size_t((on + k) % n)]; !s.empty() && (s[0] | 32) == (e.key | 32)) { on = (on + k) % n; break; }
        }
        if (on != was) draw();
    }
}

bool form(const char* title, std::vector<FormRow>& rows) {
    constexpr int BOX = 250, WIDE = 260;
    const int n = int(rows.size());
    int top = 0, on = 0;
    page(title, "Left and right change it    Up and down    Esc doesn't", "Done");
    auto draw = [&](int k) {
        const int y = TOP + 2 + (k - top) * ROW;
        fill(0, y, W - 6, ROW, 0);
        if (k >= n) return;
        const FormRow& r = rows[size_t(k)];
        ui::text(24, y, r.label, k == on ? BOLD : TEXT);
        frame(BOX, y + 1, WIDE, ROW - 3, k == on ? 3 : 2);
        const std::string s = r.names.empty() ? r.show ? r.show(r.value) : std::to_string(r.value) : r.names[size_t(std::clamp<int>(r.value, 0, int(r.names.size()) - 1))];
        ui::text(BOX + (WIDE - width(fitted(s, WIDE - 50))) / 2, y, fitted(s, WIDE - 50));
        for (int i = 0; i < 5; i++) { fill(BOX + 8 + i, y + 11 - i, 1, i * 2 + 1, 3); fill(BOX + WIDE - 9 - i, y + 11 - i, 1, i * 2 + 1, 3); }
        if (k == on) invert(BOX + 1, y + 2, WIDE - 2, ROW - 5);
    };
    auto all = [&] { top = std::clamp(top, std::max(0, on - ROWS + 1), on); for (int i = 0; i < ROWS; i++) draw(top + i); bar(n, top); };
    auto change = [&](int by) {
        FormRow& r = rows[size_t(on)];
        if (!r.names.empty()) { const int m = int(r.names.size()); r.value = (r.value % m + (by > 0 ? 1 : m - 1)) % m; }
        else {                                       // to the next whole step, wherever it is now
            const int s = r.step, was = r.value;
            int v = was + by * s;
            if (was % s) { v = was / s * s; if (by > 0 ? v <= was : v >= was) v += by > 0 ? s : -s; }
            r.value = std::clamp(v, r.least, r.most);
        }
        draw(on);
    };
    all();
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::PEN) {
            if (e.y >= FOOT) { if (e.x > W - 100) return true; continue; }
            const int k = top + (e.y - TOP - 2) / ROW;
            if (e.y < TOP + 2 || k >= n) continue;
            if (k != on) { const int was = on; on = k; draw(was); draw(on); }
            if (e.x >= BOX && e.x < BOX + WIDE) change(e.x < BOX + WIDE / 2 ? -1 : 1);
            continue;
        }
        if (e.kind != Event::KEY || !e.key) continue;
        const int was = on, first = top;
        switch (e.key) {
            case ESC: return false;
            case ENTER: return true;
            case LEFT: change(e.ctrl ? -5 : -1); continue;
            case RIGHT: case ' ': change(e.ctrl ? 5 : 1); continue;
            case UP: on = std::max(0, on - 1); break;
            case DOWN: case TAB: on = std::min(n - 1, on + 1); break;
            case HOME: case PAGEUP: on = 0; break;
            case END: case PAGEDOWN: on = n - 1; break;
            default: if (isGo(e.key)) return false; continue;
        }
        if (on == was) continue;
        if (on < first || on >= first + ROWS) all(); else { draw(was); draw(on); }
    }
}

bool askWords(const char* title, const char* label, std::string& words, bool secret, const char* more) {
    Field f;
    f.most = 40;
    f.secret = secret;
    f.set(words);
    page(title, "Enter when it's right    Esc doesn't", "Done");
    ui::text(24, 60, label, BOLD);
    ui::text(24, 118, more, SMALL);
    for (;;) {
        f.draw(24, 86, 420, true);
        Event e = wait();
        if (e.kind == Event::PEN && e.y >= FOOT && e.x > W - 100) e = {Event::KEY, ENTER};
        if (e.kind != Event::KEY) continue;
        if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
        if (!e.key) continue;
        if (e.key == ESC || isGo(e.key)) return false;
        if (e.key == ENTER) { while (!secret && !f.text.empty() && f.text.back() == ' ') f.text.pop_back(); if (f.text.empty()) return false; words = f.text; return true; }
        f.key(e);
    }
}
