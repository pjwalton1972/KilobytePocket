// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "passwords.h"
#include "forms.h"
#include "hardware.h"
#include "random.h"
#include "secrets.h"
#include <cstring>
using namespace ui;

static void working(int percent) {
    static int was = -1;
    static uint32_t began = 0;
    if (percent == was) return;
    if (percent < was || !percent) began = hw::clock();
    was = percent;
    fill(24, 150, 400, 24, 0);
    ui::text(24, 150, "Working it out: " + std::to_string(percent) + "%", SMALL);
    if (hw::clock() - began > 5 && percent < 60) ui::text(24, 172, "Newer Word and Excel files take over a minute. Once it's been saved here, it's quicker", SMALL, 2);
    poll();
}

bool unlock(std::string& raw, Lock& l, const std::string& name, const char*& why) {
    l.forget();
    why = nullptr;
    if (!locks::locked(raw)) return true;
    locks::progress = working;
    for (const char* wrong = "";;) {
        if (!askWords(fitted(name, 500).c_str(), "What's its password?", l.password, true, wrong)) { l.forget(); return false; }
        std::string in;
        why = locks::open(raw, l, in);
        if (!why) { raw = std::move(in); return true; }
        if (strcmp(why, "That isn't its password")) { l.forget(); return false; }
        wrong = why; l.password.clear();
    }
}

bool choosePassword(Fat& card, Lock& l) {
    if (!l.password.empty()) {
        const int n = pick("Its password", {"Change it\u2026", "Take it away"});
        if (n < 0) return false;
        if (n == 1) { l.forget(); return true; }
    }
    std::string a, b;
    for (const char* wrong = "Nobody can open it without this, not even us: there's no way round one that's forgotten";;) {
        a.clear(); b.clear();
        if (!askWords("A password", "A new password", a, true, wrong) || !askWords("A password", "The same again", b, true)) return false;
        if (a == b) break;
        wrong = "Those weren't the same";
    }
    if (!secrets(card)) return false;                // it needs a number that can't be guessed
    l.forget();
    l.password = a;
    locks::progress = working;
    fill(0, 0, W, H, 0);
    locks::shut("", l, rnd::bytes);                  // so that it's ready for when it's saved
    return true;
}

std::string lockUp(std::string plain, Lock& l) {
    if (l.password.empty()) return plain;
    locks::progress = [](int) {};
    return locks::shut(plain, l, rnd::bytes);
}
