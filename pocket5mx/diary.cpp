// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The diary: a week at a time, or a day with its month beside it. It's kept on the card as DIARY\DIARY.ICS,
// which other calendars can open, and one of theirs can be put there instead.
#include "diary.h"
#include "alarms.h"
#include "fat.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>

namespace {
using namespace ui;
using namespace calendar;
constexpr const char* FOLDER = "DIARY";
constexpr const char* NAME = "DIARY.ICS";
constexpr int TOP = 24, FOOT = 220, SIDE = 196;
const char* const SHORT[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
const char* const REPEATS[5] = {"Just once", "Every day", "Every week", "Every month", "Every year"};

const char* longDay(int d) { return DAYS[(weekday(d) + 2) % 7]; }
int today() { const Now n = now(); return dayOf(n.year, n.month, n.day); }
std::string sayDate(int d, bool year = true) { const Date t = dateOf(d); return std::string(longDay(d)) + " " + std::to_string(t.day) + " " + MONTHS[t.month] + (year ? " " + std::to_string(t.year) : ""); }
std::string sayAlarm(int m, bool allDay) {
    if (m == Entry::NONE) return "None";
    if (allDay) {                                    // a time, on the day or before
        const int at = ((-m % 1440) + 1440) % 1440, days = (m + at) / 1440;
        return showTime(at) + (days == 0 ? " that day" : days == 1 ? " day before" : ", " + std::to_string(days) + " days");
    }
    if (!m) return "When it starts";
    const int a = m < 0 ? -m : m;
    const std::string s = a % 1440 == 0 ? std::to_string(a / 1440) + (a == 1440 ? " day" : " days") : a % 60 == 0 ? std::to_string(a / 60) + (a == 60 ? " hour" : " hours") : std::to_string(a) + " minutes";
    return s + (m < 0 ? " after" : " before");
}
// "10:30 Dentist", or "10:30-11:15 Dentist": takes the times off the front.
bool takeTime(std::string& what, std::string& from, std::string& to) {
    size_t used;
    if (readTime(what, &used) < 0 || what.substr(0, used).find_first_not_of("0123456789") == std::string::npos || used >= what.size() || (what[used] != ' ' && what[used] != '-')) return false;
    from = what.substr(0, used);
    what.erase(0, used);
    if (what[0] == '-' && readTime(std::string_view(what).substr(1), &used) >= 0) { to = what.substr(1, used); what.erase(0, used + 1); }
    while (!what.empty() && what[0] == ' ') what.erase(0, 1);
    return true;
}
std::string when(const Entry& e) { return e.from < 0 ? "" : e.to < 0 ? showTime(e.from) : showTime(e.from) + "\u2013" + showTime(e.to); }

class Screen {
public:
    explicit Screen(DiaryFile& f) : file(f), d(f.diary) { day = today(); }

    int run() {
        draw();
        for (;;) {
            const Event e = wait();
            if (e.kind == Event::TICK) { header(); continue; }
            const bool leave = e.kind == Event::KEY ? key(e) : e.kind == Event::PEN && pen(e);
            if (going && going != GO_DIARY) return going;
            going = 0;
            if (leave) return then;
        }
    }

private:
    DiaryFile& file;
    Diary& d;
    int day, then = GO_HOME, going = 0;              // going: an icon tapped while changing an entry
    bool week = true;
    int chosen = 0, first = 0;                       // in a day's list
    std::string head;

    // ------------------------------------------------ keys and the pen

    bool key(const Event& e) {
        if (e.key == DO_MENU) {
            static const Item I[] = {{"New entry", 'n', true}, {"Today", 't', true}, {"Week or day", TAB}, {"Week or month before", PAGEUP}, {"Week or month after", PAGEDOWN}, {"Delete this entry", 'd', true}, {"Home", GO_HOME}};
            const Event m = menu(I, 7);
            return m.key && key(m);
        }
        if (isGo(e.key) && e.key != GO_DIARY) { then = e.key; return true; }
        if (e.key == GO_DIARY) { week = true; go(today()); return false; }
        if (e.ctrl) {
            if ((e.key | 32) == 'n') add("");
            else if ((e.key | 32) == 'd') take();
            else if ((e.key | 32) == 't') go(today());
            else if ((e.key | 32) == 'q') return true;
            return false;
        }
        switch (e.key) {
            case ESC: if (week) return true; week = true; draw(); return false;
            case HOME: go(today()); return false;
            case PAGEUP: go(week ? day - 7 : month(-1)); return false;
            case PAGEDOWN: go(week ? day + 7 : month(1)); return false;
            case TAB: week = !week; chosen = 0; draw(); return false;
        }
        if (week) switch (e.key) {
            case UP: go(day - 1); return false;
            case DOWN: go(day + 1); return false;
            // Thursday to Sunday are beside the month's name, Monday, Tuesday and Wednesday.
            case LEFT: go(day - (weekday(day) <= 3 ? 3 : 4)); return false;
            case RIGHT: go(day + (weekday(day) <= 3 ? 4 : 3)); return false;
            case ENTER: week = false; chosen = 0; draw(); return false;
        } else {
            const int n = int(d.on(day).size());
            switch (e.key) {
                case UP: if (chosen > 0) { chosen--; list(); } return false;
                case DOWN: if (chosen + 1 < n) { chosen++; list(); } return false;
                case LEFT: go(day - 1); return false;
                case RIGHT: go(day + 1); return false;
                case ENTER: if (n) change(); else add(""); return false;
                case BACK: case FORWARD: take(); return false;
            }
        }
        if (e.key >= ' ' && e.key < UP) add(e.key);
        return false;
    }

    int month(int by) const {
        const Date t = dateOf(day);
        const int m = t.year * 12 + t.month + by, y = m / 12, k = m % 12;
        return dayOf(y, k, std::min(t.day, daysIn(y, k)));
    }

    void go(int to) {
        to = std::clamp(to, dayOf(1900, 0, 1), dayOf(2199, 11, 31));
        const bool same = week ? to - weekday(to) == day - weekday(day) : false;
        const int was = day;
        day = to;
        chosen = 0;
        if (same) { cell(was); cell(day); header(); } else draw();
    }

    bool pen(const Event& e) {
        if (e.y >= FOOT) {
            if (e.x < 120) add("");
            else if (e.x < 220) go(today());
            else if (e.x < 330) { week = !week; draw(); }
            return false;
        }
        if (e.y < TOP) { if (e.x > W / 2 - 170 && e.x < W / 2 + 170) go(e.x < W / 2 ? (week ? day - 7 : day - 1) : (week ? day + 7 : day + 1)); return false; }
        if (week) {
            const int slot = (e.y - TOP) / 49 + (e.x >= W / 2 ? 4 : 0), to = day - weekday(day) + slot - 1;
            if (slot == 0) return false;
            if (to == day) { week = false; draw(); } else go(to);
        } else if (e.x < SIDE) {
            const int row = (e.y - TOP - 42) / 18, column = (e.x - 7) / 26;
            if (e.y >= TOP + 42 && column < 7 && row < 6) go(monthStart() + row * 7 + column);
            else if (e.y < TOP + 24) go(month(e.x < SIDE / 2 ? -1 : 1));
        } else {
            const int n = first + (e.y - TOP - 4) / 24;
            if (n < int(d.on(day).size())) { if (n == chosen) change(); else { chosen = n; list(); } }
        }
        return false;
    }

    // ------------------------------------------------ changing it

    void add(int c) {
        std::string s;
        if (c < 0x80) s = char(c); else if (c < 0x800) { s = char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
        add(s);
    }
    void add(const std::string& typed) {
        if (file.locked) { sorry(); return; }
        Entry e;
        e.day = day;
        e.text = typed;
        if (!form(e, true)) { draw(); return; }
        e.uid = d.freshId(uint32_t(today()) * 86400 + uint32_t(now().hour * 3600 + now().minute * 60 + now().second));
        d.entries.push_back(e);
        keep(e);
    }

    void change() {
        const auto all = d.on(day);
        if (all.empty()) return;
        const int i = all[size_t(std::min(chosen, int(all.size()) - 1))];
        if (file.locked) { sorry(); return; }
        Entry e = d.entries[size_t(i)];
        if (e.fixed) {
            if (ask(fitted(e.text, 500, BOLD), "This came from another calendar, so it can't be changed here.", "Delete", "Keep it") == 0) erase(i); else draw();
            return;
        }
        const int r = form(e, false);
        if (!r) { draw(); return; }
        if (r == 2) { take(); return; }
        d.entries[size_t(i)] = e;
        keep(e);
    }

    void take() {
        const auto all = d.on(day);
        if (week || all.empty()) return;
        if (file.locked) { sorry(); return; }
        const int i = all[size_t(std::min(chosen, int(all.size()) - 1))];
        Entry& e = d.entries[size_t(i)];
        if (e.repeat != ONCE && !e.fixed && e.days == 1) {
            const int a = ask(fitted("\u201C" + e.text + "\u201D repeats", 500, BOLD), "Take away all of them, or just the one on this day?", "All", "This one");
            if (a == 1) { e.except.push_back(day); store(); }
            else if (a == 0) { erase(i); return; }
            draw();
            return;
        }
        if (ask("Delete this entry?", fitted("\u201C" + e.text + "\u201D goes for good.", 420), "Delete", "Keep it") == 0) erase(i); else draw();
    }

    void erase(int i) { d.entries.erase(d.entries.begin() + i); store(); draw(); }
    void keep(const Entry& e) {
        if (!e.isOn(day)) day = e.day;
        store();
        const auto all = d.on(day);
        for (size_t k = 0; k < all.size(); k++) if (d.entries[size_t(all[k])].uid == e.uid) chosen = int(k);
        draw();
    }
    void store() { alarms::plan(d); if (!file.save()) ask("The diary couldn't be saved", "The card may be full, locked or out of its slot. It'll try again next time.", "OK"); }
    void sorry() { ask("This diary can't be changed", "DIARY.ICS on the card is too big, or isn't a calendar. Rename it to start again.", "OK"); draw(); }

    // Asks for everything about an entry. 0: never mind, 1: done, 2: delete it.
    int form(Entry& e, bool isNew) {
        enum { WHAT, DAY, FROM, TO, LASTS, AGAIN, ALARM, FIELDS };
        constexpr int w = 520, h = 190, x = (W - w) / 2, y = (H - h) / 2;
        struct Box { int x, y, w; const char* label; };
        static constexpr Box BOX[FIELDS] = {{x + 86, y + 34, w - 104, "What"}, {x + 86, y + 64, w - 104, "Day"}, {x + 86, y + 94, 78, "From"}, {x + 208, y + 94, 78, "To"},
                                            {x + 442, y + 94, 60, "Days"}, {x + 86, y + 124, 158, "Repeats"}, {x + 308, y + 124, 194, "Alarm"}};
        std::string s[FIELDS];
        s[WHAT] = e.text;
        if (e.from >= 0) s[FROM] = showTime(e.from);
        if (e.to >= 0) s[TO] = showTime(e.to);
        s[LASTS] = std::to_string(e.days);
        int start = e.day, again = e.repeat, on = WHAT, alarm = e.alarm;
        size_t at = s[WHAT].size();
        std::string wrong;
        auto typed = [](int f) { return f != DAY && f != AGAIN && f != ALARM; };
        auto alarms = [&] { return s[FROM].empty() ? std::vector<int>{Entry::NONE, -540, 360, 900} : std::vector<int>{Entry::NONE, 0, 5, 10, 15, 30, 60, 120, 1440}; };
        // It may be one that isn't in the list, from somewhere else.
        auto alarmFits = [&] { const auto l = alarms(); return std::find(l.begin(), l.end(), alarm) != l.end() || (alarm == e.alarm && s[FROM].empty() == (e.from < 0)); };
        auto field = [&](int f) {
            const Box& b = BOX[f];
            fill(b.x, b.y, b.w, 26, 0);
            frame(b.x, b.y, b.w, 26, f == on ? 3 : 2);
            if (f == on) frame(b.x + 1, b.y + 1, b.w - 2, 24, 3);
            if (!typed(f)) {
                const std::string t = f == DAY ? sayDate(start) : f == AGAIN ? REPEATS[again] : sayAlarm(alarm, s[FROM].empty());
                ui::text(b.x + (b.w - width(t)) / 2, b.y + 1, t);
                for (int k = 0; k < 6; k++) { fill(b.x + 8 + k, b.y + 13 - k, 1, k * 2 + 1, f == on ? 3 : 2); fill(b.x + b.w - 9 - k, b.y + 13 - k, 1, k * 2 + 1, f == on ? 3 : 2); }
                return;
            }
            // Along far enough to see the cursor.
            size_t from = 0;
            const std::string_view v = s[f];
            if (f == on) while (width(v.substr(from, at - from)) > b.w - 20) next(v, from);
            ui::text(b.x + 7, b.y + 1, v.substr(from), TEXT, 3, b.x + b.w - 5);
            if (f == on) fill(b.x + 6 + width(v.substr(from, at - from)), b.y + 4, 2, 18, 3);
            if (f == FROM && s[FROM].empty() && f != on) ui::text(b.x + 7, b.y + 1, "All day", TEXT, 2);
        };
        auto bottom = [&] {
            fill(x + 4, y + 156, w - 8, 28, 0);
            if (!wrong.empty()) { ui::text(x + 18, y + 159, wrong, BOLD); return; }
            ui::text(x + 18, y + 161, isNew ? "Enter saves    Esc leaves it" : "Enter saves    Esc leaves it    Ctrl+D deletes", SMALL, 2);
            frame(x + w - 108, y + 156, 90, 26, 3); ui::text(x + w - 108 + (90 - width("Save")) / 2, y + 157, "Save");
        };
        auto paint = [&] {
        fill(x + 4, y + 4, w, h, 2); fill(x, y, w, h, 0); frame(x, y, w, h, 3); frame(x + 1, y + 1, w - 2, h - 2, 3);
        ui::text(x + 18, y + 6, isNew ? "New entry" : "Change this entry", BOLD);
        for (int f = 0; f < FIELDS; f++) { ui::text(BOX[f].x - 8 - width(BOX[f].label), BOX[f].y + 1, BOX[f].label); field(f); }
        bottom();
        };
        paint();
        auto move = [&](int to) {
            // A time at the front of what it is goes where it belongs.
            if (on == WHAT && s[FROM].empty()) if (takeTime(s[WHAT], s[FROM], s[TO])) { field(WHAT); field(FROM); field(TO); }
            if (!alarmFits()) { alarm = Entry::NONE; field(ALARM); }
            const int was = on; on = (to + FIELDS) % FIELDS; if (typed(on)) at = s[on].size(); field(was); field(on); };
        auto turn = [&](int by) { if (on == DAY) start = std::clamp(start + by, dayOf(1900, 0, 1), dayOf(2199, 11, 31)); else if (on == AGAIN) again = (again + (by > 0 ? 1 : 4)) % 5;
            else { const auto l = alarms(); const int n = int(l.size()); int k = int(std::find(l.begin(), l.end(), alarm) - l.begin()); k = k == n ? 0 : (k + (by > 0 ? 1 : n - 1)) % n; alarm = l[size_t(k)]; }
            field(on); };
        for (;;) {
            Event v = wait();
            if (v.kind == Event::KEY && v.key == DO_CLIP) { if (!typed(on)) continue; v = clipMenu(); if (!v.key) continue; }
            bool save = false;
            if (v.kind == Event::PEN) {
                if (v.x < x || v.x >= x + w || v.y < y || v.y >= y + h) return 0;
                if (v.y >= y + 152 && v.x >= x + w - 114) save = true;
                for (int f = 0; f < FIELDS; f++) if (v.x >= BOX[f].x && v.x < BOX[f].x + BOX[f].w && v.y >= BOX[f].y && v.y < BOX[f].y + 28) {
                    if (f != on) move(f);
                    if (!typed(f)) turn(v.x < BOX[f].x + BOX[f].w / 2 ? -1 : 1);
                    break;
                }
            } else if (v.kind == Event::KEY) {
                if (!wrong.empty()) { wrong.clear(); bottom(); }
                std::string& t = s[on];
                if (v.key == ESC) return 0;
                if (isGo(v.key)) {
                    const bool same = s[WHAT] == e.text && start == e.day && again == e.repeat && alarm == e.alarm && s[FROM] == (e.from < 0 ? "" : showTime(e.from)) && s[TO] == (e.to < 0 ? "" : showTime(e.to)) && s[LASTS] == std::to_string(e.days);
                    const int a = same ? 1 : ask("Save this first?", "You've changed it, but not saved it.", "Save", "Forget it", 0);
                    if (a == 1) { going = v.key; return 0; }
                    paint();
                    if (a < 0) continue;
                    going = v.key;
                    v.key = ENTER;
                }
                if (v.ctrl && (v.key | 32) == 'd') { if (!isNew) return 2; continue; }
                if (v.ctrl && typed(on)) {
                    if ((v.key | 32) == 'c' || (v.key | 32) == 'x') clip = t;
                    if ((v.key | 32) == 'x') { t.clear(); at = 0; field(on); }
                    if ((v.key | 32) == 'v' && t.size() + clip.size() <= (on == WHAT ? 300u : 7u)) { for (char c : clip) t.insert(t.begin() + long(at++), uint8_t(c) < ' ' ? ' ' : c); field(on); }
                }
                if (v.ctrl) continue;
                switch (v.key) {
                    case ENTER: save = true; break;
                    case TAB: move(on + (v.shift ? -1 : 1)); continue;
                    case DOWN: move(on == WHAT ? DAY : on == DAY ? FROM : on == FROM ? AGAIN : on == TO || on == LASTS ? ALARM : WHAT); continue;
                    case UP: move(on == WHAT ? AGAIN : on == DAY ? WHAT : on == FROM || on == TO || on == LASTS ? DAY : on == AGAIN ? FROM : TO); continue;
                    case PAGEUP: if (on == DAY) turn(-7); continue;
                    case PAGEDOWN: if (on == DAY) turn(7); continue;
                    case LEFT: if (!typed(on)) turn(-1); else if (!at && (on == TO || on == LASTS)) move(on - 1); else if (at) { at = before(t, at); field(on); } continue;
                    case RIGHT: if (!typed(on)) turn(1); else if (at == t.size() && (on == FROM || on == TO)) move(on + 1); else if (at < t.size()) { next(t, at); field(on); } continue;
                    case HOME: at = 0; if (typed(on)) field(on); continue;
                    case END: at = t.size(); if (typed(on)) field(on); continue;
                    case BACK: if (typed(on) && at) { const size_t b = before(t, at); t.erase(b, at - b); at = b; field(on); } continue;
                    case FORWARD: if (typed(on) && at < t.size()) { size_t b = at; next(t, b); t.erase(at, b - at); field(on); } continue;
                    default:
                        if (v.key == ' ' && !typed(on)) { turn(1); continue; }
                        if (!typed(on) || v.key < ' ' || v.key >= UP || t.size() > (on == WHAT ? 300u : 7u)) continue;
                        char c[3]; int n = 0;
                        if (v.key < 0x80) c[n++] = char(v.key); else if (v.key < 0x800) { c[n++] = char(0xC0 | v.key >> 6); c[n++] = char(0x80 | (v.key & 63)); } else { c[n++] = char(0xE0 | v.key >> 12); c[n++] = char(0x80 | (v.key >> 6 & 63)); c[n++] = char(0x80 | (v.key & 63)); }
                        t.insert(at, c, size_t(n)); at += size_t(n);
                        field(on);
                        continue;
                }
            }
            if (!save) continue;
            // "10:30 Dentist" will do, too; or "10:30-11:15 Dentist".
            std::string what = s[WHAT], from = s[FROM], to = s[TO];
            if (from.empty()) takeTime(what, from, to);
            while (!what.empty() && what[0] == ' ') what.erase(0, 1);
            while (!what.empty() && what.back() == ' ') what.pop_back();
            const int a = from.empty() ? -1 : readTime(from), b = to.empty() ? -1 : readTime(to), n = atoi(s[LASTS].c_str());
            int bad = -1;
            if (what.empty()) { wrong = "Say what it is"; bad = WHAT; }
            else if (!from.empty() && a < 0) { wrong = "That isn't a time. Try 10:30 or 2.15pm"; bad = FROM; }
            else if (!to.empty() && b < 0) { wrong = "That isn't a time. Try 10:30 or 2.15pm"; bad = TO; }
            else if (b >= 0 && a < 0) { wrong = "When does it start?"; bad = FROM; }
            else if (b >= 0 && b <= a) { wrong = "It ends before it starts"; bad = TO; }
            else if (n < 1 || n > 400) { wrong = "From 1 to 400 days"; bad = LASTS; }
            else if (n > 1 && a >= 0) { wrong = "Only all-day entries can last for days"; bad = LASTS; }
            if (bad >= 0) { move(bad); bottom(); going = 0; continue; }
            if (e.repeat != again || e.day != start) { e.every = 1; e.count = 0; e.until = 0x7FFFFFFF; e.on = 0; e.nth = 0; e.except.clear(); }
            e.text = what; e.day = start; e.from = a; e.to = b; e.days = n; e.repeat = Repeat(again);
            e.alarm = alarm;
            return 1;
        }
    }

    // ------------------------------------------------ drawing

    void header() {
        const Now t = now();
        char clock[8];
        snprintf(clock, sizeof clock, "%02d:%02d", t.hour, t.minute);
        std::string title;
        if (week) {
            const Date a = dateOf(day - weekday(day)), b = dateOf(day - weekday(day) + 6);
            title = std::to_string(a.day) + (a.month != b.month ? " " + std::string(MONTHS[a.month]) : "") + (a.year != b.year ? " " + std::to_string(a.year) : "") + " \u2013 " + std::to_string(b.day) + " " + MONTHS[b.month] + " " + std::to_string(b.year);
        } else title = sayDate(day);
        const std::string h = title + clock;
        if (h == head) return;
        head = h;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "Diary", BOLD);
        const int tw = width(title, BOLD), tx = (W - tw) / 2;
        ui::text(tx, 0, title, BOLD);
        for (int k = 0; k < 6; k++) { fill(tx - 22 + k, 11 - k, 1, k * 2 + 1, 3); fill(tx + tw + 21 - k, 11 - k, 1, k * 2 + 1, 3); }
        ui::text(W - 14 - width(clock), 0, clock);
        invert(0, 0, W, TOP - 1);
    }

    void draw() {
        head.clear();
        fill(0, TOP - 1, W, H, 0);
        header();
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "+ New entry", SMALL);
        ui::text(130, FOOT + 1, "Today", SMALL);
        ui::text(230, FOOT + 1, week ? "Day" : "Week", SMALL);
        const char* f = week ? "Type to add    Enter opens the day    Esc home" : "Type to add    Enter changes    Ctrl+D deletes    Esc week";
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
        if (week) {
            fill(W / 2, TOP, 1, FOOT - TOP, 2);
            const Date m = dateOf(day - weekday(day) + 3);
            ui::text(10, TOP + 3, MONTHS[m.month], BOLD);
            ui::text(10, TOP + 23, "Week " + std::to_string(weekOf(day)), SMALL, 2);
            for (int i = 0; i < 7; i++) cell(day - weekday(day) + i);
        } else { monthBox(); fill(SIDE, TOP, 1, FOOT - TOP, 2); list(); }
    }

    void cell(int n) {
        const int slot = weekday(n) + 1, x = slot >= 4 ? W / 2 + 1 : 0, y = TOP + slot % 4 * 49;
        fill(x, y, W / 2 - 1, 48, 0);
        if (slot != 4) fill(x, y, W / 2 - 1, 1, 1);
        const std::string date = std::to_string(dateOf(n).day);
        const char* name = n == today() ? "Today" : SHORT[weekday(n)];
        ui::text(x + 25 - width(date, BOLD) / 2, y + 4, date, BOLD);
        ui::text(x + 25 - width(name, SMALL) / 2, y + 24, name, SMALL);
        if (n == day) invert(x, y + 1, 50, 48);
        const auto all = d.on(n);
        const int fits = all.size() > 3 ? 2 : 3;
        for (int i = 0; i < std::min(int(all.size()), fits); i++) {
            const Entry& e = d.entries[size_t(all[size_t(i)])];
            int tx = x + 58;
            if (e.from >= 0) { ui::text(tx, y + i * 15 + 1, showTime(e.from), SMALL, 2); tx += 40; }
            ui::text(tx, y + i * 15 + 1, fitted(e.text, x + W / 2 - 8 - tx, SMALL), SMALL);
        }
        if (all.size() > 3) ui::text(x + 58, y + 31, std::to_string(all.size() - 2) + " more", SMALL, 2);
    }

    int monthStart() const { const Date t = dateOf(day); const int one = dayOf(t.year, t.month, 1); return one - weekday(one); }

    void monthBox() {
        const Date t = dateOf(day);
        fill(0, TOP, SIDE, FOOT - TOP, 0);
        const std::string name = std::string(MONTHS[t.month]) + " " + std::to_string(t.year);
        ui::text((SIDE - width(name, BOLD)) / 2, TOP + 1, name, BOLD);
        for (int k = 0; k < 6; k++) { fill(10 + k, TOP + 13 - k, 1, k * 2 + 1, 2); fill(SIDE - 11 - k, TOP + 13 - k, 1, k * 2 + 1, 2); }
        const int start = monthStart(), now = today();
        for (int i = 0; i < 7; i++) ui::text(7 + i * 26 + 13 - width(std::string_view(SHORT[i], 1), SMALL) / 2, TOP + 24, std::string_view(SHORT[i], 1), SMALL, 2);
        for (int i = 0; i < 42; i++) {
            const Date c = dateOf(start + i);
            if (c.month != t.month) continue;
            const std::string s = std::to_string(c.day);
            const int x = 7 + i % 7 * 26, y = TOP + 42 + i / 7 * 18;
            ui::text(x + 13 - width(s, SMALL) / 2, y - 1, s, SMALL);
            if (!d.on(start + i).empty()) fill(x + 9, y + 15, 8, 2, 3);
            if (start + i == now) frame(x + 1, y, 24, 18, 3);
            if (start + i == day) invert(x + 1, y, 24, 18);
        }
    }

    void list() {
        const auto all = d.on(day);
        constexpr int ROWS = (FOOT - TOP - 6) / 24;
        chosen = std::clamp(chosen, 0, std::max(0, int(all.size()) - 1));
        first = std::clamp(first, std::max(0, chosen - ROWS + 1), chosen);
        fill(SIDE + 1, TOP, W - SIDE - 1, FOOT - TOP, 0);
        if (all.empty()) {
            const char* a = "Nothing on this day", *b = "Start typing to add something, like \u201C10:30 Dentist\u201D";
            ui::text(SIDE + (W - SIDE - width(a, BOLD)) / 2, 88, a, BOLD);
            ui::text(SIDE + (W - SIDE - width(b)) / 2, 112, b, TEXT, 2);
            return;
        }
        for (int i = 0; i < ROWS && first + i < int(all.size()); i++) {
            const Entry& e = d.entries[size_t(all[size_t(first + i)])];
            const int y = TOP + 4 + i * 24, x = SIDE + 14;
            ui::text(x, y, e.from < 0 ? "All day" : when(e), TEXT, 2);
            std::string note = e.vague ? "repeats" : e.repeat == DAILY ? "daily" : e.repeat == WEEKLY ? "weekly" : e.repeat == MONTHLY ? "monthly" : e.repeat == YEARLY ? "yearly" : e.days > 1 ? "to " + std::to_string(dateOf(e.day + e.days - 1).day) + " " + std::string(MONTHS[dateOf(e.day + e.days - 1).month], 3) : "";
            int right = W - 14 - width(note, SMALL);
            ui::text(right, y + 2, note, SMALL, 2);
            if (e.alarm != Entry::NONE) {
                static const char* const BELL[] = {"....#....", "..#####..", ".#######.", ".#######.", ".#######.", ".#######.", "#########", ".........", "...###..."};
                right -= note.empty() ? 10 : 15;
                icon(right, y + 7, BELL, 9);
            }
            ui::text(x + 104, y, fitted(e.text, right - x - 114));
            if (first + i == chosen) invert(SIDE + 6, y, W - SIDE - 12, 24);
        }
    }
};
}

void DiaryFile::load() {
    diary = Diary();
    locked = false;
    std::vector<Fat::Entry> files;
    card.list(FOLDER, files);
    for (auto& f : files) if (f.name == NAME) {
        std::string s;
        if (f.size > Fat::BIGGEST || !card.read(FOLDER, NAME, s) || (!s.empty() && !diary.parse(s))) { diary = Diary(); locked = true; }
    }
}

bool DiaryFile::save() {
    if (locked) return false;
    const Now t = now();
    card.makeFolder(FOLDER, t.dos);                  // if there isn't one
    return card.write(FOLDER, NAME, diary.format(uint32_t(dayOf(t.year, t.month, t.day)) * 86400 + uint32_t(t.hour * 3600 + t.minute * 60)), t.dos);
}

std::string DiaryFile::coming() {
    const Now t = now();
    const int day = dayOf(t.year, t.month, t.day), minutes = t.hour * 60 + t.minute;
    for (int k = 0; k < 60; k++) for (int i : diary.on(day + k)) {
        const Entry& e = diary.entries[size_t(i)];
        if (k == 0 && e.from >= 0 && std::max(e.from, e.to) < minutes) continue;
        std::string s = k == 0 ? "Today" : k == 1 ? "Tomorrow" : k < 7 ? longDay(day + k) : std::to_string(dateOf(day + k).day) + " " + std::string(MONTHS[dateOf(day + k).month], 3);
        if (e.from >= 0) s += " " + showTime(e.from);
        return s + ": " + e.text;
    }
    return "";
}

int diary(DiaryFile& file) { return Screen(file).run(); }
