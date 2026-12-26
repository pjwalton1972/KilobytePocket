// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Contacts: names on the left, which typing finds, and whoever's chosen on the right. They're kept on the card as
// CONTACTS\CONTACTS.VCF, which phones and other address books can read, and one of theirs can be put there instead.
#include "contacts.h"
#include "fat.h"
#include "mail.h"
#include "ui.h"
#include "vcard.h"
#include <algorithm>
#include <cstring>

namespace {
using namespace ui;
using namespace vcard;
constexpr const char* FOLDER = "CONTACTS";
constexpr const char* NAME_OF = "CONTACTS.VCF";
constexpr int TOP = 24, FOOT = 220, SIDE = 220, ROW = 21, FIRST = TOP + 30, ROWS = (FOOT - FIRST) / ROW;
constexpr uint32_t MOST = 512 * 1024;

class Contacts {
public:
    explicit Contacts(Fat& f) : card(f) {}

    int run() {
        load();
        look();
        draw();
        for (;;) {
            Event e = wait();
            if (e.kind == Event::TICK) { header(); continue; }
            if (e.kind == Event::PEN) { tap(e); if (go) return go; continue; }
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_MENU) {
                static const Item I[] = {{"New contact", 'n', true}, {"Change this one", ENTER}, {"Delete this one", 'd', true}, {"Write them an email", 'e', true}, {"Copy the details", 'c', true}, {"Home", GO_HOME}};
                e = menu(I, 6);
            } else if (e.key == DO_CLIP) { static const Item I[] = {{"Copy the details", 'c', true}}; e = menu(I, 1); }
            if (!e.key) continue;
            if (isGo(e.key) && e.key != GO_CONTACTS) return e.key;
            if (e.key == ESC) { if (find.text.empty()) return GO_HOME; find.set(""); look(); draw(); continue; }
            key(e);
            if (go) return go;
        }
    }

private:
    int go = 0;                                      // an icon tapped while changing someone
    Fat& card;
    Book book;
    bool locked = false;
    Field find;
    std::vector<int> list;                           // who's been found
    int chosen = 0, first = 0;
    std::string head;

    void load() {
        std::vector<Fat::Entry> files;
        card.list(FOLDER, files);
        for (auto& f : files) if (f.name == NAME_OF) {
            std::string s;
            locked = f.size > MOST || !card.read(FOLDER, NAME_OF, s) || !book.parse(s);
            if (locked) book.cards.clear();
        }
    }
    bool save() {
        const Now t = now();
        card.makeFolder(FOLDER, t.dos);              // if there isn't one
        if (card.write(FOLDER, NAME_OF, book.format(), t.dos)) return true;
        ask("The contacts couldn't be saved", "The card may be full, locked or out of its slot. It'll try again next time.", "OK");
        return false;
    }

    void look() {
        const std::string what = simple(find.text);
        list.clear();
        for (size_t i = 0; i < book.cards.size(); i++) if (book.cards[i].has(what)) list.push_back(int(i));
        chosen = first = 0;
    }
    Card* who() { return list.empty() ? nullptr : &book.cards[size_t(list[size_t(chosen)])]; }

    void key(const Event& e) {
        if (e.ctrl) switch (e.key | 32) {
            case 'n': change(true); return;
            case 'd': bin(); return;
            case 'q': return;
            case 'e': if (Card* c = who()) { const std::string a = c->get(EMAIL); if (a.empty()) { ask("There's no email address", "Enter changes them, and there's a place for it.", "Right"); draw(); return; } std::string n; for (char x : c->shown) if (!strchr("\"\\<>,;@()", x)) n += x; writeTo = n.empty() ? a : n + " <" + a + ">, "; go = GO_MAIL; } return;
            case 'c':
                if (Card* c = who()) { clip = c->shown; for (auto& [k, v] : c->all()) clip += "\n" + k + ": " + v; }
                return;
            default: return;
        }
        const int n = int(list.size());
        int to = chosen;
        switch (e.key) {
            case UP: to--; break;
            case DOWN: case TAB: to++; break;
            case PAGEUP: to -= ROWS; break;
            case PAGEDOWN: to += ROWS; break;
            case ui::HOME: to = 0; break;
            case END: to = n - 1; break;
            case ENTER: if (n) change(false); else change(true); return;
            case LEFT: case RIGHT: return;
            default: if (find.key(e)) { look(); draw(); } return;
        }
        to = std::clamp(to, 0, std::max(0, n - 1));
        if (to != chosen) { chosen = to; names(); person(); }
    }

    void tap(const Event& e) {
        if (e.y >= FOOT) { if (e.x < 120) change(true); else if (e.x > SIDE && e.x < SIDE + 110 && who()) change(false); return; }
        if (e.x < SIDE && e.y >= FIRST) {
            const int n = first + (e.y - FIRST) / ROW;
            if (n < int(list.size()) && n != chosen) { chosen = n; names(); person(); }
        } else if (e.x >= SIDE && e.y > TOP && who()) change(false);
    }

    void bin() {
        Card* c = who();
        if (!c) return;
        if (locked) { sorry(); return; }
        if (ask("Delete this contact?", fitted("\u201C" + c->shown + "\u201D goes for good.", 420), "Delete", "Keep it") == 0) {
            const int was = chosen;
            book.cards.erase(book.cards.begin() + list[size_t(chosen)]);
            save();
            look();
            chosen = std::clamp(was, 0, std::max(0, int(list.size()) - 1));
        }
        draw();
    }
    void sorry() { ask("These contacts can't be changed", "CONTACTS.VCF is over 512 KB (are there photos in it?) or isn't one.", "OK"); draw(); }

    // The whole screen, for one person.
    void change(bool isNew) {
        if (locked) { sorry(); return; }
        Card c;
        if (isNew) { c.lines.push_back({"VERSION:3.0\r\n", "VERSION", "", ""}); } else c = *who();
        struct Box { int x, y, w; const char* label; };
        static constexpr int L = 92, R = 412, H1 = 30;
        static constexpr Box BOX[SLOTS] = {{L, TOP + 6, 216, "Name"}, {R, TOP + 6, 216, "Company"}, {L, TOP + 6 + H1, 216, "Mobile"}, {R, TOP + 6 + H1, 216, "Home"},
            {L, TOP + 6 + 2 * H1, 216, "Work"}, {R, TOP + 6 + 2 * H1, 216, "Birthday"}, {L, TOP + 6 + 3 * H1, 536, "Email"}, {L, TOP + 6 + 4 * H1, 536, "Address"}, {L, TOP + 6 + 5 * H1, 536, "Notes"}};
        Field f[SLOTS];
        for (int i = 0; i < SLOTS; i++) { std::string t = c.get(Slot(i)); for (char& x : t) if (x == '\n' || x == '\t') x = ' '; f[i].most = i == NOTE ? 2000 : 200; f[i].set(t); }
        if (isNew && !find.text.empty() && list.empty()) {               // whoever was being looked for
            std::string t = find.text; bool start = true;
            for (char& x : t) { if (start && x >= 'a' && x <= 'z') x = char(x - 32); start = x == ' ' || x == '-'; }
            f[NAME].set(t);
        }
        std::string was[SLOTS];
        for (int i = 0; i < SLOTS; i++) was[i] = f[i].text;
        int on = NAME;
        auto one = [&](int i) { f[i].draw(BOX[i].x, BOX[i].y, BOX[i].w, i == on, i == BIRTHDAY ? "25/12/1970" : ""); };
        auto foot = [&](const std::string& wrong) {
            fill(0, FOOT + 1, W, H - FOOT - 1, 0);
            if (!wrong.empty()) { ui::text(10, FOOT - 2, wrong, BOLD); return; }
            ui::text(10, FOOT + 1, "Enter saves    Esc leaves it as it was    Tab and the arrows move about", SMALL, 2);
            ui::text(W - 14 - width("Save", SMALL), FOOT + 1, "Save", SMALL);
        };
        fill(0, TOP - 1, W, H, 0);
        fill(0, FOOT, W, 1, 2);
        const std::string title = isNew ? "New contact" : c.shown;
        head.clear(); header(&title);
        for (int i = 0; i < SLOTS; i++) { ui::text(BOX[i].x - 8 - width(BOX[i].label), BOX[i].y + 1, BOX[i].label); one(i); }
        foot("");
        bool warned = false;
        auto move = [&](int to) { const int from = on; on = (to + SLOTS) % SLOTS; f[on].at = f[on].text.size(); one(from); one(on); };
        for (;;) {
            Event e = wait();
            if (e.kind == Event::TICK) { header(&title); continue; }
            bool done = false;
            if (e.kind == Event::PEN) {
                if (e.y >= FOOT && e.x > W - 80) done = true;
                for (int i = 0; i < SLOTS; i++) if (e.x >= BOX[i].x - 60 && e.x < BOX[i].x + BOX[i].w && e.y >= BOX[i].y && e.y < BOX[i].y + H1 && i != on) { move(i); break; }
            } else if (e.kind == Event::KEY) {
                if (warned) { warned = false; foot(""); }
                if (e.key == DO_CLIP || e.key == DO_MENU) { e = clipMenu(); if (!e.key) continue; }
                if (isGo(e.key)) {
                    bool same = true;
                    for (int i = 0; i < SLOTS; i++) same &= f[i].text == was[i];
                    const int a = same ? 1 : ask("Save this first?", "You've changed it, but not saved it.", "Save", "Forget it", 0);
                    if (a == 1) { go = e.key; return; }
                    fill(0, TOP - 1, W, H, 0); fill(0, FOOT, W, 1, 2);
                    head.clear(); header(&title);
                    for (int i = 0; i < SLOTS; i++) { ui::text(BOX[i].x - 8 - width(BOX[i].label), BOX[i].y + 1, BOX[i].label); one(i); }
                    foot("");
                    if (a < 0) continue;
                    go = e.key;
                    done = true;
                } else if (e.key == ESC) { draw(); return; }
                else if (e.key == ENTER) done = true;
                else if (e.key == TAB) { move(on + (e.shift ? -1 : 1)); continue; }
                else if (e.key == DOWN) { move(on < WORK ? on + 2 : on == WORK || on == BIRTHDAY ? int(EMAIL) : on + 1); continue; }
                else if (e.key == UP) { move(on < MOBILE ? int(NOTE) : on <= BIRTHDAY ? on - 2 : on == EMAIL ? int(WORK) : on - 1); continue; }
                else { if (f[on].key(e)) one(on); continue; }
            }
            if (!done) continue;
            if (f[NAME].text.find_first_not_of(' ') == std::string::npos) {
                if (f[COMPANY].text.find_first_not_of(' ') != std::string::npos) f[NAME].set(f[COMPANY].text);           // a firm will do
                else { move(NAME); foot("Who is it?"); warned = true; go = 0; continue; }
            }
            Card changed = c;
            int bad = -1;
            for (int i = 0; i < SLOTS; i++) if (!changed.set(Slot(i), f[i].text)) bad = i;
            if (bad >= 0) { move(bad); foot("That isn't a date. Try 25/12/1970, or 25/12"); warned = true; go = 0; continue; }
            changed.tidy();
            const std::string key = changed.sorted;
            if (isNew) book.cards.push_back(changed); else *who() = changed;
            book.sort();
            save();
            find.set("");
            look();
            for (size_t i = 0; i < list.size(); i++) if (book.cards[size_t(list[i])].sorted == key && book.cards[size_t(list[i])].shown == changed.shown) { chosen = int(i); break; }
            draw();
            return;
        }
    }

    // ------------------------------------------------ drawing

    void header(const std::string* title = nullptr) {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        const std::string h = title ? *title : std::to_string(book.cards.size()) + (book.cards.size() == 1 ? " person" : " people");
        if (head == c + h) return;
        head = c + h;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "Contacts", BOLD);
        ui::text(SIDE + 14, 0, fitted(h, 300, BOLD), BOLD);
        ui::text(W - 14 - width(c), 0, c);
        invert(0, 0, W, TOP - 1);
    }

    void draw() {
        head.clear();
        fill(0, TOP - 1, W, H, 0);
        header();
        fill(SIDE, TOP, 1, FOOT - TOP, 2);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "+ New contact", SMALL);
        if (who()) ui::text(SIDE + 14, FOOT + 1, "Change", SMALL);
        const char* f = "Type to find    Enter changes    Ctrl+N new    Esc home";
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
        find.draw(6, TOP + 2, SIDE - 12, !find.text.empty(), "Find");
        names();
        person();
    }

    void names() {
        if (chosen < first) first = chosen;
        if (chosen >= first + ROWS) first = chosen - ROWS + 1;
        for (int i = 0; i < ROWS; i++) {
            const int y = FIRST + i * ROW, n = first + i;
            fill(0, y, SIDE, ROW, 0);
            if (n >= int(list.size())) continue;
            ui::text(12, y - 1, fitted(book.cards[size_t(list[size_t(n)])].shown, SIDE - 24));
            if (n == chosen) invert(0, y, SIDE, ROW);
        }
    }

    void person() {
        fill(SIDE + 1, TOP, W - SIDE - 1, FOOT - TOP, 0);
        const int x = SIDE + 16;
        Card* c = who();
        if (!c) {
            const std::string a = locked ? "These can't be read" : find.text.empty() ? "No one here yet" : "No one by that name";
            const char* b = locked ? "CONTACTS.VCF is too big, or isn't one" : find.text.empty() ? "Press Enter to add someone" : "Press Enter to add them";
            ui::text(SIDE + (W - SIDE - width(a, BOLD)) / 2, 88, a, BOLD);
            ui::text(SIDE + (W - SIDE - width(b)) / 2, 112, b, TEXT, 2);
            return;
        }
        ui::text(x, TOP + 2, fitted(c->shown, W - x - 14, BIG), BIG);
        int y = TOP + 34;
        const auto all = c->all();
        for (auto& [label, value] : all) {
            if (y + 21 > FOOT) break;
            ui::text(x, y, label, TEXT, 2);
            // Over as many lines as there's room for.
            std::string_view v = value;
            while (y + 21 <= FOOT) {
                size_t end = 0, good = 0;
                const size_t line = std::min(v.find('\n'), v.size());
                for (int w = 0; end < line;) { size_t k = end; w += glyph(next(v, k), TEXT).advance; if (w > W - x - 92 - 12) break; end = k; if (end >= line || v[end] == ' ') good = end; }
                if (end < line && good) end = good;
                if (!end && line) next(v, end);
                ui::text(x + 92, y, v.substr(0, end));
                y += 21;
                while (end < v.size() && (v[end] == ' ' || v[end] == '\n')) { const bool nl = v[end] == '\n'; end++; if (nl) break; }
                v.remove_prefix(end);
                if (v.empty()) break;
            }
        }
    }
};
}

int contacts(Fat& card) { return Contacts(card).run(); }
