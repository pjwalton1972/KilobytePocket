// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Email. What's on the card can be read, answered and thrown away with nothing connected; "Send and receive" calls the web
// server, which puts the real mailboxes right and gives back what's new, all in one go.
#include "mail.h"
#include "download.h"
#include "editor.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "hardware.h"
#include "link.h"
#include "linked.h"
#include "page.h"
#include "post.h"
#include "random.h"
#include "secrets.h"
#include "ui.h"
#include "vcard.h"
#include "web.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>

std::string writeTo;

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220, SIDE = 168, ROW = 21, ROWS = (FOOT - TOP) / ROW;
constexpr size_t PAGE_MOST = 240000, FILE_MOST = 500000, CHUNK = 3000;

Link line;
bool heard() { static size_t was = 0; line.poll(); const size_t n = line.waiting(); const bool more = n > was; was = n; return more; }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
std::string trimmed(const std::string& s) { const size_t a = s.find_first_not_of(' '); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(' ') - a + 1); }

class Mail {
public:
    explicit Mail(Fat& f) : card(f), post(f), file(f) {}
    ~Mail() { attentive = false; watch = nullptr; leaving = nullptr; line.close(); }

    int run() {
        self = this;
        post.load();
        findServer();
        watch = heard;
        leaving = [] { self->keepSafe(); };
        attentive = post.every > 0;
        places();
        fillList();
        if (!writeTo.empty()) { Post::Letter l; l.to = writeTo; writeTo.clear(); write(std::move(l), ""); } else draw();
        while (!go) {
            Event e = wait();
            switch (e.kind) {
                case Event::TICK: header(); arrived(); byItself(); if (view == WRITING && editor.changed && ++since > 15) keepDraft(); break;
                case Event::DATA: arrived(); break;
                case Event::PEN: untouched = false; touched_ = hw::clock(); if (!note.empty()) { note.clear(); foot(); } press(e); break;
                case Event::MOVE: if (view == WRITING && on == BODY && e.y >= editor.y) { editor.pen(e); editor.draw(true); } else if (view == READING || view == LOOKING) drag(e); break;
                case Event::UP: if (view == READING || view == LOOKING) lift(e); break;
                case Event::KEY:
                    untouched = false; touched_ = hw::clock();
                    if (!note.empty()) { note.clear(); foot(); }
                    if (e.key == DO_MENU) e = menuHere(); else if (e.key == DO_CLIP) { if (view != WRITING) break; e = clipMenu(); }
                    if (!e.key) break;
                    if (isGo(e.key)) { if (e.key == GO_MAIL) { if (view != LIST && leave()) toList(); break; } if (leave()) go = e.key; break; }
                    key(e);
            }
        }
        if (line.busy()) stopped();
        keepSafe();
        return go;
    }

private:
    static Mail* self;
    enum View { LIST, READING, LOOKING, WRITING } view = LIST;
    enum { GET = 0x130000, NEW, REPLY, REPLY_ALL, FORWARD_, BIN, FILE_IT, UNREAD, STAR_IT, PUT_BACK, MOVE_TO, WHO, FIND_, FOLDERS, KEEPING, SEND, ATTACH, UNATTACH, BLIND, THROW, LATER, OPEN_IT, HOME_ };
    Fat& card;
    Post post;
    int go = 0;
    std::string head, note, status;

    // ------------------------------------------------ where everything is

    struct Place { enum Kind { ALL, BOX, SHELF } kind; int n; std::string name; };
    struct Ref { int box; uint32_t uid; };
    std::vector<Place> side;
    int place = 0, sideTop = 0;
    bool inSide = false;                             // the arrows are in the list of boxes
    std::vector<Ref> list;                           // what's in the one that's chosen
    int chosen = 0, first = 0;
    std::string sought;
    Ref gone{-1, 0};                                 // the last to be thrown away, in case

    Post::Message& at(const Ref& r) { return post.boxes[size_t(r.box)].messages[size_t(std::max(0, post.boxes[size_t(r.box)].find(r.uid)))]; }
    bool there(const Ref& r) const { return r.box >= 0 && r.box < int(post.boxes.size()) && post.boxes[size_t(r.box)].find(r.uid) >= 0; }
    bool shelved() const { return side[size_t(place)].kind == Place::SHELF; }
    std::vector<Post::Kept>& kept() { return post.shelf[side[size_t(place)].n]; }
    int count() { return shelved() ? int(kept().size()) : int(list.size()); }

    void places() {
        side.clear();
        if (post.accounts.size() > 1) side.push_back({Place::ALL, 0, "All inboxes"});
        for (auto& a : post.accounts) {
            for (size_t i = 0; i < post.boxes.size(); i++) if (post.boxes[i].account == a.id && post.boxes[i].inbox()) side.push_back({Place::BOX, int(i), post.accounts.size() > 1 ? a.address : "Inbox"});
            for (size_t i = 0; i < post.boxes.size(); i++) if (post.boxes[i].account == a.id && !post.boxes[i].inbox()) { const std::string& f = post.boxes[i].folder; const size_t k = f.find_last_of("/."); side.push_back({Place::BOX, int(i), "   " + (k == f.npos || k + 1 == f.size() ? f : f.substr(k + 1))}); }
        }
        side.push_back({Place::SHELF, Post::DRAFTS, "Drafts"}); side.push_back({Place::SHELF, Post::WAITING, "Waiting to go"}); side.push_back({Place::SHELF, Post::SENT, "Sent from here"});
        place = std::clamp(place, 0, int(side.size()) - 1);
    }
    void fillList() {
        const Place& p = side[size_t(place)];
        const Ref was = !list.empty() && chosen < int(list.size()) ? list[size_t(chosen)] : Ref{-1, 0};
        list.clear();
        if (p.kind == Place::SHELF) { chosen = std::clamp(chosen, 0, std::max(0, int(kept().size()) - 1)); return; }
        const std::string what = lower(sought);
        std::vector<std::pair<uint32_t, Ref>> l;
        for (size_t i = 0; i < post.boxes.size(); i++) {
            const Post::Box& b = post.boxes[i];
            if (p.kind == Place::BOX ? int(i) != p.n : !b.inbox()) continue;
            for (auto& m : b.messages) if (!m.hidden() && (what.empty() || lower(m.who + "\n" + m.address + "\n" + m.subject).find(what) != std::string::npos)) l.push_back({m.date, {int(i), m.uid}});
        }
        std::stable_sort(l.begin(), l.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (auto& [d, r] : l) list.push_back(r);
        for (size_t i = 0; i < list.size(); i++) if (list[i].box == was.box && list[i].uid == was.uid) chosen = int(i);
        chosen = std::clamp(chosen, 0, std::max(0, int(list.size()) - 1));
    }

    // ------------------------------------------------ drawing

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        std::string h, r;
        if (view == LIST) { h = "Email"; r = sought.empty() ? trimmed(side[size_t(place)].name) : "\u201C" + sought + "\u201D in " + trimmed(side[size_t(place)].name); }
        else if (view == WRITING) h = letter.answersId.empty() ? "New message" : "Reply";
        else h = page.title;
        const std::string all = std::string(c) + h + '\n' + r;
        if (head == all) return;
        head = all;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, fitted(h, r.empty() ? 540 : SIDE - 14, ::BOLD), ::BOLD);
        ui::text(SIDE + 12, 0, fitted(r, W - SIDE - 90, ::BOLD), ::BOLD);
        ui::text(W - 14 - width(c), 0, c);
        invert(0, 0, W, TOP - 1);
    }
    void foot() {
        fill(0, FOOT, W, H - FOOT, 0);
        fill(0, FOOT, W, 1, 2);
        if (!note.empty()) { ui::text(10, FOOT + 1, fitted(note, W - 24, SMALL), SMALL); return; }
        const bool busy = (line.busy() || job != NOTHING) && !(automatic && view != LIST);
        std::string right;
        int x = 10;
        auto button = [&](const char* s) { ui::text(x, FOOT + 1, s, SMALL); x += width(s, SMALL) + 18; };
        if (view == LIST) {
            if (busy) { ui::text(10, FOOT + 1, fitted(status, 500, SMALL), SMALL); right = "Esc stops"; }
            else { button("Send and receive"); button("Write"); right = shelved() ? "Enter opens    Ctrl+D deletes" : "Enter reads    R answers    D deletes    A files"; }
        } else if (view == READING) {
            if (busy) { ui::text(10, FOOT + 1, fitted(status, 500, SMALL), SMALL); right = "Esc stops"; }
            else { button("Back"); button("Answer"); button("Delete"); const int l = onLink(); right = l >= 0 ? linkSays(page.links[size_t(l)]) : "Space for more    N and P move    Tab finds links"; }
        } else if (view == LOOKING) right = "Esc goes back";
        else { button("Send"); right = on == BODY ? "Ctrl+Enter sends    Esc keeps it as a draft" : "Enter goes on    Ctrl+Enter sends    Esc keeps it as a draft"; if (!letter.files.empty()) { const std::string f = std::to_string(letter.files.size()) + (letter.files.size() == 1 ? " file with it" : " files with it"); button(f.c_str()); } }
        right = fitted(right, W - x - 30, SMALL);
        ui::text(W - 14 - width(right, SMALL), FOOT + 1, right, SMALL, 2);
    }
    void draw() {
        head.clear();
        fill(0, TOP - 1, W, FOOT - TOP + 1, 0);
        header();
        if (view == LIST) { sides(); rows(); } else if (view == WRITING) { editor.again(); fields(); } else lines();
        foot();
    }
    void sides() {
        fill(0, TOP - 1, SIDE, FOOT - TOP + 1, 0);
        fill(SIDE, TOP - 1, 1, FOOT - TOP + 1, 2);
        if (place < sideTop) sideTop = place;
        if (place >= sideTop + ROWS) sideTop = place - ROWS + 1;
        for (int i = 0; i < ROWS && sideTop + i < int(side.size()); i++) {
            const int n = sideTop + i, y = TOP + i * ROW;
            const Place& p = side[size_t(n)];
            int k = 0;
            if (p.kind == Place::SHELF) k = p.n == Post::SENT ? 0 : int(post.shelf[p.n].size()); else for (size_t b = 0; b < post.boxes.size(); b++) if (p.kind == Place::BOX ? int(b) == p.n : post.boxes[b].inbox()) k += post.boxes[b].unread();
            const std::string c = k ? std::to_string(k) : "";
            ui::text(10, y, fitted(p.name, SIDE - 24 - width(c, SMALL), SMALL), SMALL);
            ui::text(SIDE - 8 - width(c, SMALL), y, c, SMALL);
            if (n == place) { if (inSide) invert(0, y, SIDE, ROW - 1); else { fill(0, y + 1, 4, ROW - 3, 3); frame(0, y, SIDE, ROW - 1, 2); } }
        }
    }
    void row(int i) {
        const int y = TOP + i * ROW, n = first + i, x = SIDE + 1;
        fill(x, y, W - x, ROW, 0);
        if (n >= count()) return;
        std::string who, about, when;
        bool strong = false;
        if (shelved()) {
            const Post::Kept& k = kept()[size_t(n)];
            who = named(k.to); about = k.subject.empty() ? "(no subject)" : k.subject;
            if (!k.wrong.empty()) { about = k.wrong; strong = true; }
            when = Post::day(dosDay(k.when), Post::clock());
        } else {
            const Post::Message& m = at(list[size_t(n)]);
            who = m.who.empty() ? "(nobody)" : m.who; about = m.subject.empty() ? "(no subject)" : m.subject; when = Post::day(m.date, Post::clock());
            strong = !(m.flags & Post::SEEN);
            if (strong) for (int j = 0; j < 7; j++) fill(x + 5 + (j < 2 || j > 4 ? 1 : 0) + (j < 1 || j > 5), y + 7 + j, 7 - 2 * ((j < 2 || j > 4 ? 1 : 0) + (j < 1 || j > 5)), 1, 3);
            else if (m.flags & Post::ANSWERED) { fill(x + 6, y + 10, 8, 2, 2); for (int j = 0; j < 4; j++) fill(x + 5 + j, y + 10 - j, 1, 2 + j * 2, 2); }
            if (m.flags & Post::STAR) { static const char* const S[] = {"....#....", "....#....", "...###...", "#########", ".#######.", "..#####..", "..#####..", ".###.###.", ".#.....#."}; icon(W - 76, y + 5, S, 9); }
            if (m.files) { frame(W - 90, y + 6, 7, 9, 2); fill(W - 88, y + 9, 3, 1, 2); fill(W - 88, y + 11, 3, 1, 2); }
        }
        const Font& f = strong ? ::BOLD : TEXT;
        ui::text(x + 18, y - 1, fitted(who, 122, f), f);
        ui::text(x + 148, y - 1, fitted(about, W - x - 148 - 98, f), f);
        ui::text(W - 10 - width(when, SMALL), y + 1, when, SMALL, 2);
        if (n == chosen) { if (inSide) frame(x + 2, y, W - x - 4, ROW - 1, 2); else invert(x, y, W - x, ROW - 1); }
    }
    static std::string named(const std::string& to) { std::string s; for (auto& p : several(to)) { const size_t a = p.find('<'); std::string n = a != p.npos && a ? trimmed(p.substr(0, a)) : p; std::erase(n, '"'); s += (s.empty() ? "" : ", ") + n; } return s.empty() ? "(to nobody yet)" : s; }
    static uint32_t dosDay(uint32_t w) {             // a file's date, as seconds since 1970
        int y = int(w >> 25) + 1980, m = int(w >> 21 & 15), d = int(w >> 16 & 31);
        y -= m <= 2;
        const int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return uint32_t(era * 146097 + doe - 719468) * 86400 + (w >> 11 & 31) * 3600 + (w >> 5 & 63) * 60;
    }
    void rows() {
        if (chosen < first) first = chosen;
        if (chosen >= first + ROWS) first = chosen - ROWS + 1;
        first = std::max(0, std::min(first, count() - ROWS));
        for (int i = 0; i < ROWS; i++) row(i);
        fill(SIDE + 1, TOP + ROWS * ROW, W - SIDE - 1, FOOT - TOP - ROWS * ROW, 0);
        if (count()) return;
        std::string a, b;
        if (post.accounts.empty() && post.shelf[Post::DRAFTS].empty() && post.shelf[Post::WAITING].empty()) { a = "No email here yet"; b = "Send and receive, at the bottom, gets it"; }
        else if (!sought.empty()) a = "Nothing with that in it";
        else if (shelved()) a = side[size_t(place)].n == Post::DRAFTS ? "No drafts" : side[size_t(place)].n == Post::WAITING ? "Nothing waiting to go" : "Nothing sent yet";
        else a = "Nothing here";
        const int mid = SIDE + (W - SIDE) / 2;
        ui::text(mid - width(a, ::BOLD) / 2, 92, a, ::BOLD);
        ui::text(mid - width(b, SMALL) / 2, 118, b, SMALL, 2);
    }
    void say(const std::string& s) { note = s; foot(); }
    void toList() { view = LIST; page = Page(); places(); fillList(); draw(); if (above) { say(many(above) + ", at the top"); above = 0; } }

    // ------------------------------------------------ the menu, and keys

    Event menuHere() {
        std::vector<Item> I;
        auto add = [&](const char* s, int k, bool c = false) { I.push_back({s, k, c}); };
        if (view == WRITING) {
            add("Send it now", SEND); add("Send it next time", LATER); add("Put a file with it\u2026", ATTACH);
            if (!letter.files.empty()) add("Take a file off\u2026", UNATTACH);
            add(blind ? "Hide the secret copies" : "Secret copies (Bcc)", BLIND);
            add("Cut", 'x', true); add("Copy", 'c', true); add("Paste", 'v', true); add("Throw it away", THROW);
        } else if (view == LOOKING) add("Back", ESC);
        else {
            const bool any = view == READING ? there(reading) : !shelved() && !list.empty();
            if (view == LIST) add("Send and receive", GET);
            add("Write", NEW);
            if (any) {
                add("Answer", REPLY); if (view == READING) add("Answer everyone", REPLY_ALL); add("Pass it on", FORWARD_); add("Delete", BIN); add("File it away", FILE_IT); add("Move to\u2026", MOVE_TO);
                const Post::Message& m = at(current());
                add(m.flags & Post::SEEN ? "Mark as not read" : "Mark as read", UNREAD); add(m.flags & Post::STAR ? "Take its star off" : "Give it a star", STAR_IT);
            }
            if (view == READING) add("Who it's to", WHO);
            if (view == LIST) { if (shelved() && count()) add("Delete", BIN); if (gone.box >= 0) add("Undo the delete", PUT_BACK); add("Find\u2026", FIND_); add("Folders and settings\u2026", FOLDERS); }
        }
        return menu(I.data(), int(I.size()));
    }
    Ref current() const { return view == READING ? reading : list[size_t(chosen)]; }

    void key(Event e) {
        if (view == WRITING) { writingKey(e); return; }
        if (view == LOOKING) { if (e.key == ESC || e.key == BACK) { if (there(reading)) openIt(reading); else toList(); } else pageKey(e); return; }
        const bool any = view == READING ? there(reading) : !shelved() && !list.empty();
        if (e.key < 0x110000 && !e.ctrl) {           // letters do things, as there's nothing to type into
            const int k = e.key | 32;
            if (k == 'g') e.key = GET; else if (k == 'w') e.key = NEW; else if (any && k == 'r') e.key = REPLY; else if (any && k == 'l') e.key = REPLY_ALL; else if (any && k == 'f') e.key = FORWARD_;
            else if (k == 'd') e.key = BIN; else if (any && k == 'a') e.key = FILE_IT; else if (any && k == 'u') e.key = UNREAD; else if (any && k == 's') e.key = STAR_IT; else if (view == LIST && k == 'z') e.key = PUT_BACK;
        } else if (e.ctrl && e.key < 0x110000) switch (e.key | 32) {
            case 'n': e.key = NEW; break;
            case 'd': e.key = BIN; break;
            case 'r': e.key = REPLY; break;
            case 'z': e.key = PUT_BACK; break;
            case 'f': e.key = FIND_; break;
            case 's': e.key = GET; break;
            default: return;
        }
        if (e.key == FORWARD) e.key = BIN;
        switch (e.key) {
            case GET: if (view == READING) toList(); receive(); return;
            case NEW: write({}, ""); return;
            case REPLY: case REPLY_ALL: case FORWARD_: if (any) answer(e.key); return;
            case BIN: if (any) { putAway(Post::GONE, ""); return; } if (view == LIST && shelved() && count()) throwKept(); return;
            case FILE_IT: if (any) putAway(Post::FILED, ""); return;
            case MOVE_TO: if (any) moveTo(); return;
            case UNREAD: if (any) { Post::Message& m = at(current()); m.flags ^= Post::SEEN; m.todo |= Post::DO_SEEN; m.told &= uint8_t(~Post::DO_SEEN); touched(current()); if (view == READING) toList(); else { sides(); row(chosen - first); } } return;
            case STAR_IT: if (any) { Post::Message& m = at(current()); m.flags ^= Post::STAR; m.todo |= Post::DO_STAR; m.told &= uint8_t(~Post::DO_STAR); touched(current()); if (view == LIST) row(chosen - first); else say(m.flags & Post::STAR ? "It has a star now" : "Its star's off"); } return;
            case PUT_BACK: putBack(); return;
            case FIND_: if (view == LIST) { std::string s = sought; if (askWords("Find", "With", s, false, "Who it's from, or some of the subject. Empty shows them all")) { sought = trimmed(s); chosen = first = 0; } fillList(); draw(); } return;
            case FOLDERS: choices(); return;
            case WHO: if (any) who(); return;
        }
        if (e.ctrl && (e.key | 32) == 'u' && view == LIST) { another(); return; }
        if (view == READING) { pageKey(e); return; }
        if (e.key == ESC) { if (line.busy() || job != NOTHING) { stopped(); say("Stopped"); } else if (!sought.empty()) { sought.clear(); fillList(); draw(); } else go = GO_HOME; return; }
        if (e.key == LEFT || e.key == RIGHT || e.key == TAB) { const bool to = e.key == TAB ? !inSide : e.key == LEFT; if (to != inSide) { inSide = to; sides(); rows(); } else if (e.key == RIGHT && count()) open(); return; }
        if (inSide) {
            int to = place;
            switch (e.key) { case UP: to--; break; case DOWN: to++; break; case PAGEUP: case ui::HOME: to = 0; break; case PAGEDOWN: case END: to = int(side.size()) - 1; break; case ENTER: inSide = false; sides(); rows(); return; default: return; }
            choosePlace(to);
            return;
        }
        const int n = count();
        int to = chosen;
        switch (e.key) {
            case UP: to--; break;
            case DOWN: to++; break;
            case PAGEUP: to -= ROWS; break;
            case PAGEDOWN: case ' ': to += ROWS; break;
            case ui::HOME: to = 0; break;
            case END: to = n - 1; break;
            case ENTER: if (n) open(); return;
            default: return;
        }
        chooseRow(to);
    }
    void chooseRow(int to) {
        to = std::clamp(to, 0, std::max(0, count() - 1));
        if (to == chosen) return;
        const int was = chosen, top = first;
        chosen = to;
        if (chosen < first || chosen >= first + ROWS) rows(); else { row(was - top); row(chosen - first); }
    }
    void choosePlace(int to) {
        to = std::clamp(to, 0, int(side.size()) - 1);
        if (to == place) return;
        place = to; chosen = first = 0; list.clear();
        fillList();
        head.clear(); header(); sides(); rows(); foot();
    }
    void touched(const Ref& r) { post.boxes[size_t(r.box)].changed = true; }

    void press(const Event& e) {
        if (view == WRITING) { writingPen(e); return; }
        if (view == READING || view == LOOKING) { pagePen(e); return; }
        if (e.y >= FOOT) {
            if (line.busy() || job != NOTHING) { if (e.x > W - 100) { stopped(); say("Stopped"); } return; }
            const int a = 10 + width("Send and receive", SMALL) + 9;
            if (e.x < a) receive(); else if (e.x < a + 18 + width("Write", SMALL)) write({}, "");
            return;
        }
        if (e.y < TOP) return;
        const int n = (e.y - TOP) / ROW;
        if (e.x < SIDE) { if (sideTop + n < int(side.size())) { inSide = false; if (sideTop + n == place) { sides(); rows(); } else choosePlace(sideTop + n); } return; }
        if (n >= ROWS || first + n >= count()) return;
        if (inSide) { inSide = false; sides(); rows(); }
        chooseRow(first + n);
        open();
    }

    // ------------------------------------------------ what's done with them

    void putAway(uint8_t how, const std::string& to) {
        const Ref r = current();
        Post::Message& m = at(r);
        m.todo |= how; m.to = to; m.told &= uint8_t(~how);
        touched(r);
        gone = r;
        if (view == READING) {                       // on to the next
            const int was = chosen;
            fillList();
            if (list.empty()) { toList(); return; }
            chosen = std::min(was, int(list.size()) - 1);
            openIt(list[size_t(chosen)]);
        } else { fillList(); sides(); rows(); }
        say(how == Post::GONE ? "Deleted. Z undoes it, until the next time you send and receive" : how == Post::FILED ? "Filed away. Z undoes it, until the next time you send and receive" : "It'll be in " + to + " after the next time you send and receive");
    }
    void putBack() {
        if (!there(gone)) { say("There's nothing to undo"); return; }
        Post::Message& m = at(gone);
        if (m.told & (Post::GONE | Post::FILED | Post::MOVED)) { say("It's too late: the mail server has been told"); return; }
        m.todo &= uint8_t(~(Post::GONE | Post::FILED | Post::MOVED));
        touched(gone);
        fillList();
        for (size_t i = 0; i < list.size(); i++) if (list[i].box == gone.box && list[i].uid == gone.uid) chosen = int(i);
        gone = {-1, 0};
        draw();
    }
    void throwKept() {
        const Post::Kept k = kept()[size_t(chosen)];
        const auto shelf = Post::Shelf(side[size_t(place)].n);
        if (ask(shelf == Post::SENT ? "Forget this one?" : "Throw this away?", shelf == Post::SENT ? "Only the copy here goes. The mail server still has its own." : fitted("\u201C" + (k.subject.empty() ? k.to : k.subject) + "\u201D hasn't been sent.", 420), "Delete", "Keep it") == 0) post.bin(shelf, k.name);
        fillList(); draw();
    }
    void moveTo() {
        const Ref r = current();
        const Post::Box& b = post.boxes[size_t(r.box)];
        std::vector<std::string> l;
        for (auto& x : folders[b.account]) if (x != b.folder) l.push_back(x);
        for (auto& x : post.boxes) if (x.account == b.account && x.folder != b.folder && std::find(l.begin(), l.end(), x.folder) == l.end()) l.push_back(x.folder);
        if (l.empty()) { wantFolders(b.account, MOVE_TO); return; }
        const int k = pick("Move it to", l);
        draw();
        if (k >= 0) putAway(Post::MOVED, l[size_t(k)]);
    }
    void who() {
        const Post::Message& m = at(reading);
        std::string s = "From " + m.address + ". To " + whole.to + (whole.cc.empty() ? "" : ". Copies to " + whole.cc);
        std::vector<std::string> l;
        for (size_t i = 0; i < s.size();) { size_t e = i, good = 0; for (int w = 0; e < s.size();) { size_t k = e; w += glyph(next(s, k), TEXT).advance; if (w > W - 70) break; e = k; if (e >= s.size() || s[e] == ' ') good = e; } if (e < s.size() && good) e = good; l.push_back(s.substr(i, e - i)); i = e; while (i < s.size() && s[i] == ' ') i++; }
        pick("Who it's from, and to", l);
        draw();
    }

    // Folders to have here as well as the inbox, and how much to keep.
    void choices() {
        if (view != LIST) return;
        static const int EVERY[] = {0, 2, 5, 10, 15, 30, 60};
        auto often = [](int m) { return m == 0 ? std::string("only when I ask") : m == 60 ? "every hour" : "every " + std::to_string(m) + " minutes"; };
        std::vector<std::string> l{"Look for new email: " + often(post.every), "How many messages to keep of each: " + std::to_string(post.keep)};
        for (auto& a : post.accounts) l.push_back("Folders of " + a.address + "\u2026");
        l.push_back("Accounts are added in Kilobyte Pocket Link");
        l.insert(l.begin(), through.n ? "It comes through " + through.called() + ". Go through another\u2026" : "Choose the computer it comes through\u2026");
        int k = pick("Folders and settings", l);
        draw();
        if (k < 0) return;
        if (k-- == 0) { another(); return; }
        if (k == 0) {
            std::vector<std::string> n;
            int on_ = 0;
            for (int i = 0; i < 7; i++) { std::string s = often(EVERY[i]); s[0] = char(s[0] - 32); n.push_back(s); if (post.every == EVERY[i]) on_ = i; }
            const int c = pick("Look for new email, while this is open", n, on_);
            if (c >= 0) { post.look(EVERY[c]); attentive = post.every > 0; }
            draw();
            return;
        }
        if (--k == 0) {
            static const int N[] = {25, 50, 100, 200, 300};
            std::vector<std::string> n;
            int on_ = 2;
            for (int i = 0; i < 5; i++) { n.push_back("The newest " + std::to_string(N[i])); if (post.keep == N[i]) on_ = i; }
            const int c = pick("Of each box, keep", n, on_);
            if (c >= 0 && N[c] != post.keep) { post.keep = N[c]; for (auto& b : post.boxes) b.changed = true; post.save(); }
            draw();
        } else if (k > 0 && k <= int(post.accounts.size())) {
            const std::string id = post.accounts[size_t(k - 1)].id;
            if (folders[id].empty()) wantFolders(id, FOLDERS); else chooseFolders(id);
        }
    }
    std::map<std::string, std::vector<std::string>> folders;          // of each account, once they've been asked for
    std::string foldersOf; int foldersFor = 0;
    void wantFolders(const std::string& account, int then) { foldersOf = account; foldersFor = then; if (view != LIST) toList(); request("MF " + account, NAMES); }
    void chooseFolders(const std::string& id) {
        for (int on_ = 0;;) {
            std::vector<std::string> l, names;
            for (auto& f : folders[id]) { if (lower(f) == "inbox") continue; const bool has = std::any_of(post.boxes.begin(), post.boxes.end(), [&](const Post::Box& b) { return b.account == id && b.folder == f; }); names.push_back(f); l.push_back((has ? "\u2022  " : "    ") + f); }
            if (l.empty()) { say("There are no other folders"); return; }
            on_ = pick("Which to have here as well", l, on_);
            if (on_ < 0) break;
            const std::string f = names[size_t(on_)];
            size_t n = 0;
            while (n < post.boxes.size() && !(post.boxes[n].account == id && post.boxes[n].folder == f)) n++;
            if (n < post.boxes.size()) post.dropBox(n); else if (post.boxes.size() < 20) post.box(id, f); else { ask("That's as many as there's room for", "Take one off first.", "Right"); }
        }
        gone = {-1, 0};
        post.save();
        places(); list.clear(); fillList(); draw();
        say("What's in them comes the next time you send and receive");
    }

    // ------------------------------------------------ reading one

    Page page;
    Post::Whole whole;
    Ref reading{-1, 0};
    int top = 0, spot = -1;                           // the first line shown, and which run is chosen
    int penY = 0, penTop = 0; bool dragged = false;
    int onLink() const { return spot < 0 ? -1 : page.runs[size_t(spot)].link; }

    void open() {
        if (!shelved()) { openIt(list[size_t(chosen)]); return; }
        const Post::Kept k = kept()[size_t(chosen)];
        const auto shelf = Post::Shelf(side[size_t(place)].n);
        Post::Letter l;
        if (!post.take(shelf, k.name, l)) { say("That can't be read"); return; }
        if (shelf == Post::SENT) { l.answers.clear(); l.answersId.clear(); l.id.clear(); write(std::move(l), ""); say("A copy of it, to send again or to somebody else"); return; }
        if (shelf == Post::WAITING) { if (job != NOTHING) { say("It may be on its way. Wait a moment"); return; } post.move(Post::WAITING, k.name, Post::DRAFTS); }          // it's a draft again while it's being changed
        write(std::move(l), k.name.substr(0, 8) + ".DRF");
        if (!k.wrong.empty()) say(k.wrong);
    }
    static std::string clean(std::string s) { for (char& c : s) if (uint8_t(c) < 32) c = ' '; return s; }
    void openIt(const Ref& r) {
        Post::Message& m = at(r);
        std::string s;
        Page p;
        if (!post.read(post.boxes[size_t(r.box)], m.uid, whole) || !unpack(whole.page, 0, PAGE_MOST, s) || !p.parse(s)) { view = LIST; draw(); say("That message isn't on the card. Send and receive may bring it again"); return; }
        whole.page = std::string();
        reading = r;
        page = std::move(p);
        page.title = m.subject.empty() ? "No subject" : m.subject;
        page.body.insert(0, "\x01" "3" + clean(m.who.empty() ? "Nobody" : m.who) + "\n\x01n" + clean(m.address) + "\n\x01n" + Post::day(m.date, 0, true) + "\n\x01h\n");
        page.setOut(settings.size);
        view = READING; top = 0; spot = -1;
        if (!(m.flags & Post::SEEN)) { m.flags |= Post::SEEN; m.todo |= Post::DO_SEEN; m.told &= uint8_t(~Post::DO_SEEN); touched(r); }
        for (size_t i = 0; i < list.size(); i++) if (list[i].box == r.box && list[i].uid == r.uid) chosen = int(i);
        draw();
    }
    static std::string linkSays(const std::string& l) { return l.compare(0, 8, "mailpic:") == 0 ? "Enter shows it" : l.compare(0, 9, "mailfile:") == 0 ? "Enter puts it on the card" : l.compare(0, 7, "mailto:") == 0 ? "Enter writes to " + l.substr(7) : "Enter opens " + l; }

    int furthest() const { int h = 0, i = int(page.lines.size()); while (i > 0 && h + page.lines[size_t(i - 1)].h <= FOOT - TOP - 4) h += page.lines[size_t(--i)].h; return i; }
    int bottom() const { int y = TOP + 2, i = top; while (i < int(page.lines.size()) && y + page.lines[size_t(i)].h <= FOOT) y += page.lines[size_t(i++)].h; return i; }
    int lineOf(int r) const { for (size_t i = 0; i < page.lines.size(); i++) if (page.lines[i].runs && uint32_t(r) >= page.lines[i].first && uint32_t(r) < page.lines[i].first + page.lines[i].runs) return int(i); return 0; }
    bool seen(int r) const { const int l = lineOf(r); return l >= top && l < bottom(); }
    void lines() {
        fill(0, TOP - 1, W, FOOT - TOP + 1, 0);
        int y = TOP + 2;
        for (size_t i = size_t(top); i < page.lines.size() && y + page.lines[i].h <= FOOT; i++) { page.draw(page.lines[i], y, onLink(), -1); y += page.lines[i].h; }
        if (const int most = furthest()) { const int room = FOOT - TOP - 8, h = std::max(16, room * (bottom() - top) / int(page.lines.size())); fill(W - 8, TOP + 4, 1, room, 1); fill(W - 10, TOP + 4 + (room - h) * top / most, 5, h, 2); }
    }
    void scroll(int to) { to = std::clamp(to, 0, furthest()); if (to == top) return; top = to; if (spot >= 0 && !seen(spot)) spot = -1; lines(); foot(); }
    void choose(int r) {
        spot = r;
        if (spot >= 0 && !seen(spot)) { int t = lineOf(spot); for (int h = 0; t > 0 && h + page.lines[size_t(t - 1)].h < (FOOT - TOP) / 2; t--) h += page.lines[size_t(t - 1)].h; top = std::min(t, furthest()); }
        lines(); foot();
    }
    void step(int by) {
        const int n = int(page.runs.size());
        int i = spot;
        if (spot < 0 || !seen(spot)) { i = -1; for (int l = top; l < int(page.lines.size()); l++) if (page.lines[size_t(l)].runs) { i = int(page.lines[size_t(l)].first) - 1; break; } if (by < 0) i++; }
        const int l = spot >= 0 ? onLink() : -1;
        for (i += by; i >= 0 && i < n; i += by) { const auto& r = page.runs[size_t(i)]; if (r.link < 0 || r.link == l) continue; if (by < 0) while (i > 0 && page.runs[size_t(i - 1)].link == r.link) i--; choose(i); return; }
    }
    void follow() {
        if (!there(reading)) { toList(); say("That message has gone from the mail server"); return; }
        const std::string l = page.links[size_t(onLink())];
        if (l.compare(0, 8, "mailpic:") == 0 || l.compare(0, 9, "mailfile:") == 0) {
            const bool pic = l[4] == 'p';
            const Post::Box& b = post.boxes[size_t(reading.box)];
            request(std::string(pic ? "MP " : "MG ") + b.account + " " + std::to_string(b.valid) + " " + std::to_string(reading.uid) + " " + l.substr(pic ? 8 : 9) + "\n" + b.folder, PART);
        } else if (l.compare(0, 7, "mailto:") == 0) { Post::Letter w; w.to = l.substr(7, l.find('?') == l.npos ? l.npos : l.find('?') - 7); write(std::move(w), ""); }
        else { webAddress = l; if (leave()) go = GO_WEB; }
    }
    void pageKey(const Event& e) {
        switch (e.key) {
            case ESC: case BACK: if (line.busy() && !automatic) { stopped(); draw(); say("Stopped"); } else if (spot >= 0) choose(-1); else toList(); return;
            case 'n': case 'N': case 'p': case 'P': { if (view != READING) return; const int to = chosen + ((e.key | 32) == 'n' ? 1 : -1); if (to < 0 || to >= int(list.size())) { say((e.key | 32) == 'n' ? "That's the last" : "That's the first"); return; } if (line.busy() && !automatic) stopped(); chosen = to; openIt(list[size_t(to)]); return; }
            case TAB: step(e.shift ? -1 : 1); return;
            case RIGHT: step(1); return;
            case LEFT: step(-1); return;
            case ENTER: if (spot >= 0) follow(); else step(1); return;
            case ' ': case PAGEDOWN: scroll(std::max(top + 1, bottom() - 1)); return;
            case PAGEUP: { int h = 0, i = top; while (i > 0 && h + page.lines[size_t(i - 1)].h <= FOOT - TOP - 24) h += page.lines[size_t(--i)].h; scroll(std::min(i, top - 1)); return; }
            case DOWN: scroll(top + 2); return;
            case UP: scroll(top - 2); return;
            case ui::HOME: scroll(0); return;
            case END: scroll(furthest()); return;
            case DO_BIGGER: case DO_SMALLER: { const int to = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3); if (to == settings.size) return; settings.size = uint8_t(to); settingsChanged = true; spot = -1; page.setOut(to); top = std::min(top, furthest()); lines(); return; }
        }
    }
    void pagePen(const Event& e) {
        dragged = true; penY = 0;
        if (e.y >= FOOT) {
            if (view == LOOKING) { if (there(reading)) openIt(reading); else toList(); return; }
            if (line.busy() && !automatic) { if (e.x > W - 100) { stopped(); say("Stopped"); } return; }
            const int a = 10 + width("Back", SMALL) + 9, b = a + 18 + width("Answer", SMALL), c = b + 18 + width("Delete", SMALL);
            if (e.x < a) toList(); else if (e.x < c && !there(reading)) { toList(); say("That message has gone from the mail server"); } else if (e.x < b) answer(REPLY); else if (e.x < c) putAway(Post::GONE, "");
            return;
        }
        if (e.y < TOP) return;
        if (e.x >= W - 18) { scroll(furthest() * std::clamp(e.y - TOP - 8, 0, FOOT - TOP - 16) / (FOOT - TOP - 16)); return; }
        dragged = false; penY = e.y; penTop = top;
    }
    void drag(const Event& e) { if (!penY) return; const int by = (penY - e.y) / 14; if (by) dragged = true; if (dragged) scroll(penTop + by); }
    void lift(const Event& e) {
        const bool tapped = !dragged && penY;
        penY = 0;
        if (!tapped) return;
        int y = TOP + 2;
        for (int i = top; i < bottom(); i++) {
            const auto& l = page.lines[size_t(i)];
            if (e.y >= y && e.y < y + l.h) for (uint32_t r = l.first; r < l.first + l.runs; r++) { const auto& x = page.runs[r]; if (e.x < x.x - 3 || e.x > x.x + x.w + 3 || x.link < 0) continue; choose(int(r)); follow(); return; }
            y += l.h;
        }
        if (spot >= 0) choose(-1);
    }
    std::string plain(size_t most) const {           // the words of it, each line as it began
        std::string s;
        const std::string_view b = page.body;
        size_t i = b.find("\x01h\n");                // after what was put at the top
        for (i = i == b.npos ? 0 : i + 3; i < b.size() && s.size() < most; i++) {
            const char c = b[i];
            if (c == 1) { const char k = i + 1 < b.size() ? b[i + 1] : 'p'; if (k == '3' && b.compare(i + 2, 7, "With it") == 0) break; if (!s.empty() && k != 'n' && k != 'c' && !(k >= 'A' && k <= 'D')) s += '\n'; if (k >= 'A' && k <= 'D') s += "- "; if (k == 'q') s += "> "; i++; }
            else if (c == 2 || c == 6 || c == 7) i += 3;
            else if (c == '\n' || uint8_t(c) >= 32) s += c;
        }
        while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
        return s;
    }

    // ------------------------------------------------ writing one

    enum { FROM, TO, CC, BCC, SUBJECT, BODY };
    Post::Letter letter;
    std::string draft;                               // the file it's in, once it's in one
    std::string asIt;                                // how it was when it was last kept
    Field field[SUBJECT + 1];
    Editor editor;
    int on = TO, since = 0;
    bool blind = false;
    struct Person { std::string name, address, find; };
    std::vector<Person> people; bool met = false;    // everyone with an address
    std::vector<int> offered; int offer = -1;        // those that match what's being typed, and which is chosen

    void answer(int how) {
        const bool list_ = view == LIST;
        if (list_) { openIt(list[size_t(chosen)]); if (view != READING) return; }
        const Post::Message m = at(reading);
        const Post::Box& b = post.boxes[size_t(reading.box)];
        Post::Letter l;
        l.account = b.account;
        const std::string mine = post.account(b.account) ? lower(post.account(b.account)->address) : "";
        std::string sub = m.subject;
        const bool on_ = how == FORWARD_;
        const std::string pre = on_ ? "Fwd: " : "Re: ";
        for (bool more = true; more;) { more = false; for (const char* p : {"re: ", "re:", "fwd: ", "fwd:", "fw: ", "fw:"}) if (lower(sub).compare(0, strlen(p), p) == 0) { sub.erase(0, strlen(p)); more = true; } }
        l.subject = pre + trimmed(sub);
        const std::string when = Post::day(m.date, 0, true);
        if (!on_) {
            const std::string to = whole.reply.empty() ? m.address : whole.reply;
            l.to = m.who.empty() || m.who == to ? to : shown(m.who, to);
            if (how == REPLY_ALL) for (const std::string* s : {&whole.to, &whole.cc}) for (auto& p : several(*s)) { const std::string x = lower(addressIn(p)); if (x == mine || x == lower(to) || x.empty() || std::any_of(post.accounts.begin(), post.accounts.end(), [&](const auto& a) { return lower(a.address) == x; })) continue; l.cc += (l.cc.empty() ? "" : ", ") + p; }
            l.answersId = whole.id;
            l.answers = std::to_string(b.valid) + " " + std::to_string(m.uid) + " " + b.folder;
            std::string q = plain(6000), o;
            for (size_t i = 0; i <= q.size();) { const size_t e = std::min(q.find('\n', i), q.size()); o += ">" + (e > i && q[i] == '>' ? "" : std::string(e > i ? " " : "")) + q.substr(i, e - i) + "\n"; i = e + 1; }
            l.text = "\n" + signOff(l.account) + "\nOn " + when + ", " + (m.who.empty() ? m.address : m.who) + " wrote:\n" + o;
        } else l.text = "\n" + signOff(l.account) + "\n---- Passed on ----\nFrom: " + (m.who.empty() ? "" : m.who + " ") + "<" + m.address + ">\nDate: " + when + "\nSubject: " + m.subject + "\nTo: " + whole.to + "\n\n" + plain(40000) + "\n";
        write(std::move(l), "", true);
        if (on_ && m.files) say("Files that came with it aren't passed on. Put them on the card first, and then with this");
    }
    static std::string shown(const std::string& name, const std::string& address) { std::string n; for (char c : name) if (!strchr("\"\\<>", c)) n += c; return n.find_first_of(",;@()") == n.npos ? n + " <" + address + ">" : "\"" + n + "\" <" + address + ">"; }
    static std::vector<std::string> several(const std::string& s) {              // between commas that aren't in quotes
        std::vector<std::string> l(1);
        bool in = false;
        for (char c : s) { if (c == '"') in = !in; if ((c == ',' || c == ';') && !in) l.emplace_back(); else l.back() += c; }
        for (auto& p : l) p = trimmed(p);
        std::erase_if(l, [](const std::string& p) { return p.empty(); });
        return l;
    }
    static std::string addressIn(const std::string& p) { const size_t a = p.rfind('<'), b = p.rfind('>'); return trimmed(a != p.npos && b != p.npos && b > a ? p.substr(a + 1, b - a - 1) : p); }
    static bool good(const std::string& a) { const size_t k = a.find('@'); return k != a.npos && k && a.find('@', k + 1) == a.npos && a.find('.', k + 2) != a.npos && a.back() != '.' && a.find_first_of(" \t<>\"(),;:") == a.npos; }
    std::string signOff(const std::string& id) const { const auto* a = post.account(id); return a && !a->sign.empty() ? "\n" + a->sign + "\n" : ""; }

    void write(Post::Letter l, const std::string& name, bool ready = false) {
        if (l.account.empty() || !post.account(l.account)) {
            const Place& p = side[size_t(place)];
            l.account = p.kind == Place::BOX ? post.boxes[size_t(p.n)].account : post.accounts.empty() ? "" : post.accounts[0].id;
        }
        if (l.text.empty() && name.empty() && !ready) l.text = l.account.empty() ? "" : "\n" + signOff(l.account);
        letter = std::move(l);
        draft = name;
        field[TO].set(letter.to); field[CC].set(letter.cc); field[BCC].set(letter.bcc); field[SUBJECT].set(letter.subject);
        for (int i = TO; i <= SUBJECT; i++) field[i].most = i == SUBJECT ? 300 : 1500;
        blind = !letter.bcc.empty();
        editor.set(std::move(letter.text));
        letter.text.clear();
        asIt = gather().format();
        view = WRITING; on = letter.to.empty() ? TO : ready || !letter.subject.empty() ? BODY : SUBJECT; since = 0; offered.clear(); offer = -1;
        draw();
    }
    static std::string joined(const std::string& t) { std::string s; for (auto& p : several(t)) s += (s.empty() ? "" : ", ") + p; return s; }
    Post::Letter gather() const { Post::Letter l = letter; l.to = joined(field[TO].text); l.cc = joined(field[CC].text); l.bcc = joined(field[BCC].text); l.subject = trimmed(field[SUBJECT].text); l.text = editor.text; return l; }

    // Where each thing is on the screen: all of them, or while the words are being written, in one line.
    std::vector<int> slots() const { std::vector<int> l; if (post.accounts.size() > 1) l.push_back(FROM); l.push_back(TO); l.push_back(CC); if (blind) l.push_back(BCC); l.push_back(SUBJECT); return l; }
    static constexpr int EACH = 25, LABEL = 74;
    void fields() {
        static const char* const NAMES_[] = {"From", "To", "Copy to", "Secretly", "Subject"};
        if (on == BODY) {
            fill(0, TOP - 1, W, 22, 0);
            const std::string t = named(field[TO].text), s = field[SUBJECT].text.empty() ? "(no subject)" : field[SUBJECT].text;
            const std::string a = fitted("To " + t, 260, SMALL);
            ui::text(10, TOP, a, SMALL, 2);
            ui::text(290, TOP, fitted(s, W - 304, SMALL), SMALL, 2);
            fill(0, TOP + 21, W, 1, 1);
            if (editor.y != TOP + 22) editor.place(0, TOP + 22, W, FOOT - TOP - 22);
            editor.draw(true);
            return;
        }
        const auto l = slots();
        int y = TOP;
        for (int i : l) {
            fill(0, y - 1, W, EACH, 0);
            ui::text(LABEL - 8 - width(NAMES_[i]), y, NAMES_[i], TEXT, i == on ? 3 : 2);
            if (i == FROM) { const auto* a = post.account(letter.account); const std::string s = a ? a->address : "(no account)"; frame(LABEL, y, W - LABEL - 10, EACH - 2, i == on ? 3 : 1); ui::text(LABEL + 24, y - 1, s); if (i == on) for (int k = 0; k < 5; k++) { fill(LABEL + 8 + k, y + 11 - k, 1, k * 2 + 1, 3); fill(W - 20 - k, y + 11 - k, 1, k * 2 + 1, 3); } }
            else field[i].draw(LABEL, y, W - LABEL - 10, i == on, i == TO ? "Names from Contacts, or addresses" : "", EACH - 2);
            y += EACH;
        }
        fill(0, y - 1, W, 2, 0);
        fill(0, y, W, 1, 1);
        if (editor.y != y + 1 || editor.h != FOOT - y - 1) editor.place(0, y + 1, W, FOOT - y - 1);
        editor.draw(false);
        // Who it might be, over what's under the box.
        if (!offered.empty()) {
            editor.again();
            const int n = int(offered.size()), k = int(std::find(l.begin(), l.end(), on) - l.begin()), oy = TOP + (k + 1) * EACH - 2;
            fill(LABEL + 3, oy + 3, W - LABEL - 60, n * 20 + 4, 2); fill(LABEL, oy, W - LABEL - 60, n * 20 + 4, 0); frame(LABEL, oy, W - LABEL - 60, n * 20 + 4, 3);
            for (int i = 0; i < n; i++) { const Person& p = people[size_t(offered[size_t(i)])]; const std::string a = fitted(p.name.empty() ? p.address : p.name, 220); ui::text(LABEL + 8, oy + i * 20, a); if (!p.name.empty()) ui::text(LABEL + 240, oy + 1 + i * 20, fitted(p.address, 250, SMALL), SMALL, 2); if (i == offer) invert(LABEL + 2, oy + 2 + i * 20, W - LABEL - 64, 20); }
        }
    }

    void meet() {                                    // from Contacts, and whoever has written
        if (met) return;
        met = true;
        std::map<std::string, bool> had;
        auto one = [&](const std::string& name, const std::string& address) { const std::string a = lower(trimmed(address)); if (!good(a) || had[a] || people.size() >= 2000) return; had[a] = true; people.push_back({trimmed(name) == trimmed(address) ? "" : trimmed(name), trimmed(address), vcard::simple(name + " " + address)}); };
        std::string s;
        vcard::Book book;
        if (card.read("CONTACTS", "CONTACTS.VCF", s, 300000) && book.parse(s)) for (auto& c : book.cards) for (auto& l : c.lines) if (l.name == "EMAIL") one(c.shown, l.value);
        s = std::string();
        for (auto& b : post.boxes) for (auto& m : b.messages) one(m.who, m.address);
    }
    size_t lastBit(const std::string& t) const { size_t at_ = 0; bool in = false; for (size_t i = 0; i < t.size(); i++) { if (t[i] == '"') in = !in; if ((t[i] == ',' || t[i] == ';') && !in) at_ = i + 1; } while (at_ < t.size() && t[at_] == ' ') at_++; return at_; }
    void suggest() {
        offered.clear(); offer = -1;
        if (on != TO && on != CC && on != BCC) return;
        const std::string& t = field[on].text;
        const size_t a = lastBit(t);
        if (a >= t.size() || field[on].at != t.size() || t.find('<', a) != t.npos) return;
        meet();
        const std::string w = vcard::simple(t.substr(a));
        // Those with a word that starts with it.
        for (size_t i = 0; i < people.size() && offered.size() < 5; i++) { const std::string& f = people[i].find; for (size_t k = f.find(w); k != f.npos; k = f.find(w, k + 1)) if (!k || !isalnum(uint8_t(f[k - 1]))) { if (lower(people[i].address) != lower(t.substr(a))) offered.push_back(int(i)); break; } }
        if (!offered.empty()) offer = 0;
    }
    void accept(int i) { const Person& p = people[size_t(offered[size_t(i)])]; std::string& t = field[on].text; field[on].set(t.substr(0, lastBit(t)) + (p.name.empty() ? p.address : shown(p.name, p.address)) + ", "); offered.clear(); offer = -1; fields(); }

    void moveOn(int by) {
        auto l = slots();
        l.push_back(BODY);
        int i = int(std::find(l.begin(), l.end(), on) - l.begin()) + by;
        i = std::clamp(i, 0, int(l.size()) - 1);
        offered.clear(); offer = -1;
        const bool body = on == BODY;
        on = l[size_t(i)];
        if (on != BODY && on != FROM) field[on].at = field[on].text.size();
        if (body != (on == BODY)) { fill(0, TOP - 1, W, FOOT - TOP + 1, 0); editor.again(); }
        fields(); foot();
    }
    void writingKey(const Event& e) {
        if ((e.ctrl && (e.key == ENTER || (e.key | 32) == 'm')) || e.key == SEND) { send(true); return; }
        switch (e.key) {
            case LATER: send(false); return;
            case ATTACH: attach(); return;
            case UNATTACH: { std::vector<std::string> l; for (auto& f : letter.files) l.push_back(f); const int k = pick("Take off which?", l); if (k >= 0) letter.files.erase(letter.files.begin() + k); draw(); return; }
            case BLIND: blind = !blind; if (!blind) field[BCC].set(""); on = blind ? BCC : TO; fill(0, TOP - 1, W, FOOT - TOP + 1, 0); draw(); return;
            case THROW: if (ask("Throw this away?", "What you've written goes for good.", "Throw it away", "Keep it") == 0) { if (!draft.empty()) post.bin(Post::DRAFTS, draft); toList(); say("It's gone"); } else draw(); return;
            case ESC: if (!offered.empty()) { offered.clear(); offer = -1; draw(); return; } { const bool any = !gather().empty() && (gather().format() != asIt || !draft.empty()); if (leave()) { toList(); if (any) say("It's in Drafts"); } } return;
            case DO_BIGGER: case DO_SMALLER: { const int to = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3); if (to == settings.size) return; settings.size = uint8_t(to); settingsChanged = true; const bool c = editor.changed; const std::string t = std::move(editor.text); editor.set(t); editor.changed = c; draw(); return; }
        }
        if (e.ctrl && (e.key | 32) == 's') { keepDraft(); say("It's in Drafts"); return; }
        if (on == BODY) {
            if (e.key == TAB) { if (e.shift) moveOn(-1); return; }
            if (editor.key(e)) editor.draw(true); else if (e.key == UP) moveOn(-1);
            return;
        }
        if (!offered.empty()) {
            if (e.key == DOWN || e.key == UP) { offer = std::clamp(offer + (e.key == DOWN ? 1 : -1), 0, int(offered.size()) - 1); fields(); return; }
            if (e.key == ENTER || e.key == TAB) { accept(offer); return; }
        }
        if (e.key == ENTER || e.key == TAB || e.key == DOWN || e.key == UP) { moveOn(e.key == UP || (e.key == TAB && e.shift) ? -1 : 1); return; }
        if (on == FROM) {
            if (e.key != LEFT && e.key != RIGHT) return;
            size_t i = 0;
            while (i < post.accounts.size() && post.accounts[i].id != letter.account) i++;
            const size_t n = post.accounts.size();
            letter.account = post.accounts[(i + (e.key == LEFT ? n - 1 : 1)) % n].id;
            fields();
            return;
        }
        const bool open_ = !offered.empty();
        if (field[on].key(e)) { suggest(); if (open_ && offered.empty()) editor.again(); if (open_ || !offered.empty()) { fill(0, TOP - 1, W, FOOT - TOP + 1, 0); editor.again(); } fields(); }
    }
    void writingPen(const Event& e) {
        if (e.y >= FOOT) { if (e.x < 60) send(true); return; }
        if (on != BODY && !offered.empty()) {
            const auto l = slots();
            const int k = int(std::find(l.begin(), l.end(), on) - l.begin()), i = (e.y - (TOP + (k + 1) * EACH - 2)) / 20;
            if (e.x > LABEL && e.y >= TOP + (k + 1) * EACH - 2 && i < int(offered.size())) { accept(i); return; }
        }
        if (e.y < TOP) return;
        if (on == BODY) { if (e.y < TOP + 22) { on = TO; draw(); } else { editor.pen(e); editor.draw(true); } return; }
        const auto l = slots();
        const int k = (e.y - TOP) / EACH;
        offered.clear(); offer = -1;
        if (k < int(l.size())) { on = l[size_t(k)]; draw(); } else { on = BODY; fill(0, TOP - 1, W, FOOT - TOP + 1, 0); fields(); foot(); }
    }
    void attach() {
        std::vector<Fat::Entry> f;
        card.list("", f);
        std::vector<std::string> l;
        for (const char* k : {"WORDS", "SHEETS", "PICTURES", "DOWNLOAD", "NOTES"}) if (std::any_of(f.begin(), f.end(), [&](const auto& x) { return x.folder && x.name == k; })) l.push_back(k);
        for (auto& x : f) if (x.folder && x.name != "MAIL" && x.name != "WEB" && x.name != "SSH" && std::find(l.begin(), l.end(), x.name) == l.end()) l.push_back(x.name);
        if (l.empty()) { draw(); say("There are no folders with files in"); return; }
        const int k = pick("A file from which folder?", l);
        if (k >= 0) {
            card.list(l[size_t(k)], f);
            std::erase_if(f, [](const auto& x) { return x.folder; });
            std::stable_sort(f.begin(), f.end(), [](const auto& a, const auto& b) { return a.when > b.when; });
            std::vector<std::string> n;
            for (auto& x : f) n.push_back(x.name + "   (" + std::to_string((x.size + 1023) / 1024) + " KB)");
            const int i = n.empty() ? -1 : pick("Which file?", n);
            if (n.empty()) note = "There's nothing in there";
            else if (i >= 0) {
                size_t all = f[size_t(i)].size;
                for (auto& w : letter.files) if (std::vector<Fat::Entry> g; card.list(w.substr(0, w.find('/')), g)) for (auto& x : g) if (x.name == w.substr(w.find('/') + 1)) all += x.size;
                if (all > FILE_MOST * 2 || f[size_t(i)].size > FILE_MOST) note = "It's too big: a file can be 500 KB, and all of them 1 MB"; else { letter.files.push_back(l[size_t(k)] + "/" + f[size_t(i)].name); note = f[size_t(i)].name + " goes with it"; }
            }
        }
        draw();
    }
    // What's written is kept as a draft, unless it's nothing or it's the same as it was. False if someone would rather stay.
    bool keepDraft() {
        since = 0; editor.changed = false;
        Post::Letter l = gather();
        const std::string s = l.format();
        if (l.empty() || s == asIt) return true;
        if (!post.put(Post::DRAFTS, l, draft)) { say("It can't be saved: the card may be full, locked or out of its slot"); return false; }
        asIt = s;
        return true;
    }
    bool leave() {
        if (view != WRITING || keepDraft()) return true;
        const bool lose = ask("Leave it unsaved?", "What you've written couldn't be put on the card.", "Leave it", "Stay") == 0;
        if (!lose) draw();
        return lose;
    }
    void send(bool now_) {
        Post::Letter l = gather();
        int k = 0;
        for (int i : {TO, CC, BCC}) for (auto& p : several(field[i].text)) { k++; if (!good(addressIn(p))) { on = i; draw(); say("\u201C" + p + "\u201D isn't an email address"); return; } }
        if (!k) { on = TO; draw(); say("Who is it to?"); return; }
        if (l.subject.empty() && ask("Send it without a subject?", "", "Send it", "Go back") != 0) { on = SUBJECT; draw(); return; }
        if (l.account.empty()) { keepDraft(); toList(); say("It's in Drafts. Send and receive first, to find your accounts"); return; }
        if (l.id.empty()) { if (!secrets(card)) { draw(); return; } uint8_t b[6]; rnd::bytes(b, 6); for (uint8_t v : b) { l.id += "0123456789abcdef"[v >> 4]; l.id += "0123456789abcdef"[v & 15]; } }
        std::string name = draft.empty() ? "" : draft.substr(0, 8) + ".OUT";
        if (!post.put(Post::WAITING, l, name)) { draw(); say("It can't be saved: the card may be full, locked or out of its slot"); return; }
        if (!draft.empty()) post.bin(Post::DRAFTS, draft);
        draft.clear();
        toList();
        if (now_ && job == NOTHING) receive(); else say("It'll go the next time you send and receive");
    }

    // ------------------------------------------------ the web server

    enum Job { NOTHING, ACCOUNTS, SENDING, SYNCING, NAMES, PART } job = NOTHING;
    std::string me;
    Computer through;                                // the one it goes by way of
    bool stranger = false;                           // it doesn't know this Psion
    bool others = false;                            // there are others
    Download file;
    struct Up { std::string name, from, text; };     // from: a file, or it's just the text
    std::vector<Up> up;                              // still to be sent
    std::string data; size_t sent = 0;               // the one that's going, and how much of it has
    std::vector<size_t> asked;
    std::vector<Post::Account> told;
    std::map<std::string, std::string> going;        // which file each letter's in, by its id
    bool automatic = false;                          // it's looking by itself, so it keeps out of the way
    int above = 0;                                   // new ones that came while something else was being looked at
    uint32_t touched_ = 0;                           // when someone last did something
    static uint32_t looked;                          // and when it last looked, whether or not it was asked to
    void working() { if (!automatic) active(); }     // that doesn't stop it switching off
    static std::string many(int n) { return std::to_string(n) + (n == 1 ? " new message" : " new messages"); }
    int fresh = 0, went = 0, unsaved = 0; bool untouched = false;                // no one's moved since it began, so it can go to what's new
    std::string trouble;

    void findServer() {
        std::string s;
        Linked l;
        l.load();
        const Computer* c = l.use(Linked::MAIL);
        through = c ? *c : Computer();
        others = l.all.size() > 1;
        stranger = false;
        me.clear();
        card.read("WEB", "WEB.TXT", s, 200000);
        for (size_t i = 0; i < s.size();) { const size_t e = std::min(s.find('\n', i), s.size()); std::string x = s.substr(i, e - i); while (!x.empty() && x.back() == '\r') x.pop_back(); if (x.compare(0, 3, "me\t") == 0) me = x.substr(3); i = e + 1; }
    }
    // Which computer it comes by way of.
    void another() {
        if (job != NOTHING || line.busy()) stopped();
        watch = nullptr;
        const int k = connections(Linked::MAIL), was = through.n;
        watch = heard;
        findServer();
        if (k && k != GO_MAIL) { go = k; return; }
        draw();
        if (through.n && through.n != was) say("Email comes through " + through.called() + " now");
    }
    bool ready() {
        if (!through.ready()) {
            const int a = ask("Email comes by way of a computer", "Join it with Link, on the home screen, or add a web server.", "Go to Link", "Add one", 0);
            if (a == 0) { go = GO_LINK; return false; }
            if (a == 1) another();
            else draw();
            if (go || !through.ready()) return false;
        }
        if (!secrets(card)) { draw(); return false; }
        return true;
    }
    void ask_(const std::string& what) { line.ask(through.server(), through.pass, "POCKET1\n" + me + "\nd\n" + what); }
    void request(const std::string& what, Job j) {
        if (automatic && job != NOTHING) stopped();
        if (line.busy() || job != NOTHING) { say("It's busy with something. Wait a moment"); return; }
        if (!ready()) return;
        status = "Calling " + through.called(); trouble.clear();
        job = j;
        ask_(what);
        draw();
    }
    // It's time to look, if there's nothing else going on: only from the list, and not under anyone's fingers.
    void byItself() {
        const uint32_t t = hw::clock();
        if (!post.every || view != LIST || job != NOTHING || line.busy() || (t >= touched_ && t - touched_ < 3)) return;
        if (looked && t >= looked && t - looked < uint32_t(post.every) * 60) return;
        if (!through.ready() || stranger || !secretsReady(card)) return;
        note.clear();
        receive(true);
    }
    void receive(bool alone = false) {
        if (automatic) stopped();                    // someone's asking for it now
        if (line.busy() || job != NOTHING) { say("It's busy with something. Wait a moment"); return; }
        automatic = alone; looked = hw::clock(); untouched = true; told.clear(); fresh = went = 0; going.clear(); up.clear();
        request("ML", ACCOUNTS);
    }

    void upload() {                                  // what's waiting to go, and then what there is here
        std::string w;
        int n = 0;
        for (auto i = post.shelf[Post::WAITING].rbegin(); i != post.shelf[Post::WAITING].rend(); ++i) {
            Post::Letter l;
            if (!post.take(Post::WAITING, i->name, l) || l.id.empty()) continue;
            i->wrong.clear();
            const std::string k = std::to_string(n++);
            std::vector<std::string> names;
            int f = 0;
            for (auto& x : l.files) { const std::string b = "f" + k + "x" + std::to_string(f++); up.push_back({b, x, ""}); names.push_back(b + "\t" + x.substr(x.find('/') + 1)); }
            l.files = names;
            // (With the tabs that format() would take out.)
            std::string s = l.format();
            for (size_t p = 0; (p = s.find("\nFile\t", p)) != s.npos && p < s.find("\n\n");) { p += 6; const size_t sp = s.find(' ', p); if (sp != s.npos) s[sp] = '\t'; }
            up.push_back({"m" + k, "", s});
            going[l.id] = i->name;
            w += "W\t" + l.id + "\t" + l.account + "\tm" + k + "\n";
        }
        up.push_back({"all", "", post.request(asked) + w});
        job = SENDING;
        data.clear(); sent = 0;
        nextUp(true);
    }
    void nextUp(bool start) {
        if (!start && sent >= data.size()) { up.erase(up.begin()); start = true; }
        if (up.empty()) { data = std::string(); job = SYNCING; ask_("MS all " + std::to_string(Post::clock())); return; }
        if (start) {
            sent = 0;
            const Up& u = up.front();
            if (u.from.empty()) data = u.text;
            else {
                const size_t k = u.from.find('/');
                if (!card.read(u.from.substr(0, k), u.from.substr(k + 1), data, FILE_MOST)) { finished("\u201C" + u.from + "\u201D isn't on the card any more, so nothing was sent"); return; }
                status = "Sending " + u.from.substr(k + 1);
            }
        }
        if (!up.front().from.empty() && data.size() > CHUNK * 2) status = "Sending " + up.front().from.substr(up.front().from.find('/') + 1) + ", " + std::to_string(sent * 100 / data.size()) + "%";
        working();
        foot();
        const std::string piece = data.substr(sent, CHUNK);
        ask_("MU " + up.front().name + " " + std::to_string(sent) + "\n" + piece);
        sent += std::max<size_t>(1, piece.size());
    }
    void stopped() { line.close(); file.stop(); finished(""); }
    void finished(const std::string& why) {
        const Job was = job;
        const bool alone = automatic;
        job = NOTHING; automatic = false;
        if (why.find("needs pairing") != why.npos) stranger = true;                  // asking over and over only gets it kept out
        if (alone && why == "It was switched off") looked = 0;                       // so it looks when it's on again
        up.clear(); data = std::string();
        for (auto& b : post.boxes) for (auto& m : b.messages) m.told = 0;
        post.save();
        if (was != NAMES && was != PART) { const int w = place; const Place p = side[size_t(w)]; places(); for (size_t i = 0; i < side.size(); i++) if (side[i].kind == p.kind && side[i].n == p.n) place = int(i); if (view == LIST) { fillList(); draw(); } }
        if (!why.empty() && !(alone && (view != LIST || why == "Nothing new" || why == "It was switched off"))) say(why); else foot();
    }
    // Keeps what's on the card right, before it's switched off or something else is opened.
    void keepSafe() { if (view == WRITING) keepDraft(); post.save(); }

    void arrived() {
        if (!line.paired.id.empty()) { Linked::met(through.n, line.paired); line.paired = {}; keepSecrets(card); findServer(); }
        Link::Message m;
        while (line.take(m)) {
            if (job == NOTHING) continue;
            auto word = [&](size_t& i) { const size_t e = std::min(m.data.find('\0', i), m.data.size()); std::string s = m.data.substr(std::min(i, m.data.size()), e - std::min(i, e)); i = e + 1; return s; };
            size_t i = 0;
            switch (m.kind) {
                case 'S': if (!m.data.empty()) { status = m.data; working(); foot(); } break;
                case 'E': file.stop(); finished(m.data.find("doesn't understand") != std::string::npos ? "The web server needs bringing up to date before it can do email: spot its installer again" : m.data + (others && !line.on() ? ". Ctrl+U goes through another" : "")); break;
                case 'A': if (job == ACCOUNTS) { Post::Account a; a.id = word(i); a.address = word(i); a.name = word(i); a.sign = word(i); told.push_back(a); } break;
                case 'O': { const std::string id = word(i), w = word(i); if (const auto k = going.find(id); k != going.end() && !w.empty()) { if (w[0] == '1') { went++; post.move(Post::WAITING, k->second, Post::SENT); if (w.size() > 1) trouble = w.substr(1); } else { post.wrong(k->second, w.substr(1)); trouble = "Not sent: " + w.substr(1); } } break; }
                case 'U': post.updated(m.data, asked); fillList(); if (view == LIST) { sides(); rows(); } break;
                case 'M': { bool f = false; if (post.arrived(m.data, asked, f)) fresh += f; else if (post.failed) { line.close(); finished("The card may be full, locked or out of its slot"); break; } working(); if (++unsaved >= 25) { unsaved = 0; post.save(); } fillList(); if (untouched && f && view == LIST && !shelved()) chosen = first = 0; if (view == LIST) { sides(); rows(); } break; }
                case 'T': { const std::string id = word(i); const auto* a = post.account(id); trouble = (a ? a->address + ": " : "") + word(i); break; }
                case 'L': { auto& l = folders[foldersOf]; l.clear(); for (size_t k = 0; k < m.data.size();) { const size_t e = std::min(m.data.find('\n', k), m.data.size()); if (e > k) l.push_back(m.data.substr(k, e - k)); k = e + 1; } break; }
                case 'F': if (!file.begin(m.data)) { line.close(); finished(file.why); } else { status = file.progress(); foot(); } break;
                case 'B': if (!file.more(m.data)) { line.close(); finished(file.why); } else { working(); status = file.progress(); foot(); } break;
                case 'P': { std::string s; Page p; if (view == READING && unpack(m.data, 0, PAGE_MOST, s) && p.parse(s)) { page = std::move(p); page.setOut(settings.size); view = LOOKING; top = 0; spot = -1; draw(); } break; }
                case 'I':
                    if (view == LOOKING && m.data.size() > 6) {
                        auto n = [&](size_t k) { return int(uint8_t(m.data[k]) | uint8_t(m.data[k + 1]) << 8); };
                        std::string dots;
                        if (n(2) <= 600 && n(4) <= 400 && unpack(m.data, 6, 60000, dots)) { page.picture(size_t(n(0)), n(2), n(4), std::move(dots)); page.setOut(settings.size); draw(); }
                    }
                    break;
                case 'D': done(); break;
            }
        }
    }
    void done() {
        switch (job) {
            case ACCOUNTS: {
                if (told.empty()) { finished("There are no email accounts yet. Add one in Kilobyte Pocket Link, on the computer"); return; }
                auto same = [](const Post::Account& a, const Post::Account& b) { return a.id == b.id && a.address == b.address && a.name == b.name && a.sign == b.sign; };
                if (const std::string lost = post.without(told); !lost.empty()) {
                    if (automatic) { finished(through.called() + " doesn't have " + lost + ", so nothing was changed"); return; }
                    if (ask(fitted(through.called() + " doesn't have " + lost, 420, ::BOLD), "Its messages here would go. They stay on the mail server.", "Go on", "Not now") != 0) { line.close(); draw(); finished(""); return; }
                    draw();
                }
                if (!std::equal(told.begin(), told.end(), post.accounts.begin(), post.accounts.end(), same)) { gone = reading = {-1, 0}; list.clear(); post.nowHas(told); places(); fillList(); if (view == LIST) draw(); }
                upload();
                return;
            }
            case SENDING: nextUp(false); return;
            case SYNCING: if (view != LIST) above += fresh; finished(!trouble.empty() ? trouble : (went ? std::to_string(went) + " sent. " : "") + (fresh ? many(fresh) : "Nothing new")); return;
            case NAMES: { job = NOTHING; if (foldersFor == FOLDERS && view == LIST) chooseFolders(foldersOf); else if (foldersFor == MOVE_TO && view == LIST && !list.empty()) moveTo(); else foot(); return; }
            case PART: { job = NOTHING; if (file.on) { const std::string s = file.name + " is on the card, in " + file.folder; file.stop(); say(s); } else foot(); return; }
            default: foot();
        }
    }
};
Mail* Mail::self = nullptr;
uint32_t Mail::looked = 0;
}

int mail(Fat& card) { return Mail(card).run(); }
std::string mailSummary(Fat& card) { return Post::summary(card); }
