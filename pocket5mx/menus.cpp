// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "menus.h"
#include "hardware.h"
#include <algorithm>
#include <cstring>
using namespace ui;

int MenuBar::left(int i) const { int x = 4; for (int k = 0; k < i; k++) x += width(menus[k].name) + 18; return x; }

void MenuBar::draw(std::string_view title, std::string_view right) const {
    fill(0, 0, W, TALL, 0);
    for (int i = 0; i < count; i++) ui::text(left(i) + 9, 0, menus[i].name);
    int r = W - 14;
    if (!right.empty()) { r -= width(right); ui::text(r, 0, right); r -= 18; }
    const std::string t = fitted(title, r - left(count) - 10, BOLD);
    ui::text(r - width(t, BOLD), 0, t, BOLD);
    invert(0, 0, W, TALL);
}

int MenuBar::at(int x, int y) const { if (y >= TALL) return -1; for (int i = 0; i < count; i++) if (x >= left(i) && x < left(i + 1)) return i; return -1; }
int MenuBar::letter(int key) const { for (int i = 0; i < count; i++) if ((menus[i].name[0] | 32) == (key | 32)) return i; return -1; }

int MenuBar::open(int which) const {
    static uint8_t kept[hw::LINE * hw::HEIGHT];
    memcpy(kept, hw::screen, sizeof kept);
    int on = 0, x = 0, w = 0, h = 0, each = 22;
    const DropDown* m = nullptr;
    auto row = [&](int i) {
        const Choice& c = m->choices[i];
        const int y = TALL + 3 + i * each;
        fill(x + 3, y, w - 6, each, 0);
        if (c.line) fill(x + 3, y, w - 6, 1, 1);
        ui::text(x + 12, y + (each - 24) / 2, c.label);
        ui::text(x + w - 12 - width(c.keys, SMALL), y + (each - 20) / 2, c.keys, SMALL, i == on ? 3 : 2);
        if (i == on) invert(x + 3, y + 1, w - 6, each - 1);
    };
    auto show = [&](int i) {
        memcpy(hw::screen, kept, sizeof kept);
        which = i; m = &menus[i]; on = 0;
        w = 110;
        for (int k = 0; k < m->n; k++) w = std::max(w, width(m->choices[k].label) + width(m->choices[k].keys, SMALL) + (m->choices[k].keys[0] ? 48 : 28));
        each = std::min(22, (H - TALL - 12) / m->n); h = m->n * each + 6;
        x = std::min(left(i), W - w - 8);
        invert(left(i), 1, width(m->name) + 18, TALL - 2);
        fill(x + 4, TALL + 4, w, h, 2); fill(x, TALL, w, h, 0); frame(x, TALL, w, h, 3); frame(x + 1, TALL, w - 2, h - 1, 3);
        for (int k = 0; k < m->n; k++) row(k);
    };
    auto move = [&](int to) { if (to == on) return; const int was = on; on = to; row(was); row(on); };
    auto done = [&](int does) { memcpy(hw::screen, kept, sizeof kept); return does; };
    show(which);
    bool slid = false;                               // the pen's been moved from the strip to one of them
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::KEY) {
            const int n = m->n;
            switch (e.key) {
                case ESC: case DO_MENU: case DO_CLIP: return done(0);
                case ENTER: case ' ': return done(m->choices[on].does);
                case UP: move((on + n - 1) % n); break;
                case DOWN: case TAB: move((on + 1) % n); break;
                case LEFT: show((which + count - 1) % count); break;
                case RIGHT: show((which + 1) % count); break;
                default:
                    if (isGo(e.key)) return done(e.key);
                    for (int k = 1; k <= n; k++) if ((m->choices[(on + k) % n].label[0] | 32) == (e.key | 32)) { move((on + k) % n); break; }
            }
            continue;
        }
        if (e.kind != Event::PEN && e.kind != Event::MOVE && e.kind != Event::UP) continue;
        const int other = at(e.x, e.y), i = e.y < TALL + 3 ? -1 : (e.y - TALL - 3) / each;
        const bool in = e.x >= x && e.x < x + w && i >= 0 && i < m->n;
        if (e.kind == Event::UP) { if (in && slid) return done(m->choices[i].does); slid = true; continue; }
        if (other >= 0) { if (other != which) show(other); else if (e.kind == Event::PEN) return done(0); continue; }
        if (in) { slid = true; move(i); } else if (e.kind == Event::PEN) return done(0);
    }
}
