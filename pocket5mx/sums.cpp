// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The calculator: sums are typed as they're written, or tapped, and the ones before stay in a list.
#include "sums.h"
#include "ui.h"
#include <algorithm>
#include <vector>

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220, PAD = 372, KW = 52, KH = 38;
struct Done { std::string sum, answer; };
std::vector<Done> before;                            // it's still there when you come back
double ans = 0;

const char* const KEYS[5][5] = {{"7", "8", "9", "\u00F7", "C"}, {"4", "5", "6", "\u00D7", "("}, {"1", "2", "3", "\u2013", ")"}, {"0", ".", "%", "+", "^"}, {"sqrt", "pi", "ans", "Del", "="}};

class Sums {
public:
    int run() {
        line.most = 120;
        draw();
        for (;;) {
            Event e = wait();
            if (e.kind == Event::TICK) { header(); continue; }
            if (e.kind == Event::PEN) { tap(e.x, e.y); continue; }
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_MENU) {
                static const Item I[] = {{"Copy the answer", 'c', true}, {"Paste", 'v', true}, {"Clear the list", 'l', true}, {"Home", GO_HOME}};
                e = menu(I, 4);
            } else if (e.key == DO_CLIP) e = clipMenu();
            if (!e.key) continue;
            if (isGo(e.key) && e.key != GO_SUMS) return e.key;
            if (e.key == ESC) { if (line.text.empty() && why.empty()) return GO_HOME; line.set(""); why.clear(); input(); continue; }
            key(e);
        }
    }

private:
    Field line;
    std::string why, head;
    int back = 0;                                    // how far up the list it's looking

    void key(const Event& e) {
        if (!why.empty()) { why.clear(); input(); }
        if (e.ctrl && (e.key | 32) == 'l') { before.clear(); back = 0; tape(); return; }
        if (e.ctrl && (e.key | 32) == 'c' && line.text.empty()) { clip = showNumber(ans); return; }
        if (e.key == ENTER || e.key == '=') { equals(); return; }
        if (e.key == UP || e.key == DOWN) {
            const int n = std::clamp(back + (e.key == UP ? 1 : -1), 0, int(before.size()));
            if (n == back) return;
            back = n;
            line.set(back ? before[before.size() - size_t(back)].sum : "");
            input();
            return;
        }
        // Carrying on from the last answer.
        if (line.text.empty() && !before.empty() && !e.ctrl && (e.key == '+' || e.key == '-' || e.key == '*' || e.key == '/' || e.key == '^' || e.key == 0xD7 || e.key == 0xF7)) line.set("ans");
        if (line.key(e)) input();
    }

    void equals() {
        if (line.text.find_first_not_of(' ') == std::string::npos) return;
        double v;
        const char* w;
        if (!work(line.text, ans, v, w)) { why = w; input(); return; }
        ans = v;
        before.push_back({line.text, showNumber(v)});
        if (before.size() > 200) before.erase(before.begin());
        line.set("");
        back = 0;
        tape();
        input();
    }

    void tap(int x, int y) {
        const int c = (x - PAD) / KW, r = (y - TOP - 3) / KH;
        if (x < PAD || y < TOP + 3 || c > 4 || r > 4) {
            // A sum in the list, to use its answer.
            const int n = int(before.size()) - rows() + (y - TOP - 4) / 22;
            if (x < PAD - 8 && y >= TOP + 4 && y < TOP + 4 + rows() * 22 && n >= 0 && n < int(before.size())) { line.put(before[size_t(n)].answer); input(); }
            return;
        }
        invert(PAD + c * KW + 1, TOP + 4 + r * KH, KW - 4, KH - 4);
        const std::string k = KEYS[r][c];
        Event e{Event::KEY};
        if (!why.empty()) why.clear();
        if (k == "C") line.set("");
        else if (k == "=") equals();
        else if (k == "Del") { e.key = BACK; line.key(e); }
        else {
            if (line.text.empty() && !before.empty() && (k == "+" || k == "\u2013" || k == "\u00D7" || k == "\u00F7" || k == "^")) line.put("ans");
            line.put(k == "\u2013" ? "-" : k == "sqrt" ? "sqrt(" : k);
        }
        input();
        pad();
    }

    static constexpr int rows() { return 7; }

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        if (head == c) return;
        head = c;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "Calculator", BOLD);
        ui::text(W - 14 - width(head), 0, head);
        invert(0, 0, W, TOP - 1);
    }

    void draw() {
        head.clear();
        fill(0, TOP - 1, W, H, 0);
        header();
        fill(PAD - 8, TOP, 1, FOOT - TOP, 2);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Enter works it out    Up brings one back    Esc clears, then home", SMALL, 2);
        tape(); input(); pad();
    }

    void tape() {
        fill(0, TOP, PAD - 8, rows() * 22 + 4, 0);
        for (int i = 0; i < rows(); i++) {
            const int n = int(before.size()) - rows() + i;
            if (n < 0) continue;
            const Done& d = before[size_t(n)];
            const int y = TOP + 4 + i * 22, w = width(d.answer, BOLD);
            ui::text(PAD - 20 - w, y - 1, d.answer, BOLD);
            const std::string s = fitted(d.sum, PAD - 20 - w - 38) + "  =";
            ui::text(PAD - 30 - w - width(s), y - 1, s, TEXT, 2);
        }
        if (before.empty()) { ui::text(14, TOP + 8, "Type a sum, such as", TEXT, 2); ui::text(14, TOP + 32, "12.50 * 3 + 20%", BOLD); ui::text(14, TOP + 56, "sqrt(2)    2 pi    (3 + 4)^2", BOLD); }
    }

    void input() {
        fill(8, FOOT - 36, PAD - 24, 32, 0);
        line.draw(8, FOOT - 35, PAD - 24, true, "", 30);
        if (why.empty()) return;
        fill(10, FOOT - 33, PAD - 28, 26, 0);
        ui::text(16, FOOT - 32, why, BOLD, 3, PAD - 20);
    }

    void pad() {
        for (int r = 0; r < 5; r++) for (int c = 0; c < 5; c++) {
            const int x = PAD + c * KW, y = TOP + 3 + r * KH;
            fill(x, y, KW - 2, KH - 2, 0);
            frame(x, y, KW - 2, KH - 2, c == 4 || c == 3 ? 3 : 2);
            ui::text(x + (KW - 2 - width(KEYS[r][c], BOLD)) / 2, y + 6, KEYS[r][c], BOLD);
        }
    }
};
}

int sums() { return Sums().run(); }
