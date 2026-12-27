// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The list of computers to go through, and the page that one's set up on.
#include "linked.h"
#include "ui.h"
#include <algorithm>

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220, ROW = 24, FIRST = TOP + 4, ROWS = (FOOT - FIRST) / ROW;
void full() { ask("That couldn't be saved", "The card may be full, locked or out of its slot.", "OK"); }

class List {
public:
    explicit List(Linked::For f) : what(f) { l.load(); toUsed(); }

    int run() {
        draw();
        while (!done) {
            Event e = wait();
            if (e.kind == Event::PEN && e.y >= FIRST && e.y < FIRST + ROWS * ROW) { if (const int k = first + (e.y - FIRST) / ROW; k < count()) { at = k; rows(); pick(); } continue; }
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_MENU || e.key == DO_CLIP) {
                const bool one = computer();
                std::vector<Item> I{{"Add another\u2026", 'n', true}};
                if (one) { I.push_back({"Change this one\u2026", 'e', true}); I.push_back({"Delete this one", 'd', true}); if (what) I.push_back({"Use it for everything", 'a', true}); }
                e = menu(I.data(), int(I.size()));
            }
            if (isGo(e.key)) return e.key;
            if (e.ctrl) { switch (e.key | 32) { case 'n': edit(0); break; case 'e': if (Computer* c = computer()) edit(c->n); break; case 'd': bin(); break; case 'a': if (what && computer()) everything(); break; } continue; }
            int to = at;
            switch (e.key) {
                case ESC: return go;
                case ENTER: case ' ': pick(); continue;
                case UP: to--; break;
                case DOWN: case TAB: to++; break;
                case PAGEUP: case ui::HOME: to = 0; break;
                case PAGEDOWN: case END: to = count() - 1; break;
                default: continue;
            }
            to = std::clamp(to, 0, count() - 1);
            if (to != at) { at = to; rows(); }
        }
        return go;
    }

private:
    Linked::For what;
    Linked l;
    int at = 0, first = 0, go = 0;
    bool done = false;

    // The first row's for going along with everything else, if there's something else. The last is for a new one.
    int before() const { return what ? 1 : 0; }
    int count() const { return before() + int(l.all.size()) + 1; }
    Computer* computer() { const int k = at - before(); return k >= 0 && k < int(l.all.size()) ? &l.all[size_t(k)] : nullptr; }
    void toUsed() { at = 0; for (size_t i = 0; i < l.all.size(); i++) if (l.all[i].n == l.chosen[what]) at = int(i) + before(); }

    void draw() {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, what == Linked::WEB ? "The computer that Web goes through" : what == Linked::MAIL ? "The computer that Email goes through" : "Connections", BOLD);
        invert(0, 0, W, TOP - 1);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Enter uses it    Menu: add, change and delete    Esc leaves it as it is", SMALL, 2);
        rows();
    }
    void rows() {
        if (at < first) first = at;
        if (at >= first + ROWS) first = at - ROWS + 1;
        for (int i = 0; i < ROWS; i++) {
            const int y = FIRST + i * ROW, k = first + i;
            fill(0, y, W, ROW, 0);
            if (k >= count()) continue;
            std::string name, about;
            bool used = false;
            if (k < before()) {
                Computer* c = l.find(l.chosen[Linked::ALL]);
                name = "The same as everything else"; about = c ? c->called() : "Nothing yet";
                used = !l.find(l.chosen[what]);
            } else if (k == count() - 1) name = "Add another\u2026";
            else {
                const Computer& c = l.all[size_t(k - before())];
                name = c.called();
                about = !c.wifi ? "Cable" : "WiFi, " + c.address;
                if (c.fresh) about += ", not tried yet";
                if (!what) { for (int j = 1; j < 3; j++) if (l.chosen[j] == c.n) about += j == 1 ? "    Web" : "    Email"; }
                used = l.chosen[what] == c.n;
            }
            if (used) for (int j = 0; j < 11; j++) fill(12 + j, y + (j < 4 ? 11 + j : 18 - j), 2, 3, 3);          // a tick
            ui::text(34, y, fitted(name, 290));
            about = fitted(about, 280, SMALL);
            ui::text(W - 20 - width(about, SMALL), y + 3, about, SMALL, 2);
            if (k == at) invert(6, y, W - 12, ROW);
        }
    }
    void keep() { if (!l.keep()) full(); }
    void pick() {
        if (at == count() - 1) { edit(0); return; }
        const Computer* c = computer();
        l.chosen[what] = c ? c->n : 0;
        keep();
        done = true;
    }
    void everything() { l.chosen[Linked::ALL] = computer()->n; l.chosen[Linked::WEB] = l.chosen[Linked::MAIL] = 0; keep(); done = true; }
    void edit(int n) {
        const bool added = !n, good = editComputer(n, go);
        if (go) { done = true; return; }
        l.load();
        if (good && added) { l.chosen[what] = n; keep(); done = true; return; }                       // it's for using
        at = std::min(at, count() - 1);
        draw();
    }
    void bin() {
        const Computer* c = computer();
        if (!c) return;
        if (ask("Forget this computer?", fitted("\u201C" + c->called() + "\u201D would need pairing again.", 420), "Forget it", "Keep it") == 0) { l.remove(c->n); keep(); at = std::min(at, count() - 1); }
        draw();
    }
};
}

int connections(Linked::For what) { return List(what).run(); }

bool editComputer(int& n, int& go) {
    Linked l;
    l.load();
    Computer c;
    if (const Computer* was = l.find(n)) c = *was;
    const bool isNew = !c.n, paired = !c.pass.id.empty() && !c.fresh;
    constexpr int Y[3] = {46, 104, 162}, WIDE[3] = {300, 300, 220};
    Field f[3];
    f[0].set(c.name); f[0].most = 40;
    f[1].set(c.address); f[1].most = 120;
    f[2].most = 20;
    int on = isNew ? 1 : 0;
    const char* wrong = nullptr;
    auto fields = [&] {
        f[0].draw(24, Y[0], WIDE[0], on == 0, c.itself.empty() ? "" : c.itself.c_str());
        f[1].draw(24, Y[1], WIDE[1], on == 1, "192.168.1.50");
        f[2].draw(24, Y[2], WIDE[2], on == 2);
        fill(256, Y[2], W - 256, 24, 0);
        if (wrong) ui::text(256, Y[2] + 2, wrong, SMALL);
        else if (paired) ui::text(256, Y[2] + 2, "Leave it empty to stay paired as it is.", SMALL, 2);
    };
    auto draw = [&] {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, isNew ? "Another computer" : fitted(c.called(), 600, BOLD), BOLD);
        invert(0, 0, W, TOP - 1);
        ui::text(24, 26, "What to call it", SMALL); ui::text(340, 50, "Or leave it to say for itself.", SMALL, 2);
        ui::text(24, 84, "Its address", SMALL); ui::text(340, 108, "Link, or the web server, shows it there.", SMALL, 2);
        ui::text(24, 142, "Pairing code", SMALL); ui::text(24, 190, "It gives you one there, under Pair by WiFi. On a cable, Link does without any of this.", SMALL, 2);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Enter saves    Tab goes to the next box    Esc leaves it as it was", SMALL, 2);
        ui::text(W - 14 - width("Save", SMALL), FOOT + 1, "Save", SMALL);
        fields();
    };
    draw();
    for (;;) {
        Event e = wait();
        bool done = e.kind == Event::PEN && e.y >= FOOT && e.x > W - 80;
        if (e.kind == Event::PEN && !done) { on = e.y < 80 ? 0 : e.y < 140 ? 1 : 2; fields(); }
        if (e.kind == Event::KEY) {
            if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
            if (isGo(e.key)) { go = e.key; return false; }
            if (e.key == ESC) return false;
            if (e.key == ENTER) { if (!paired && on < 2 && f[2].text.empty()) { on++; fields(); } else done = true; }
            else if (e.key == TAB || e.key == DOWN) { on = (on + (e.shift ? 2 : 1)) % 3; fields(); }
            else if (e.key == UP) { on = (on + 2) % 3; fields(); }
            else if (e.key && f[on].key(e)) { wrong = nullptr; fields(); }
        }
        if (!done) continue;
        std::string s;
        for (char x : f[1].text) if (uint8_t(x) > 32 && x != '"') s += x; else if (x == ' ' && !s.empty() && s.back() != ',') s += ',';
        for (size_t i; (i = s.find("http://")) != std::string::npos;) s.erase(i, 7);
        for (size_t i; (i = s.find('/')) != std::string::npos;) s.erase(i, 1);
        while (!s.empty() && s.back() == ',') s.pop_back();
        const Pass code = f[2].text.empty() ? Pass{} : pairing(f[2].text);
        if (s.empty() && (c.wifi || !f[2].text.empty())) { on = 1; wrong = "It needs an address"; fields(); continue; }
        if (!f[2].text.empty() && code.id.empty()) { on = 2; wrong = "A code is twelve letters and numbers"; fields(); continue; }
        if (code.id.empty() && c.pass.id.empty()) { on = 2; wrong = "It needs one, the first time"; fields(); continue; }
        if (!code.id.empty()) { c.pass = code; c.fresh = true; c.wifi = true; }
        if (s != c.address) c.wifi = !s.empty();
        c.address = s; c.name = f[0].text;
        if (Computer* was = l.find(n)) *was = c; else n = l.add(c).n;
        if (!l.keep()) full();
        return true;
    }
}
