// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Notes: a list on the left and the note on the right. They're ordinary text files (UTF-8) in the card's
// NOTES folder, named after their first line, and are saved by themselves.
#include "notes.h"
#include "fat.h"
#include "ui.h"
#include <algorithm>
#include <cstring>

namespace {
using namespace ui;
constexpr const char* FOLDER = "NOTES";
constexpr int LIST = 188, TOP = 24, FOOT = 220, ROW = 21;
constexpr int LEFT_EDGE = LIST + 14, RIGHT_EDGE = W - 16, MOST_LINES = 12, ROWS = (FOOT - TOP) / ROW;
constexpr uint32_t MOST = 64000;

struct Size { const Font& font; int line, up; };       // up: how far above its line a letter's box starts
const Size SIZES[4] = {{SMALL, 16, -1}, {TEXT, 20, -2}, {BIG, 26, -1}, {HUGE_, 32, -3}};
int LINE, SHOWN;                                     // these depend on which
const Font* FONT = &TEXT;
void useSize() { const Size& s = SIZES[std::min<int>(settings.size, 3)]; FONT = &s.font; LINE = s.line; SHOWN = (FOOT - TOP - 4) / LINE; }

struct Note { std::string name, title; uint32_t when; };

std::string titleOf(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && uint8_t(s[a]) <= ' ') a++;
    size_t b = a;
    while (b < s.size() && s[b] != '\n' && s[b] != '\r' && b < a + 80) b++;
    if (b == a + 80) while (b > a && (uint8_t(s[b - 1]) & 0xC0) == 0x80) b--;
    return b > a ? std::string(s.substr(a, b - a)) : "Empty note";
}

class Notes {
public:
    explicit Notes(Fat& f) : card(f) {}

    int run() {
        self = this;
        useSize();
        leaving = [] { self->save(); };
        load();
        choose(0);
        draw();
        for (;;) {
            const Event e = wait();
            if (e.kind == Event::TICK) { tick(); continue; }
            if (e.kind == Event::KEY) { if (key(e)) break; }
            else pen(e);
        }
        save();
        leaving = nullptr;
        return then;
    }

private:
    static Notes* self;
    int then = GO_HOME;
    Fat& card;
    std::vector<Note> list;
    int chosen = -1, listTop = 0;
    bool writing = false;                            // or in the list

    std::string text;
    std::vector<uint32_t> lines;                     // where each begins
    size_t at = 0, from = 0;                         // the cursor, and the selection's other end
    int goal = -1;                                   // where up and down are aiming for
    int top = 0;
    bool returns = true;                             // its lines end as DOS's do
    bool changed = false, locked = false;
    int since = 0;                                   // seconds since it changed
    struct Drawn { uint32_t check; int cursor; bool operator==(const Drawn&) const = default; } drawn[MOST_LINES];
    std::string foot, head;

    // ------------------------------------------------ the card

    void load() {
        list.clear();
        std::vector<Fat::Entry> files;
        card.list(FOLDER, files);
        for (auto& f : files) if (!f.folder && f.name.size() > 4 && f.name.substr(f.name.size() - 4) == ".TXT") {
            std::string s;
            card.read(FOLDER, f.name, s, 200);
            if (s.substr(0, 3) == "\xEF\xBB\xBF") s.erase(0, 3);
            list.push_back({f.name, titleOf(s), f.when});
        }
        std::stable_sort(list.begin(), list.end(), [](const Note& a, const Note& b) { return a.when > b.when; });
    }

    void choose(int n) {
        save();
        chosen = list.empty() ? -1 : std::clamp(n, 0, int(list.size()) - 1);
        text.clear();
        locked = false;
        returns = true;
        if (chosen >= 0 && !list[size_t(chosen)].name.empty()) {
            std::string raw;
            if (!card.read(FOLDER, list[size_t(chosen)].name, raw)) { locked = true; text = "This note can't be read."; }
            else if (raw.size() > MOST) { locked = true; text = "This note is too long to change here. DOS's EDIT may manage it."; }
            else {
                returns = raw.empty() || raw.find("\r\n") != std::string::npos;
                text.reserve(raw.size() + 256);
                for (size_t i = 0; i < raw.size(); i++) if (!(raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n')) text += raw[i];
            }
        }
        at = from = 0; top = 0; goal = -1; changed = false;
        wrapAll();
    }

    void save() {
        if (!changed || chosen < 0) return;
        Note& n = list[size_t(chosen)];
        const Now t = now();
        if (n.name.empty()) {
            if (text.find_first_not_of(" \n\t") == std::string::npos) return;     // nothing worth it yet
            card.makeFolder(FOLDER, t.dos);          // if there isn't one
            n.name = nameFor(titleOf(text));
        }
        std::string out;
        out.reserve(text.size() + lines.size());
        for (char c : text) { if (c == '\n' && returns) out += '\r'; out += c; }
        if (card.write(FOLDER, n.name, out, t.dos)) { changed = false; n.when = t.dos; status(); return; }
        // Say so once, and go on trying.
        if (!complained) { complained = true; failed = true; }
        since = -20;
        status();
    }
    bool complained = false, failed = false;

    std::string nameFor(const std::string& title) {
        std::string stem;
        for (char c : title) {
            if (c >= 'a' && c <= 'z') c = char(c - 32);
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) stem += c;
            if (stem.size() == 8) break;
        }
        if (stem.empty()) stem = "NOTE";
        std::vector<Fat::Entry> files;
        card.list(FOLDER, files);
        for (int n = 1;; n++) {
            const std::string tail = n > 1 ? std::to_string(n) : "";
            const std::string name = stem.substr(0, 8 - tail.size()) + tail + ".TXT";
            if (std::none_of(files.begin(), files.end(), [&](const Fat::Entry& f) { return f.name == name; })) return name;
        }
    }

    void fresh() {
        save();
        if (chosen >= 0 && list[size_t(chosen)].name.empty()) { writing = true; return; }     // it's empty already
        list.insert(list.begin(), {"", "New note", now().dos});
        choose(0);
        listTop = 0;
        writing = true;
    }

    void bin() {
        if (chosen < 0) return;
        Note n = list[size_t(chosen)];
        if (!n.name.empty() || !text.empty()) {
            const int a = ask("Delete this note?", fitted("\u201C" + n.title + "\u201D goes for good.", 420), "Delete", "Keep it");
            if (a != 0) { draw(); return; }
        }
        changed = false;
        if (!n.name.empty() && !card.remove(FOLDER, n.name)) { ask("It couldn't be deleted", "The card may be locked or out of its slot.", "OK"); draw(); return; }
        const int was = chosen;
        list.erase(list.begin() + was);
        chosen = -1;
        choose(was);
        writing = false;
        draw();
    }

    // ------------------------------------------------ where the lines fall

    // Where the line that starts at i ends; so where the next one starts.
    uint32_t wrap(uint32_t i) const {
        int x = 0;
        uint32_t space = 0;
        const std::string_view s = text;
        for (size_t p = i; p < s.size();) {
            const size_t here = p;
            const uint8_t a = uint8_t(s[p]);
            if (a == '\n') return uint32_t(p + 1);
            const uint32_t c = a < 0x80 ? (p++, a) : next(s, p);
            x += advance(c, x);
            if (c == ' ') { space = uint32_t(p); continue; }                       // they may hang over the edge
            if (x > RIGHT_EDGE - LEFT_EDGE) return space > i ? space : uint32_t(here > i ? here : p);
        }
        return uint32_t(s.size() + 1);
    }
    static int advance(uint32_t c, int x) { return c == '\t' ? LINE * 2 - x % (LINE * 2) : glyph(c < 32 ? 0xFFFD : c, *FONT).advance; }

    void wrapAll() {
        lines.assign(1, 0);
        for (uint32_t i = wrap(0); i <= text.size(); i = wrap(i)) lines.push_back(i);
        // (Text ending in a new line has an empty line after it.)
        if (!text.empty() && text.back() == '\n' && lines.back() != text.size()) lines.push_back(uint32_t(text.size()));
        for (auto& d : drawn) d = {1, -9};
    }

    // After what was at p has changed, up to end, and everything beyond has moved by delta.
    void rewrap(size_t p, size_t end, int delta) {
        const int l = std::max(0, lineOf(p) - 2);
        std::vector<uint32_t> made;
        uint32_t i = lines[size_t(l)];
        size_t old = size_t(l) + 1;
        for (;;) {
            i = wrap(i);
            if (i > text.size()) { old = lines.size(); break; }
            while (old < lines.size() && int64_t(lines[old]) + delta < int64_t(i)) old++;
            if (i >= end && old < lines.size() && int64_t(lines[old]) + delta == int64_t(i)) break;
            made.push_back(i);
        }
        if (delta) for (size_t k = old; k < lines.size(); k++) lines[k] = uint32_t(int64_t(lines[k]) + delta);
        lines.erase(lines.begin() + l + 1, lines.begin() + long(old));
        lines.insert(lines.begin() + l + 1, made.begin(), made.end());
    }

    int lineOf(size_t p) const { return int(std::upper_bound(lines.begin(), lines.end(), uint32_t(p)) - lines.begin()) - 1; }
    size_t endOf(int l) const {                      // of what can be seen
        if (size_t(l) + 1 >= lines.size()) return text.size();
        const size_t e = lines[size_t(l) + 1];
        return text[e - 1] == '\n' ? e - 1 : e;
    }
    size_t lastOn(int l) const {                     // where the cursor goes for the end of the line
        size_t e = endOf(l);
        if (size_t(l) + 1 < lines.size() && e == lines[size_t(l) + 1]) e = before(text, e);
        return e;
    }
    int xOf(int l, size_t p) const {
        int x = 0;
        for (size_t i = lines[size_t(l)]; i < p;) x += advance(next(text, i), x);
        return x;
    }
    size_t nearest(int l, int x) const {
        size_t i = lines[size_t(l)];
        const size_t e = lastOn(l);
        for (int have = 0; i < e;) { size_t j = i; const int w = advance(next(text, j), have); if (have + w / 2 >= x) break; have += w; i = j; }
        return i;
    }

    // ------------------------------------------------ changing it

    bool open() { return !locked && chosen >= 0; }

    void replace(size_t a, size_t b, std::string_view with) {
        if (!open()) return;
        if (text.size() - (b - a) + with.size() > MOST) { failedFull = true; status(); return; }
        text.replace(a, b - a, with);
        rewrap(a, a + with.size(), int(with.size()) - int(b - a));
        at = from = a + with.size();
        goal = -1;
        changed = true; since = 0;
        Note& n = list[size_t(chosen)];
        if (a < 90) { std::string t = n.name.empty() && text.empty() ? "New note" : titleOf(text); if (t != n.title) { n.title = t; row(chosen); header(); } }
    }
    bool failedFull = false;

    void put(uint32_t c) {
        char s[4]; int n = 0;
        if (c < 0x80) s[n++] = char(c);
        else if (c < 0x800) { s[n++] = char(0xC0 | c >> 6); s[n++] = char(0x80 | (c & 63)); }
        else { s[n++] = char(0xE0 | c >> 12); s[n++] = char(0x80 | (c >> 6 & 63)); s[n++] = char(0x80 | (c & 63)); }
        replace(std::min(at, from), std::max(at, from), {s, size_t(n)});
    }

    static bool letter(char c) { return uint8_t(c) >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '\''; }
    size_t wordLeft(size_t p) const { while (p && !letter(text[p - 1])) p--; while (p && letter(text[p - 1])) p--; return p; }
    size_t wordRight(size_t p) const { while (p < text.size() && letter(text[p])) p++; while (p < text.size() && !letter(text[p])) p++; return p; }

    void go(size_t p, bool keep) { at = p; if (!keep) from = p; }

    // True to leave Notes.
    bool key(const Event& e) {
        failedFull = false;
        if (e.key == DO_MENU) {
            static const Item I[] = {{"New note", 'n', true}, {"Delete this note", 'd', true}, {"Select it all", 'a', true}, {"Cut", 'x', true}, {"Copy", 'c', true}, {"Paste", 'v', true},
                                     {"Bigger text", DO_BIGGER}, {"Smaller text", DO_SMALLER}, {"Home", GO_HOME}};
            const Event m = menu(I, 9);
            if (m.key && !writing && m.ctrl && m.key != 'n' && m.key != 'd') { if (chosen < 0 || locked) return false; writing = true; draw(); }
            return m.key && key(m);
        }
        if (e.key == DO_CLIP) { if (chosen < 0 || locked) return false; if (!writing) { writing = true; draw(); } const Event m = clipMenu(); return m.key && key(m); }
        if (e.key == DO_BIGGER || e.key == DO_SMALLER) {
            const int n = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3);
            if (n == settings.size) return false;
            settings.size = uint8_t(n); settingsChanged = true;
            useSize();
            const size_t first = lines[size_t(top)];
            wrapAll();
            top = lineOf(first);
            draw();
            return false;
        }
        if (isGo(e.key) && e.key != GO_NOTES) { then = e.key; return true; }
        if (e.key == GO_NOTES) { fresh(); draw(); return false; }
        if (e.ctrl) {
            switch (e.key | 32) {
                case 'n': fresh(); draw(); return false;
                case 'd': bin(); return false;
                case 's': save(); return false;
                case 'q': return true;
            }
        }
        if (!writing) {
            switch (e.key) {
                case ESC: return true;
                case UP: if (chosen > 0) { choose(chosen - 1); draw(); } return false;
                case DOWN: if (chosen + 1 < int(list.size())) { choose(chosen + 1); draw(); } return false;
                case PAGEUP: choose(chosen - ROWS); draw(); return false;
                case PAGEDOWN: choose(chosen + ROWS); draw(); return false;
                case HOME: choose(0); draw(); return false;
                case END: choose(int(list.size()) - 1); draw(); return false;
                case BACK: case FORWARD: bin(); return false;
                case ENTER: case RIGHT: case TAB:
                    if (chosen < 0) fresh(); else if (!locked) { writing = true; if (e.key == ENTER) at = from = text.size(); }
                    draw();
                    return false;
            }
            if (e.key < ' ' || e.key >= UP) return false;
            if (chosen < 0) fresh();                 // typing in an empty list starts one
            else return false;
            draw();
        }
        const int l = lineOf(at);
        const size_t a = std::min(at, from), b = std::max(at, from);
        const bool vertical = e.key == UP || e.key == DOWN || e.key == PAGEUP || e.key == PAGEDOWN;
        if (vertical && goal < 0) goal = xOf(l, at);
        if (e.ctrl) switch (e.key | 32) {
            case 'a': from = 0; at = text.size(); goal = -1; show(); return false;
            case 'c': case 'x': if (a != b) { clip = text.substr(a, b - a); if ((e.key | 32) == 'x') replace(a, b, ""); } show(); return false;
            case 'v': if (!clip.empty()) replace(a, b, clip); show(); return false;
        }
        switch (e.key) {
            case ESC: writing = false; from = at; save(); draw(); return false;
            case UP: if (l) go(nearest(l - 1, goal), e.shift); else go(0, e.shift); break;
            case DOWN: if (l + 1 < int(lines.size())) go(nearest(l + 1, goal), e.shift); else go(text.size(), e.shift); break;
            case PAGEUP: go(nearest(std::max(0, l - SHOWN + 1), goal), e.shift); break;
            case PAGEDOWN: go(nearest(std::min(int(lines.size()) - 1, l + SHOWN - 1), goal), e.shift); break;
            case LEFT: go(a != b && !e.shift ? a : e.ctrl ? wordLeft(at) : before(text, at), e.shift); break;
            case RIGHT: { size_t p = at; if (p < text.size()) next(text, p); go(a != b && !e.shift ? b : e.ctrl ? wordRight(at) : p, e.shift); break; }
            case HOME: go(e.ctrl ? 0 : lines[size_t(l)], e.shift); break;
            case END: go(e.ctrl ? text.size() : lastOn(l), e.shift); break;
            case BACK: if (a != b) replace(a, b, ""); else if (at) replace(e.ctrl ? wordLeft(at) : before(text, at), at, ""); break;
            case FORWARD: if (a != b) replace(a, b, ""); else if (at < text.size()) { size_t p = at; next(text, p); replace(at, p, ""); } break;
            default: if (!e.ctrl && (e.key == ENTER || e.key == TAB || (e.key >= ' ' && e.key < UP))) put(uint32_t(e.key));
        }
        if (!vertical) goal = -1;
        show();
        return false;
    }

    void pen(const Event& e) {
        if (e.kind == Event::UP) return;
        if (e.x < LIST) {
            if (e.kind != Event::PEN || e.y < TOP) return;
            if (e.y >= FOOT) { fresh(); draw(); return; }
            const int n = listTop + (e.y - TOP) / ROW;
            if (n < int(list.size())) { writing = false; if (n != chosen) choose(n); draw(); }
            return;
        }
        if (!open() || (e.kind == Event::PEN && e.y >= FOOT)) return;
        const int l = std::clamp(top + (e.y < TOP + 2 ? -1 : (e.y - TOP - 2) / LINE), 0, int(lines.size()) - 1);
        go(e.y > TOP + 2 + (int(lines.size()) - top) * LINE ? text.size() : nearest(l, e.x - LEFT_EDGE), e.kind == Event::MOVE && writing);
        goal = -1;
        if (!writing) { writing = true; draw(); } else show();
    }

    void tick() {
        if (changed && ++since >= 3) save();
        header();
    }

    // ------------------------------------------------ drawing

    void draw() {
        head.clear(); foot.clear();
        fill(0, TOP - 1, W, H, 0);
        header();
        fill(LIST, TOP, 1, FOOT - TOP, 2);
        fill(0, FOOT, W, 1, 2);
        if (chosen >= 0) { if (chosen < listTop) listTop = chosen; if (chosen >= listTop + ROWS) listTop = chosen - ROWS + 1; }
        listTop = std::max(0, std::min(listTop, int(list.size()) - ROWS));
        for (int i = 0; i < ROWS; i++) row(listTop + i);
        for (auto& d : drawn) d = {1, -9};
        if (chosen < 0) {
            const char* s = "No notes yet", *t = "Start typing to write one";
            ui::text(LIST + (W - LIST - width(s, BOLD)) / 2, 92, s, BOLD);
            ui::text(LIST + (W - LIST - width(t)) / 2, 116, t, TEXT, 2);
            status();
        } else show();
    }

    void header() {
        const Now t = now();
        char clock[8] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10)};
        const std::string title = chosen >= 0 ? list[size_t(chosen)].title : "";
        const std::string h = title + '\n' + clock;
        if (h == head) return;
        head = h;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "Notes", BOLD);
        ui::text(LEFT_EDGE, 0, fitted(title, W - LEFT_EDGE - 80, BOLD), BOLD);
        ui::text(W - 14 - width(clock), 0, clock);
        invert(0, 0, W, TOP - 1);
    }

    void row(int n) {
        const int y = TOP + (n - listTop) * ROW;
        if (n < listTop || n >= listTop + ROWS) return;
        fill(0, y, LIST, ROW, 0);
        if (n >= int(list.size())) return;
        ui::text(10, y - 1, fitted(list[size_t(n)].title, LIST - 20));
        if (n == chosen) { if (writing) { fill(0, y + 2, 4, ROW - 4, 3); } else invert(0, y, LIST, ROW); }
    }

    void status() {
        std::string f;
        if (failedFull) f = "This note is as long as it can be";
        else if (failed && changed) f = "Can't save: the card may be full, locked or out of its slot";
        else if (chosen < 0) f = "Ctrl+N new    Esc home";
        else if (writing) f = "Esc list    Ctrl+N new    Ctrl+D delete";
        else f = "Enter write    Ctrl+N new    Ctrl+D delete    Esc home";
        std::string r = locked ? "Read only" : chosen < 0 ? "" : changed ? "Not saved yet" : list[size_t(chosen)].name.empty() ? "" : "Saved";
        const std::string both = f + '\n' + r;
        if (both == foot) return;
        foot = both;
        fill(0, FOOT + 1, W, H - FOOT - 1, 0);
        ui::text(10, FOOT + 1, "+ New note", SMALL);
        ui::text(LEFT_EDGE, FOOT + 1, f, SMALL, 2);
        ui::text(W - 14 - width(r, SMALL), FOOT + 1, r, SMALL, 2);
    }

    void show() {
        if (!changed) failed = complained = false;
        const int l = lineOf(at);
        if (l < top) top = l;
        if (l >= top + SHOWN) top = l - SHOWN + 1;
        top = std::clamp(top, 0, std::max(0, int(lines.size()) - SHOWN));
        const size_t a = std::min(at, from), b = std::max(at, from);
        for (int i = 0; i < SHOWN; i++) {
            const int n = top + i;
            Drawn d = {0, -1};
            size_t s = 0, e = 0;
            int x0 = -1, x1 = -1;
            if (n < int(lines.size())) {
                s = lines[size_t(n)]; e = endOf(n);
                d.check = 2166136261u;
                for (size_t k = s; k < e; k++) d.check = (d.check ^ uint8_t(text[k])) * 16777619u;
                if (writing && n == l) d.cursor = xOf(n, at);
                const size_t stop = size_t(n) + 1 < lines.size() ? lines[size_t(n) + 1] : text.size();
                if (writing && a < b && a < stop && b > s) {
                    x0 = a > s ? xOf(n, a) : 0;
                    x1 = b > e ? xOf(n, e) + 5 : xOf(n, b);
                    d.check ^= uint32_t(x0 * 1021 + x1 * 7 + 13) * 2654435761u;
                }
            }
            if (d == drawn[i]) continue;
            drawn[i] = d;
            const int y = TOP + 2 + i * LINE;
            fill(LIST + 1, y, W - LIST - 1, LINE, 0);
            for (size_t k = s, p = s; k <= e && s < e; k++) {       // a piece at a time, between tabs
                if (k < e && text[k] != '\t') continue;
                ui::text(LEFT_EDGE + xOf(n, p), y + SIZES[std::min<int>(settings.size, 3)].up, std::string_view(text).substr(p, k - p), *FONT);
                p = k + 1;
            }
            if (x1 > x0) invert(LEFT_EDGE + x0, y, x1 - x0, LINE);
            if (d.cursor >= 0) fill(LEFT_EDGE + d.cursor - 1, y + 1, 2, LINE - 2, 3);
        }
        // How far down it this is.
        const int tall = FOOT - TOP - 4;
        fill(W - 5, TOP, 4, FOOT - TOP, 0);
        if (int(lines.size()) > SHOWN) { const int n = int(lines.size()); const int h = std::max(12, tall * SHOWN / n); fill(W - 5, TOP + 2 + (tall - h) * top / (n - SHOWN), 3, h, 2); }
        status();
    }
};
Notes* Notes::self = nullptr;
}

int notes(Fat& card) { return Notes(card).run(); }
