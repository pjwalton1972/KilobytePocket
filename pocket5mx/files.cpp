// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "files.h"
#include "fat.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220, ROW = 21, ROWS = (FOOT - TOP - 4) / ROW;

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
int kindOf(const FileUse& u, const std::string& n) {
    for (size_t k = 0; k < u.kinds.size(); k++) {
        const size_t l = strlen(u.kinds[k].end);
        if (n.size() > l && std::equal(n.end() - long(l), n.end(), u.kinds[k].end, [](char a, char b) { return lower(a) == b; })) return int(k);
    }
    return -1;
}
bool sameName(const std::string& a, const std::string& b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); }); }
}

std::string freshName(Fat& card, const std::string& folder, std::string words, const std::string& end) {
    std::string stem;
    for (size_t i = 0; i < words.size() && stem.size() < 40;) {
        const size_t s = i;
        const uint32_t c = next(words, i);
        if (c < ' ' || c == 127) { stem += ' '; continue; }
        if (c < 128 && strchr("\"*/:<>?\\|", int(c))) continue;
        stem += words.substr(s, i - s);
    }
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    while (!stem.empty() && (stem[0] == ' ' || stem[0] == '.')) stem.erase(0, 1);
    if (stem.empty()) stem = "Untitled";
    std::vector<Fat::Entry> files;
    card.list(folder, files);
    for (int n = 1;; n++) {
        const std::string name = stem + (n > 1 ? " " + std::to_string(n) : "") + end;
        if (std::none_of(files.begin(), files.end(), [&](const Fat::Entry& f) { return sameName(f.name, name); })) return name;
    }
}

Chosen chooseFile(Fat& card, const FileUse& use, FilePlace& place, int& go, std::string& note) {
    struct One { FilePlace at; uint32_t when; int kind; std::string name; bool going; };
    std::vector<One> all;
    static int chosen; static const void* of;        // where it was, if it's the same program's
    bool fresh = of != use.folder;
    if (fresh) { of = use.folder; chosen = 1; }      // the newest
    // As it's put in order.
    auto plain = [](const std::string& n) { std::string x; for (char c : n) x += lower(c); return x.compare(0, 4, "the ") ? x : x.substr(4); };
    int top = 0;
    auto load = [&] {
        all.clear();
        std::vector<Fat::Entry> l;
        uint32_t newest = 0; std::string last;       // the one that was being used last
        for (const char* folder : {use.folder, ""}) {
            if (!card.list(folder, l)) continue;
            for (auto& f : l) if (const int k = kindOf(use, f.name); !f.folder && k >= 0 && f.name[0] != '~') {
                std::string n = f.name.substr(0, f.name.size() - strlen(use.kinds[size_t(k)].end));
                if (use.called) n = use.called(n);
                bool on = false;
                if (use.going) { const std::string g = f.name.substr(0, f.name.rfind('.')) + use.going; for (auto& x : l) if (sameName(x.name, g)) { on = true; if (x.when >= newest) { newest = x.when; last = f.name; } } }
                all.push_back({{folder, f.name}, f.when, k, std::move(n), on});
            }
        }
        std::stable_sort(all.begin(), all.end(), [&](const One& a, const One& b) { if (!use.called) return a.when > b.when; const std::string x = plain(a.name), y = plain(b.name); return x < y; });
        if (fresh && use.called) for (size_t i = 0; i < all.size(); i++) if (all[i].at.name == last) chosen = int(i) + 1;
        fresh = false;
        if (!place.name.empty()) for (size_t i = 0; i < all.size(); i++) if (all[i].at.name == place.name && all[i].at.folder == place.folder) chosen = int(i) + 1;
        chosen = std::clamp(chosen, 0, int(all.size()));
    };
    std::string head;
    auto header = [&] {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        if (head == c) return;
        head = c;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, use.title, BOLD);
        ui::text(W - 14 - width(head), 0, head);
        invert(0, 0, W, TOP - 1);
    };
    auto foot = [&] {
        fill(0, FOOT, W, H - FOOT, 0);
        fill(0, FOOT, W, 1, 2);
        if (!note.empty()) { const std::string s = fitted(note, W - 24, SMALL); ui::text(10, FOOT + 1, s, SMALL); ui::text(11, FOOT + 1, s, SMALL); return; }
        const char* f = "Enter opens    Ctrl+N new    Ctrl+D deletes    Esc home";
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
    };
    auto row = [&](int n) {
        const int y = TOP + 2 + (n - top) * ROW;
        if (n < top || n >= top + ROWS) return;
        fill(0, y, W - 6, ROW, 0);
        if (n > int(all.size())) return;
        if (!n) { ui::text(14, y - 1, "+", BOLD); ui::text(36, y - 1, use.fresh, BOLD); }
        else {
            const One& o = all[size_t(n - 1)];
            const uint32_t d = o.when >> 16;
            const std::string when = std::to_string(d & 31) + " " + std::string(MONTHS[std::clamp(int(d >> 5 & 15) - 1, 0, 11)]).substr(0, 3) + " " + std::to_string(1980 + (d >> 9));
            ui::text(36, y - 1, fitted(o.name, 370));
            ui::text(420, y + 1, o.going ? "Going on" : use.kinds[size_t(o.kind)].name, SMALL, o.going ? 3 : 2);
            ui::text(W - 24 - width(when, SMALL), y + 1, when, SMALL, 2);
        }
        if (n == chosen) invert(6, y, W - 16, ROW);
    };
    auto list = [&] {
        top = std::clamp(top, std::max(0, chosen - ROWS + 1), chosen);
        for (int i = 0; i < ROWS; i++) row(top + i);
        const int n = int(all.size()) + 1, tall = ROWS * ROW;
        fill(W - 5, TOP, 5, FOOT - TOP, 0);
        if (n > ROWS) { const int h = std::max(12, tall * ROWS / n); fill(W - 5, TOP + 2 + (tall - h) * top / (n - ROWS), 3, h, 2); }
    };
    auto draw = [&] { head.clear(); fill(0, 0, W, H, 0); header(); list(); foot(); };
    load();
    draw();
    for (;;) {
        Event e = wait();
        if (e.kind == Event::TICK) { header(); continue; }
        if (e.kind == Event::PEN) {
            const int n = top + (e.y - TOP - 2) / ROW;
            if (e.y < TOP + 2 || e.y >= FOOT || n > int(all.size())) continue;
            chosen = n;
            e = {Event::KEY, ENTER};
        }
        if (e.kind != Event::KEY || !e.key) continue;
        if (!note.empty()) { note.clear(); foot(); }
        if (e.key == DO_MENU) {
            const Item I[] = {{use.fresh, 'n', true}, {"Delete this one", 'd', true}, {"Home", GO_HOME}};
            e = menu(I, 3);
        }
        if (e.key == use.go || (e.ctrl && (e.key | 32) == 'n')) { place = {use.folder, ""}; return Chosen::FRESH; }
        if (isGo(e.key) || e.key == ESC) { go = e.key == ESC ? GO_HOME : e.key; return Chosen::LEAVE; }
        if (((e.ctrl && (e.key | 32) == 'd') || e.key == BACK || e.key == FORWARD) && chosen) {
            const One o = all[size_t(chosen - 1)];
            if (ask("Delete this file?", fitted("\u201C" + o.at.name + "\u201D goes for good.", 420), "Delete", "Keep it") == 0) {
                if (!card.remove(o.at.folder, o.at.name)) ask("It couldn't be deleted", "The card may be locked or out of its slot.", "OK");
                place.name.clear();
                load();
            }
            draw();
            continue;
        }
        const int was = chosen, first = top, n = int(all.size());
        switch (e.key) {
            case UP: chosen = std::max(0, chosen - 1); break;
            case DOWN: chosen = std::min(n, chosen + 1); break;
            case PAGEUP: chosen = std::max(0, chosen - ROWS + 1); break;
            case PAGEDOWN: chosen = std::min(n, chosen + ROWS - 1); break;
            case HOME: chosen = 0; break;
            case END: chosen = n; break;
            case ENTER: case ' ': case RIGHT:
                if (!chosen) { place = {use.folder, ""}; return Chosen::FRESH; }
                place = all[size_t(chosen - 1)].at;
                return Chosen::OPEN;
            default:
                if (e.key > ' ' && e.key < 128 && !e.ctrl) for (int i = 1; i <= n; i++) if (const int k = (chosen + i - 1) % n; (use.called ? plain(all[size_t(k)].name)[0] : lower(all[size_t(k)].name[0])) == lower(char(e.key))) { chosen = k + 1; break; }
        }
        if (was == chosen) continue;
        if (chosen < first || chosen >= first + ROWS) list(); else { row(was); row(chosen); }
    }
}

bool askName(Fat& card, const FileUse& use, FilePlace& place) {
    Field f;
    int kind = std::max(0, kindOf(use, place.name));
    f.most = 60;
    f.set(place.name.substr(0, place.name.size() - (kindOf(use, place.name) < 0 ? 0 : strlen(use.kinds[size_t(kind)].end))));
    const char* wrong = "";
    const int n = int(use.kinds.size()), wide = 150;
    auto draw = [&](bool all) {
        if (all) {
            fill(0, 0, W, H, 0);
            ui::text(10, 0, "Save as", BOLD);
            invert(0, 0, W, TOP - 1);
            ui::text(24, 36, "What to call it", BOLD);
            ui::text(24, 108, "What kind of file", BOLD);
            fill(0, FOOT, W, 1, 2);
            ui::text(10, FOOT + 1, "Enter saves    Up and down choose the kind    Esc doesn't", SMALL, 2);
            ui::text(W - 14 - width("Save", SMALL), FOOT + 1, "Save", SMALL);
        }
        f.draw(24, 62, 420, true);
        fill(24, 172, W - 24, 24, 0);
        ui::text(24, 172, wrong, SMALL);
        for (int i = 0; i < n; i++) {
            const int x = 24 + i * (wide + 12);
            fill(x, 134, wide, 28, 0); frame(x, 134, wide, 28, 3);
            const std::string s = use.kinds[size_t(i)].name;
            ui::text(x + (wide - width(s)) / 2, 137, s);
            if (i == kind) invert(x + 2, 136, wide - 4, 24);
        }
    };
    draw(true);
    for (;;) {
        Event e = wait();
        if (e.kind == Event::PEN) {
            if (e.y >= FOOT && e.x > W - 90) e = {Event::KEY, ENTER};
            else { for (int i = 0; i < n; i++) if (e.y >= 130 && e.y < 166 && e.x >= 24 + i * (wide + 12) && e.x < 24 + i * (wide + 12) + wide) { kind = i; draw(false); } continue; }
        }
        if (e.kind != Event::KEY) continue;
        if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
        if (!e.key) continue;
        if (e.key == ESC || isGo(e.key)) return false;
        if (e.key == UP || e.key == DOWN || e.key == TAB) { kind = (kind + (e.key == UP ? n - 1 : 1)) % n; draw(false); continue; }
        if (e.key != ENTER) { wrong = ""; if (f.key(e)) draw(false); continue; }
        // The same words, but with what can't be in a name gone.
        const std::string end = use.kinds[size_t(kind)].end, name = freshName(card, use.folder, f.text, end);
        std::string s = f.text;
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (s.empty()) { wrong = "It needs a name"; draw(false); continue; }
        if (name != s + end) {
            std::vector<Fat::Entry> l;
            card.list(use.folder, l);
            const bool there = std::any_of(l.begin(), l.end(), [&](const Fat::Entry& x) { return sameName(x.name, s + end); });
            if (!there) { f.set(name.substr(0, name.size() - end.size())); wrong = "Some of that can't be in a name. Is this all right?"; draw(false); continue; }
            if (ask("Replace the one that's there?", fitted("There's already a \u201C" + s + end + "\u201D.", 420), "Replace it", "Don't") != 0) { draw(true); continue; }
        }
        place = {use.folder, s + end};
        return true;
    }
}
