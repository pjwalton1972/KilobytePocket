// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "secrets.h"
#include "fat.h"
#include "random.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>

namespace {
using namespace ui;
constexpr const char *FOLDER = "SSH", *SEED = "SEED.DAT";
constexpr int TOP = 24;

bool keep(Fat& card) { const Now t = now(); card.makeFolder(FOLDER, t.dos); return card.write(FOLDER, SEED, rnd::forNextTime(), t.dos); }

// Numbers that can't be guessed need something to be made of, and a new card has none.
bool scribble() {
    fill(0, 0, W, H, 0);
    ui::text(10, 0, "Before the first time", BOLD);
    invert(0, 0, W, TOP - 1);
    ui::text(24, 36, "Scribble here with the pen, or press lots of keys", BOLD);
    ui::text(24, 64, "It makes the secret numbers that keep what you type private. It's only needed once.", SMALL, 2);
    frame(24, 88, W - 48, 100, 2);
    int was = -1, x = 0, y = 0;
    for (;;) {
        if (const int p = rnd::percent(); p != was) { was = p; frame(24, 196, W - 48, 14, 3); fill(26, 198, (W - 52) * p / 100, 10, 3); }
        if (rnd::ready()) return true;
        const Event e = wait();
        if (e.kind == Event::KEY && (e.key == ESC || isGo(e.key))) return false;
        if (e.kind == Event::PEN) { x = e.x; y = e.y; }
        if (e.kind == Event::MOVE) {
            const int n = std::max({abs(e.x - x), abs(e.y - y), 1});
            for (int i = 0; i <= n; i++) { const int px = x + (e.x - x) * i / n, py = y + (e.y - y) * i / n; if (px > 26 && px < W - 28 && py > 90 && py < 185) fill(px, py, 2, 2, 3); }
            x = e.x; y = e.y;
        }
    }
}

}

bool secretsReady(Fat& card) {
    static bool read = false;
    // What was kept of last time's is used once, and there's something new in its place before it is.
    if (std::string s; !read && card.read(FOLDER, SEED, s, 32) && s.size() == 32) { rnd::stir(s); if (keep(card)) rnd::enough(); }
    read = true;
    return rnd::ready();
}
bool secrets(Fat& card) {
    if (secretsReady(card)) return true;
    if (!scribble()) return false;
    keep(card);
    return true;
}
void keepSecrets(Fat& card) { keep(card); }
