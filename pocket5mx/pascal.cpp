// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pascal.h"
#include "alarms.h"
#include "code.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "hardware.h"
#include "menus.h"
#include "screen.h"
#include "pascal/letters.h"
#include "pascal/runtime.h"
#include <algorithm>
#include <cstring>
#include <memory>

extern "C" void pascalOn(void (*f)(void*), void* what, void* stack);         // calls it with a stack of its own

namespace {
using namespace ui;
constexpr const char* FOLDER = "PASCAL";
constexpr int FOOT = 221;
const FileUse USE = {"Pascal", FOLDER, "New program", {{".pas", "Pascal"}, {".inc", "Part of one"}}, GO_PASCAL};
constexpr char MADE[8] = {'K', 'B', 'P', 'A', 'S', '0', '0', '1'};
constexpr const char* MADE_END = ".KPP";

const uint16_t WIDE[128] = {0xC7, 0xFC, 0xE9, 0xE2, 0xE4, 0xE0, 0xE5, 0xE7, 0xEA, 0xEB, 0xE8, 0xEF, 0xEE, 0xEC, 0xC4, 0xC5, 0xC9, 0xE6, 0xC6, 0xF4, 0xF6, 0xF2, 0xFB, 0xF9, 0xFF, 0xD6, 0xDC, 0xA2, 0xA3, 0xA5, 0x20A7, 0x192, 0xE1, 0xED, 0xF3, 0xFA, 0xF1, 0xD1, 0xAA, 0xBA, 0xBF, 0x2310, 0xAC, 0xBD, 0xBC, 0xA1, 0xAB, 0xBB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x3B1, 0xDF, 0x393, 0x3C0, 0x3A3, 0x3C3, 0xB5, 0x3C4, 0x3A6, 0x398, 0x3A9, 0x3B4, 0x221E, 0x3C6, 0x3B5, 0x2229, 0x2261, 0xB1, 0x2265, 0x2264, 0x2320, 0x2321, 0xF7, 0x2248, 0xB0, 0x2219, 0xB7, 0x221A, 0x207F, 0xB2, 0x25A0, 0xA0};
uint8_t narrow(uint32_t c) { if (c < 128) return uint8_t(c); for (int i = 0; i < 128; i++) if (WIDE[i] == c) return uint8_t(i + 128); return '?'; }
bool good(const std::string& s) { for (size_t i = 0; i < s.size();) if (next(s, i) == 0xFFFD) return false; return true; }
// Between how it is on the card, where a DOS program's letters are DOS's, and how it is here.
std::string widened(const std::string& s) {
    std::string o;
    const bool already = good(s);
    o.reserve(s.size() + 100);
    for (size_t i = 0; i < s.size(); i++) { const uint8_t c = uint8_t(s[i]); if (c == '\r' || c == 0x1A) { if (c == 0x1A) break; continue; } if (c < 128 || already) o += char(c); else o += utf8(WIDE[c - 128]); }
    return o;
}
std::string narrowed(const std::string& s, bool returns) {
    std::string o;
    o.reserve(s.size() + s.size() / 20);
    for (size_t i = 0; i < s.size();) { if (uint8_t(s[i]) < 128) { if (s[i] == '\n' && returns) o += '\r'; o += s[i++]; } else o += char(narrow(next(s, i))); }
    return o;
}
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
std::string both(const std::string& folder, const std::string& name) { return folder.empty() ? name : folder + "/" + name; }
void split(const std::string& path, std::string& folder, std::string& name) { const size_t c = path.rfind('/'); folder = c == path.npos ? "" : path.substr(0, c); name = c == path.npos ? path : path.substr(c + 1); }

// ------------------------------------------------ what a program sees of the Psion

class Outside : public pascal::Host {
public:
    explicit Outside(Fat& f) : card(f) {}
    int go = 0;
    bool stopped = false;
    // While it's being looked at a line at a time, what's looking covers its screen.
    bool (*pausing)(void*, const pascal::Place&) = nullptr; void* who = nullptr;
    bool covered = false;
    bool line(const pascal::Place& p) override { if (!pausing) return true; const bool on = pausing(who, p); if (!on) stopped = true; return on; }
    void uncover() { if (covered) { covered = false; all(); } }
    bool itsOwn() const { return own; }

    // PC colours, as how dark they are here. Nothing's as white as the paper, so that's what black is.
    static int shade(int c) { static const uint8_t S[16] = {0, 1, 2, 2, 2, 2, 2, 3, 2, 2, 3, 3, 3, 3, 3, 3}; return S[c & 15]; }
    void draw(bool cursor = false) {
        if (own || covered) return;
        if (canvas) { picture(); pictured = true; return; }
        if (pictured) { pictured = false; fill(0, 0, W, H, 0); screen.changed = (1u << 25) - 1; }
        if (y != screen.y || x != screen.x || cursor != shown) screen.changed |= (y < 25 ? 1u << y : 0) | 1u << screen.y;
        for (int j = 0; j < 25; j++) if (screen.changed >> j & 1) row(j);
        screen.changed = 0;
        x = screen.x; y = screen.y; shown = cursor;
        if (cursor) fill(x * 8, TOP + y * TALL + 7, 8, 2, 3);
    }
    void all() { fill(0, 0, W, H, 0); if (canvas) { canvas->from = 0; canvas->to = H; } screen.changed = (1u << 25) - 1; draw(); }

    int key() override {
        uint32_t flash = hw::ticks();
        int flashes = 0;
        bool on = true;
        for (;;) {
            if (leaving()) return -1;
            if (!keys.empty()) { const int c = uint8_t(keys[0]); keys.erase(0, 1); return c; }
            uncover();
            draw(on);
            static uint32_t due;
            due = flash + hw::TIMER * 9 / 20;
            if (flashes < 40) ui::watch = [] { return int32_t(hw::ticks() - due) >= 0; };         // (it stops after a while, for the battery)
            const Event e = ui::wait();
            ui::watch = nullptr;
            if (e.kind == Event::DATA) { flash = hw::ticks(); flashes++; on = flashes >= 40 || !on; continue; }
            if (e.kind == Event::TICK) continue;
            on = true;
            event(e);
        }
    }
    bool pressed() override {
        // One that's only going round and round until there's one can rest between.
        const uint32_t t = hw::ticks();
        if (keys.empty() && t - looked < hw::TIMER / 4000) { while (!hw::tick()) hw::rest(); beat(); }
        looked = hw::ticks();
        return !keys.empty();
    }
    void breathe() override { if (hw::tick()) beat(); }
    bool leaving() override { return stopped || go; }

    // Every 64th of a second, whatever it's doing.
    void beat() {
        ui::looked();
        ui::watch = [] { return true; };
        for (;;) { const Event e = ui::wait(); if (e.kind == Event::DATA) break; event(e); if (leaving()) break; }
        ui::watch = nullptr;
        beats++;
        if (!covered) coveredFor = 0; else if (++coveredFor > 20) uncover();
        if (!(beats & 63) && alarms::due()) alarms::attend();
        if ((screen.changed || (canvas && canvas->to > canvas->from)) && ++since >= 4) { since = 0; draw(); }
        ui::idle(false);
    }

    uint32_t thousandths() override { const uint32_t t = hw::ticks(); passed += t - last; last = t; return uint32_t(passed / (hw::TIMER / 1000)); }
    void pause(uint32_t ms) override {
        const uint32_t end = thousandths() + ms;
        if (ms > 100) uncover();
        draw();
        while (int32_t(end - thousandths()) > 0 && !leaving()) {
            if (int32_t(end - thousandths()) > 20) hw::rest();
            if (hw::tick()) beat();
        }
    }
    void sound(uint32_t hertz) override { hw::beep(hertz); }
    Time time() override { const Now n = now(); return {n.year, n.month + 1, n.day, n.weekday, n.hour, n.minute, n.second, 0}; }

    bool read(const std::string& n, std::string& t) override { std::string f, m; split(n, f, m); return card.read(f, m, t); }
    bool write(const std::string& n, const std::string& t) override { std::string f, m; split(n, f, m); return !m.empty() && t.size() <= Fat::BIGGEST && card.write(f, m, t, now().dos); }
    bool remove(const std::string& n) override { std::string f, m; split(n, f, m); return card.remove(f, m); }
    bool rename(const std::string& n, const std::string& to) override { std::string f, m, g, k; split(n, f, m); split(to, g, k); std::vector<Fat::Entry> l; if (card.list(g, l)) for (auto& e : l) if (lower(e.name) == lower(k)) return false; return card.move(f, m, g, k); }
    bool folder(const std::string& n, bool make) override { return make ? card.makeFolder(n, now().dos) : card.removeFolder(n); }
    bool list(const std::string& f, std::vector<Found>& l) override { std::vector<Fat::Entry> e; if (!card.list(f, e)) return false; l.clear(); for (auto& x : e) l.push_back({x.dos.empty() ? x.name : x.dos, x.size, x.when, x.folder}); return true; }
    uint32_t freeKB() override { return card.freeKB(); }

private:
    static constexpr int TALL = 9, TOP = 7;
    Fat& card;
    std::string keys;
    int x = 0, y = 0, beats = 0, since = 0, coveredFor = 0;
    bool shown = false, pictured = false;
    uint32_t last = hw::ticks(), looked = 0;
    uint64_t passed = 0;

    void row(int j) {
        uint8_t* o = hw::screen + (TOP + j * TALL) * hw::LINE;
        for (int i = 0; i < 80; i++, o += 2) {
            const uint8_t c = screen.letter[j][i], a = screen.colour[j][i];
            const int behind = shade(a >> 4 & 7);
            int ink = shade(a);
            if ((a & 15) != (a >> 4 & 7) && std::abs(ink - behind) < 2) ink = behind <= 1 ? behind + 2 : behind - 2;
            const uint16_t in = uint16_t(ink * 0x5555), back = uint16_t(behind * 0x5555);
            const uint8_t* g = pascal::LETTERS + c * 8;
            const bool joins = c >= 0xB0 && c <= 0xDF;            // lines and blocks, which meet
            uint8_t* p = o;
            for (int k = 0; k < TALL; k++, p += hw::LINE) {
                uint32_t v = k < 8 ? g[k] : joins ? g[7] : 0;
                // Each bit's two, with the left one lowest.
                v = (v * 0x0802u & 0x22110u) | (v * 0x8020u & 0x88440u); v = v * 0x10101u >> 16 & 255;
                v = (v | v << 4) & 0x0F0F; v = (v | v << 2) & 0x3333; v = (v | v << 1) & 0x5555; v *= 3;
                const uint16_t d = uint16_t((in & v) | (back & ~v));
                p[0] = uint8_t(d); p[1] = uint8_t(d >> 8);
            }
        }
    }

    // What Graph has drawn: two of its dots at a time.
    void picture() {
        static uint8_t two[256];
        if (!two[255]) for (int i = 0; i < 256; i++) { static const uint8_t S[16] = {0, 2, 2, 2, 2, 2, 2, 3, 1, 3, 3, 3, 3, 3, 3, 3}; two[i] = uint8_t(S[i & 15] | S[i >> 4] << 2); }
        for (int j = canvas->from; j < canvas->to; j++) { const uint8_t* f = canvas->dots + j * pascal::Canvas::LINE; uint8_t* o = hw::screen + j * hw::LINE; for (int i = 0; i < hw::LINE; i++, f += 2) o[i] = uint8_t(two[f[0]] | two[f[1]] << 4); }
        canvas->from = H; canvas->to = 0;
    }

    // ---- the Pocket unit

    bool waiting = false;
    bool own = false;                                // it draws on the screen itself
    std::vector<Event> events;
    static const Font& letters(int n) { const Font* const F[] = {&TEXT, &SMALL, &BOLD, &BIG, &HUGE_, &CLOCK}; return *F[n >= 0 && n < 6 ? n : 0]; }
    static std::string words(const uint8_t* s) { std::string o; for (int i = 1; i <= *s; i++) o += s[i] < 128 ? std::string(1, char(s[i])) : utf8(WIDE[s[i] - 128]); return o; }
    static void words(uint8_t* to, const std::string& s) { uint8_t n = 0; for (size_t i = 0; i < s.size() && n < 255;) { const uint32_t c = next(s, i); to[++n] = c == '\n' ? 13 : narrow(c); } *to = n; }
    static void tell(uint8_t* to, const Event& e) {
        struct { int16_t kind, x, y, none; int32_t key; char ch; bool shift, ctrl, no; } r = {};
        r.kind = int16_t(e.kind == Event::KEY ? 1 : e.kind == Event::PEN ? 2 : e.kind == Event::MOVE ? 3 : e.kind == Event::UP ? 4 : e.kind == Event::TICK ? 5 : 0);
        r.x = int16_t(e.x); r.y = int16_t(e.y); r.shift = e.shift; r.ctrl = e.ctrl;
        r.key = e.key == DO_MENU ? 0x110100 : e.key;
        r.ch = e.key > 0 && e.key < 0x110000 ? char(narrow(uint32_t(e.key))) : char(0);
        memcpy(to, &r, 15);
    }
    uint64_t pocket(uint32_t n, uint32_t* a) override {
        auto v = [&](int i) { return int(int16_t(a[i])); };
        auto p = [&](int i) { return reinterpret_cast<uint8_t*>(uintptr_t(a[i])); };
        if (!own) { own = true; fill(0, 0, W, H, 0); }
        if (hw::tick()) beat();
        switch (n) {
            case 300:
                keys.clear();
                waiting = true;
                while (events.empty() && !leaving()) { const Event e = ui::wait(); if (e.kind == Event::TICK) { events.push_back(e); break; } event(e); }
                waiting = false;
                if (leaving()) return 0;
                [[fallthrough]];
            case 301: {
                if (events.empty()) { const uint32_t t = hw::ticks(); if (t - looked < hw::TIMER / 4000) { while (!hw::tick()) hw::rest(); beat(); } looked = hw::ticks(); }
                Event e{Event::DATA};
                const bool some = !events.empty();
                if (some) { e = events[0]; events.erase(events.begin()); }
                tell(p(0), e);
                return some;
            }
            case 302: fill(v(4), v(3), v(2), v(1), v(0) & 3); return 0;
            case 303: frame(v(4), v(3), v(2), v(1), v(0) & 3); return 0;
            case 304: invert(v(3), v(2), v(1), v(0)); return 0;
            case 305: fill(v(2), v(1), 1, 1, v(0) & 3); return 0;
            case 306: ui::text(v(3), v(2), words(p(1)), letters(v(0))); return 0;
            case 307: return uint32_t(width(words(p(1)), letters(v(0))));
            case 308: {
                const Now t = now();
                const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
                fill(0, 0, W, 23, 0); ui::text(10, 0, fitted(words(p(0)), W - 100, BOLD), BOLD); ui::text(W - 14 - width(c), 0, c); invert(0, 0, W, 23);
                return 0;
            }
            case 309: fill(0, 220, W, 20, 0); fill(0, 220, W, 1, 2); ui::text(10, 221, fitted(words(p(0)), W - 20, SMALL), SMALL, 2); return 0;
            case 310: {
                Under u;
                const std::string t = words(p(3)), b = words(p(2)), y = words(p(1)), no = words(p(0));
                return uint32_t(ask(t, b, y.empty() ? "OK" : y.c_str(), no.empty() ? nullptr : no.c_str()) + 1);
            }
            case 311: {
                const std::string s = words(p(0));
                std::vector<std::string> l;
                for (size_t i = 0; i <= s.size();) { const size_t e = std::min(s.find('|', i), s.size()); l.push_back(s.substr(i, e - i)); i = e + 1; }
                if (l.size() > 14) l.resize(14);
                std::vector<Item> m;
                for (size_t i = 0; i < l.size(); i++) m.push_back({l[i].c_str(), int(i) + 1});
                const int k = menu(m.data(), int(m.size())).key;
                if (isGo(k)) { go = k; return 0; }
                return uint32_t(k);
            }
            case 312: { Under u; std::string s = words(p(0)); if (!askWords(words(p(2)).c_str(), words(p(1)).c_str(), s)) return 0; words(p(0), s); return 1; }
            case 313: ui::clip = words(p(0)); for (char& c : ui::clip) if (c == '\r') c = '\n'; return 0;
            case 314: words(p(0), ui::clip); return 0;
            case 315: return hw::charging();
        }
        return 0;
    }
    // Puts back what was there before something that covers it.
    struct Under { std::unique_ptr<uint8_t[]> was{new (std::nothrow) uint8_t[hw::LINE * hw::HEIGHT]}; Under() { if (was) memcpy(was.get(), hw::screen, hw::LINE * hw::HEIGHT); } ~Under() { if (was) memcpy(hw::screen, was.get(), hw::LINE * hw::HEIGHT); } };

    void event(const Event& e) {
        if (own && events.size() < 32 && !isGo(e.key) && e.kind != Event::DATA && e.kind != Event::TICK) {
            // Moving the pen comes many times over, and only the last of them matters.
            if (e.kind == Event::MOVE && !events.empty() && events.back().kind == Event::MOVE) events.back() = e; else if (e.kind != Event::KEY || e.key) events.push_back(e);
            if (e.kind == Event::KEY && e.key == DO_MENU) return;
        }
        if (e.kind != Event::KEY || !e.key) return;
        if (e.key == DO_MENU) {
            static uint8_t was[hw::LINE * hw::HEIGHT];
            memcpy(was, hw::screen, sizeof was);
            ui::watch = nullptr;
            const int k = ask("Stop the program?", "Ctrl+C does it straight away.", "Stop it", "Carry on", 1);
            memcpy(hw::screen, was, sizeof was);
            if (k == 0) stopped = true;
            return;
        }
        if (isGo(e.key)) { go = e.key; return; }
        if (e.key == DO_CLIP) { for (size_t i = 0; i < ui::clip.size() && keys.size() < 2000;) { const uint32_t c = next(ui::clip, i); keys += c == '\n' ? '\r' : char(narrow(c)); } return; }
        if (e.key >= DO_MENU && e.key < DO_END) return;
        if (keys.size() > 100) return;
        auto two = [&](int c) { keys += char(0); keys += char(c); };
        switch (e.key) {
            case ENTER: keys += '\r'; return;
            case BACK: keys += '\b'; return;
            case UP: two(72); return;
            case DOWN: two(80); return;
            case LEFT: two(e.ctrl ? 115 : 75); return;
            case RIGHT: two(e.ctrl ? 116 : 77); return;
            case ui::HOME: two(71); return;
            case END: two(79); return;
            case PAGEUP: two(73); return;
            case PAGEDOWN: two(81); return;
            case FORWARD: two(83); return;
        }
        if (e.key >= UP) return;
        if (e.ctrl) {
            const int k = e.key | 32;
            if (k == 'c' && !(own && waiting)) { stopped = true; return; }
            if (e.key >= '0' && e.key <= '9') { two(e.key == '0' ? 68 : 58 + e.key - '0'); return; }       // F1 to F10
            if (k >= 'a' && k <= 'z') { keys += char(k & 31); return; }
        }
        keys += char(narrow(uint32_t(e.key)));
    }
};
Outside* running = nullptr;

// ------------------------------------------------ making a program, and keeping it once it's made

struct Source { Fat* card; std::string folder; std::string open; const std::string* text; };          // open: the one that's being written, which is newer here than on the card

bool find(void* w, const std::string& name, std::string& text) {
    Source& s = *static_cast<Source*>(w);
    if (s.text && lower(name) == lower(s.open)) { text = narrowed(*s.text, false); return true; }
    std::string f, n;
    std::string p = name;
    std::replace(p.begin(), p.end(), '\\', '/');
    split(p, f, n);
    for (const std::string& in : {s.folder, std::string(FOLDER)}) if (s.card->read(both(in, f), n, text) && !text.empty()) { text = narrowed(widened(text), false); return true; }
    return false;
}
struct Making { const std::string *name, *text; pascal::Program* p; pascal::Mistake* m; Source* s; bool careful, fine; };
bool make(const std::string& name, const std::string& text, pascal::Program& p, pascal::Mistake& m, Source& s, bool careful = false) {
    Making k{&name, &text, &p, &m, &s, careful, false};
    constexpr size_t STACK = 160000;                 // brackets in brackets in brackets take some
    std::unique_ptr<uint8_t[]> stack(new (std::nothrow) uint8_t[STACK]);
    if (!stack) { m = {}; m.why = "There isn't enough memory just now"; return false; }
    pascalOn([](void* w) { Making& q = *static_cast<Making*>(w); q.fine = pascal::compile(*q.name, *q.text, *q.p, *q.m, find, q.s, q.careful); }, &k, stack.get() + STACK - 16 - (uintptr_t(stack.get()) & 15));
    return k.fine;
}

// One that's made, on the card: numbers, and then what each of them is a number of.
void put(std::string& o, uint32_t v) { for (int i = 0; i < 4; i++) o += char(v >> i * 8); }
std::string packed(const pascal::Program& p) {
    std::string o(MADE, sizeof MADE), names;
    put(o, pascal::version());
    for (auto& k : p.known) { names += k.first; names += '\0'; }
    for (auto& f : p.files) { names += f; names += '\0'; }
    for (uint32_t v : {uint32_t(p.code.size()), uint32_t(p.data.size()), p.below, p.entry, p.stack, uint32_t(p.moves.size()), uint32_t(p.known.size()), uint32_t(p.lines.size()), uint32_t(p.files.size()), uint32_t(names.size())}) put(o, v);
    o.append(reinterpret_cast<const char*>(p.code.data()), p.code.size() * 4);
    o += p.data;
    for (auto& v : p.moves) put(o, v.at << 1 | v.code);
    for (auto& k : p.known) put(o, uint32_t(k.second));
    for (auto& l : p.lines) { put(o, l.at); put(o, uint32_t(l.file) << 16 | l.line); }
    return o + names;
}
bool unpack(const std::string& s, pascal::Program& p) {
    if (s.size() < sizeof MADE + 44 || memcmp(s.data(), MADE, sizeof MADE)) return false;
    size_t at = sizeof MADE;
    auto get = [&] { uint32_t v = 0; if (at + 4 <= s.size()) memcpy(&v, s.data() + at, 4); at += 4; return v; };
    if (get() != pascal::version()) return false;
    uint32_t n[10];
    for (uint32_t& v : n) v = get();
    for (uint32_t v : n) if (v > 8u << 20) return false;
    if (at + n[0] * 4 + n[1] + n[5] * 4 + n[6] * 4 + n[7] * 8 + n[9] != s.size() || n[3] >= n[0] || n[1] < 200) return false;
    p = {};
    p.code.resize(n[0]); memcpy(p.code.data(), s.data() + at, n[0] * 4); at += n[0] * 4;
    p.data = s.substr(at, n[1]); at += n[1];
    p.below = n[2]; p.entry = n[3]; p.stack = n[4];
    for (uint32_t i = 0; i < n[5]; i++) { const uint32_t v = get(); if ((v >> 1) + 4 > n[1]) return false; p.moves.push_back({v >> 1, bool(v & 1)}); }
    std::vector<int32_t> where;
    for (uint32_t i = 0; i < n[6]; i++) where.push_back(int32_t(get()));
    for (uint32_t i = 0; i < n[7]; i++) { const uint32_t a = get(), b = get(); p.lines.push_back({a, uint16_t(b >> 16), uint16_t(b)}); }
    auto name = [&] { const size_t e = std::min(s.find('\0', at), s.size()); std::string x = s.substr(at, e - at); at = std::min(e + 1, s.size()); return x; };
    for (uint32_t i = 0; i < n[6]; i++) p.known.push_back({name(), where[i]});
    for (uint32_t i = 0; i < n[8]; i++) p.files.push_back(name());
    return true;
}

// Runs it, and says how it ended. The screen's left as it was, with a line under it.
pascal::Ending go(Fat& card, const pascal::Program& p, const std::string& name, const std::string& words, const std::string& folder, int& then, pascal::Console* last = nullptr, bool (*pausing)(void*, const pascal::Place&) = nullptr, void* who = nullptr) {
    std::vector<std::string> w{"C:\\" + name};
    for (size_t i = 0; i < words.size();) { while (i < words.size() && words[i] == ' ') i++; const size_t a = i; while (i < words.size() && words[i] != ' ') i++; if (i > a) w.push_back(words.substr(a, i - a)); }
    for (char& c : w[0]) if (c == '/') c = '\\';
    Outside o(card);
    running = &o;
    o.pausing = pausing; o.who = who;
    settle();
    o.all();
    // As much as there is, leaving some for files.
    uint32_t memory = 3 << 20;
    for (; memory > 128 << 10; memory -= 128 << 10) if (void* q = malloc(memory + (400 << 10))) { free(q); break; }
    hw::beats(true);
    pascal::Ending e = pascal::run(p, w, folder, o, memory);
    hw::beats(false);
    ui::watch = nullptr;
    hw::beep(0);
    then = o.go;
    if (!o.go) {
        o.uncover();
        o.draw();
        const std::string s = e.left ? "Stopped" : !e.why.empty() ? e.why + (e.line ? ", at line " + std::to_string(e.line) + (e.file.empty() || lower(e.file) == lower(name.substr(name.rfind('/') + 1)) ? "" : " of " + e.file) : "") : e.code ? "It's finished, and says " + std::to_string(e.code) : "It's finished";
        if (!e.left || !e.why.empty()) {
            const char* k = "Press any key";
            fill(0, FOOT, W, H - FOOT, 0); fill(0, FOOT, W, 1, 3);
            ui::text(10, FOOT + 1, fitted(s, W - 150, SMALL), SMALL); ui::text(W - 14 - width(k, SMALL), FOOT + 1, k, SMALL);
            invert(0, FOOT, W, H - FOOT);
            settle();
            for (;;) { const Event v = wait(); if (v.kind == Event::PEN) break; if (v.kind == Event::KEY && v.key) { if (isGo(v.key)) then = v.key; break; } }
        }
    }
    if (last) *last = o.screen;
    running = nullptr;
    settle();
    return e;
}

// ------------------------------------------------ writing one

enum Do { NEW = 1, OPEN_IT, SAVE, SAVE_AS, REVERT, LEAVE, UNDO, REDO, CUT, COPY, PASTE, ALL_OF_IT, FIND, FIND_NEXT, REPLACE, GO_LINE, RUN, RUN_WITH, SCREEN, CHECK, MAKE, STEP, OVER, MARK, NO_MARKS, BIGGER, SMALLER, CAPS, KEYS, ABOUT, UNITS };
const Choice FILE_[] = {{"New", NEW, "Ctrl+N"}, {"Open\u2026", OPEN_IT, "Ctrl+O"}, {"Save", SAVE, "Ctrl+S"}, {"Save as\u2026", SAVE_AS}, {"Go back to what's on the card", REVERT, "", true}, {"Home", LEAVE, "", true}};
const Choice EDIT[] = {{"Undo", UNDO, "Ctrl+Z"}, {"Do it again", REDO, "Ctrl+Y"}, {"Cut", CUT, "Ctrl+X", true}, {"Copy", COPY, "Ctrl+C"}, {"Paste", PASTE, "Ctrl+V"}, {"All of it", ALL_OF_IT, "Ctrl+A"}};
const Choice SEARCH[] = {{"Find\u2026", FIND, "Ctrl+F"}, {"Find the next", FIND_NEXT, "Ctrl+G"}, {"Replace\u2026", REPLACE, "Ctrl+H"}, {"Go to line\u2026", GO_LINE, "Ctrl+L", true}};
const Choice RUNS[] = {{"Run", RUN, "Ctrl+R"}, {"Run with some words\u2026", RUN_WITH}, {"What it last showed", SCREEN, "Ctrl+U", true}};
const Choice COMPILES[] = {{"Check for mistakes", CHECK, "Ctrl+K"}, {"Make a program file", MAKE, "Ctrl+M"}};
const Choice DEBUG[] = {{"Start, a line at a time", STEP, "Ctrl+T"}, {"Mark this line, to stop at", MARK, "Ctrl+B", true}, {"Take all the marks off", NO_MARKS}};
const Choice OPTIONS[] = {{"Bigger letters", BIGGER, "+"}, {"Smaller letters", SMALLER, "\u2013"}, {"Caps Lock", CAPS, "Fn+Tab", true}};
const Choice HELPS[] = {{"Keys", KEYS}, {"What's in the units", UNITS}, {"About this Pascal", ABOUT}};
#define N(x) int(sizeof x / sizeof *x)
const DropDown MENUS[] = {{"File", FILE_, N(FILE_)}, {"Edit", EDIT, N(EDIT)}, {"Search", SEARCH, N(SEARCH)}, {"Run", RUNS, N(RUNS)}, {"Compile", COMPILES, N(COMPILES)}, {"Debug", DEBUG, N(DEBUG)}, {"Options", OPTIONS, N(OPTIONS)}, {"Help", HELPS, N(HELPS)}};
const MenuBar BAR(MENUS, N(MENUS));

// What there is to look at to begin with.
const struct { const char *name, *text; } EXAMPLES[] = {{"Taps.pas", R"(program Taps;
{ An app for Pocket: it counts taps, and leaves a dot where each was.
  Everything in the Pocket unit is in here somewhere, or near enough. }
uses Pocket;
var
  E: Event;
  Count: Integer;
  Name, S: string;

procedure Paint;
begin
  FillBox(0, 0, ScreenWidth, ScreenHeight, Clear);
  TitleBar('Taps');
  Str(Count, S);
  DrawText(20, 30, Name + ' has tapped this many times', NormalText);
  FrameBox(20, 56, TextWide(S, HugeText) + 20, 44, Solid);
  DrawText(30, 60, S, HugeText);
  FootNote('Tap anywhere    Menu for more    Esc leaves')
end;

begin
  Name := 'Somebody'; Count := 0;
  Paint;
  repeat
    WaitEvent(E);  { the Psion sleeps until something happens }
    case E.Kind of
      PenDown: begin Inc(Count); Paint; FillBox(E.X - 3, E.Y - 3, 7, 7, Dark) end;
      PenMove: FillBox(E.X - 1, E.Y - 1, 3, 3, Solid);
      KeyEvent:
        if E.Key = KeyMenu then
          case Menu('Who is it?|Start again|About') of
            1: if AskWords('Taps', 'Your name', Name) then Paint else Paint;
            2: if Ask('Start again?', 'The count goes back to nothing.', 'Yes', 'No') = 1 then begin Count := 0; Paint end;
            3: Ask('Taps', 'Written in Pascal, on a Psion.', 'OK', '')
          end
    end
  until (E.Kind = KeyEvent) and (E.Key = KeyEsc)
end.
)"}, {"Curves.pas", R"(program Curves;
{ Lissajous figures, with the Graph unit. Any key draws another. }
uses Graph, Crt;
var
  Driver, Mode, A, B, I: Integer;
  T, CX, CY: Real;
begin
  Driver := Detect;
  InitGraph(Driver, Mode, '');
  if GraphResult <> grOk then Halt(1);
  Randomize;
  CX := GetMaxX / 2; CY := GetMaxY / 2;
  repeat
    ClearDevice;
    A := Random(5) + 1; B := Random(5) + 2;
    SetColor(DarkGray);
    Line(0, GetMaxY div 2, GetMaxX, GetMaxY div 2);
    Line(GetMaxX div 2, 0, GetMaxX div 2, GetMaxY);
    SetColor(White);
    MoveTo(Round(CX), Round(CY));
    for I := 1 to 360 do begin
      T := I * Pi / 180;
      LineTo(Round(CX + Sin(A * T) * CX * 0.9), Round(CY + Sin(B * T) * CY * 0.9))
    end;
    OutTextXY(4, 4, 'Esc leaves')
  until ReadKey = #27;
  CloseGraph
end.
)"}};
constexpr const char* FIRST = "program Untitled;\n\nbegin\n  WriteLn('Hello');\nend.\n";

class Desk {
public:
    explicit Desk(Fat& f) : card(f) { self = this; code.size = size; }
    ~Desk() { size = code.size; self = nullptr; }

    int run() {
        std::vector<Fat::Entry> l;
        if (!card.list(FOLDER, l) && card.makeFolder(FOLDER, now().dos)) for (auto& e : EXAMPLES) card.write(FOLDER, e.name, narrowed(e.text, true), now().dos);
        for (;;) {
            const Chosen c = chooseFile(card, USE, place, then, note);
            if (c == Chosen::LEAVE) return then;
            if (c == Chosen::FRESH) fresh(); else if (!load()) continue;
            leaving = [] { self->keep(); };
            write();
            leaving = nullptr;
            code.set("");
            if (then) return then;
        }
    }

private:
    static Desk* self;
    static int size;
    Fat& card;
    FilePlace place;
    CodeEditor code;
    std::string note, message, words, sought, instead, footed;
    bool returns = true, isNew = false, bad = false;                       // bad: the message is about something wrong
    int then = 0;
    std::unique_ptr<pascal::Console> last;

    void fresh() { isNew = true; returns = true; place = {FOLDER, ""}; code.set(FIRST); code.go(size_t(8)); code.at = 16; }
    bool load() {
        std::string s;
        if (!card.read(place.folder, place.name, s)) { note = "It can't be read, or it's too big."; return false; }
        if (s.size() > CodeEditor::MOST * 3 / 4) { note = "It's too long to change here."; return false; }
        returns = s.empty() || s.find("\r\n") != s.npos;
        isNew = false;
        code.set(widened(s));
        return true;
    }
    std::string title() const { return place.name.empty() ? "New program" : place.name; }

    // It's kept without being asked, so nothing's lost: what it was before can be got at with Undo.
    bool keep(bool insist = false) {
        if (!insist && !code.changed) return true;
        if (place.name.empty()) {
            if (!code.changed && !insist) return true;
            card.makeFolder(FOLDER, now().dos);
            // Named after what it calls itself.
            std::string s = "Untitled";
            size_t i = 0;
            const std::string& t = code.text;
            while (i < t.size() && uint8_t(t[i]) <= ' ') i++;
            for (const char* w : {"program", "unit"}) if (const size_t n = strlen(w); lower(t.substr(i, n)) == w) { size_t a = i + n; while (a < t.size() && t[a] == ' ') a++; size_t b = a; while (b < t.size() && (t[b] == '_' || (t[b] >= '0' && t[b] <= '9') || ((t[b] | 32) >= 'a' && (t[b] | 32) <= 'z'))) b++; if (b > a) s = t.substr(a, b - a); break; }
            place = {FOLDER, freshName(card, FOLDER, s, ".pas")};
        }
        if (!card.write(place.folder, place.name, narrowed(code.text, returns), now().dos)) { say("It couldn't be saved: the card may be full, or have come out", true); return false; }
        code.changed = false; isNew = false;
        return true;
    }

    // ---- the screen

    void head() { BAR.draw(title()); }
    void say(const std::string& s, bool wrong = false) { message = s; bad = wrong; }
    void foot() {
        std::string left = message, right = std::to_string(code.line() + 1) + ":" + std::to_string(code.column() + 1) + (code.changed ? "  *" : "   ");
        const std::string is = left + "\t" + right + (bad ? "!" : "");
        if (is == footed) return;
        footed = is;
        fill(0, FOOT, W, H - FOOT, 0); fill(0, FOOT, W, 1, 2);
        const int r = W - 90;
        if (left.empty()) ui::text(10, FOOT + 1, "Ctrl+R runs it    Menu for the rest    Esc when you've finished", SMALL, 2);
        else { ui::text(10, FOOT + 1, fitted(left, r - 20, SMALL), SMALL); if (bad) invert(0, FOOT + 1, r, H - FOOT - 1); }
        ui::text(W - 80, FOOT + 1, right, SMALL);
    }
    void draw() { fill(0, 0, W, H, 0); head(); code.place(MenuBar::TALL + 1, FOOT); footed = "\t"; code.draw(); foot(); }

    void write() {
        then = 0;
        message.clear(); bad = false;
        draw();
        for (;;) {
            const Event e = wait();
            if (e.kind == Event::TICK) continue;
            int does = 0;
            if (e.kind == Event::KEY) {
                if (!e.key) continue;
                if (!message.empty()) { message.clear(); bad = false; }
                if (e.key == ESC) { if (keep()) return; foot(); if (ask("It couldn't be saved", "Leave it anyway, and lose what's changed?", "Leave it", "Stay here", 1) == 0) return; draw(); continue; }
                if (e.key == DO_MENU) does = BAR.open(0);
                else if (e.key == DO_BIGGER) does = BIGGER; else if (e.key == DO_SMALLER) does = SMALLER;
                else if (e.key == DO_CLIP) { const Event c = clipMenu(); if (c.key) { if (isGo(c.key)) does = c.key; else code.key(c); } }
                else if (isGo(e.key)) does = e.key;
                else if (e.ctrl) does = shortcut(e.key | 32);
                if (!does && e.key < DO_MENU) code.key(e);
            } else if (e.kind == Event::PEN && e.y < MenuBar::TALL) { if (const int m = BAR.at(e.x, e.y); m >= 0) does = BAR.open(m); }
            else if (e.kind == Event::PEN || e.kind == Event::MOVE) { if (e.y < FOOT || e.kind == Event::MOVE) code.pen(e); }
            if (does && !act(does)) return;
            code.draw(); foot();
        }
    }
    static int shortcut(int k) {
        switch (k) { case 'n': return NEW; case 'o': return OPEN_IT; case 's': return SAVE; case 'f': return FIND; case 'g': return FIND_NEXT; case 'h': return REPLACE; case 'l': return GO_LINE; case 'r': return RUN; case 'u': return SCREEN; case 'k': return CHECK; case 'm': return MAKE; case 't': return STEP; case 'b': return MARK; }
        return 0;
    }
    void edits(int k) { code.key({Event::KEY, k, false, true}); }

    // False if it's time to go.
    bool act(int d) {
        if (isGo(d)) { if (d == GO_PASCAL) return true; if (!keep()) return true; then = d; return false; }
        switch (d) {
            case NEW: if (keep()) { fresh(); head(); code.again(); } break;
            case OPEN_IT: return !keep();
            case SAVE: if (keep(true)) { head(); say("Saved"); } break;
            case SAVE_AS: {
                FilePlace p = place;
                if (p.name.empty()) p.name = "Untitled.pas";
                card.makeFolder(FOLDER, now().dos);
                const FilePlace was = place;
                if (askName(card, USE, p)) { place = p; if (keep(true)) say("Saved"); else place = was; }
                draw();
                break;
            }
            case REVERT:
                if (place.name.empty()) { say("It hasn't been saved yet"); break; }
                if (ask("Go back to what's on the card?", "What's been changed since it was last saved goes.", "Go back", "Don't", 1) == 0) load();
                draw();
                break;
            case LEAVE: if (!keep()) return true; then = GO_HOME; return false;
            case UNDO: edits('z'); break;
            case REDO: edits('y'); break;
            case CUT: edits('x'); break;
            case COPY: edits('c'); break;
            case PASTE: edits('v'); break;
            case ALL_OF_IT: edits('a'); break;
            case FIND: { std::string s = code.chosen(); if (s.empty() || s.size() > 60 || s.find('\n') != s.npos) s = sought; if (askWords("Find", "What to look for", s) && !s.empty()) { sought = s; look(true); } draw(); break; }
            case FIND_NEXT: if (sought.empty()) return act(FIND); look(false); break;
            case REPLACE: replace(); draw(); break;
            case GO_LINE: { std::string s; if (askWords("Go to a line", "Which line", s) && atoi(s.c_str()) > 0) code.go(atoi(s.c_str()) - 1, 0); draw(); break; }
            case RUN_WITH: if (!askWords("Run with some words", "What ParamStr is to have", words)) { draw(); break; } [[fallthrough]];
            case RUN: return start();
            case STEP: return start(true);
            case MARK: code.mark(code.line()); if (code.marked(code.line())) say("It'll stop when it gets to this line"); break;
            case NO_MARKS: code.marks.clear(); break;
            case SCREEN: if (!last) { say("It hasn't been run yet"); break; } { Outside o(card); o.screen = *last; o.all(); settle(); for (;;) { const Event v = wait(); if (v.kind == Event::PEN || (v.kind == Event::KEY && v.key)) break; } } draw(); break;
            case CHECK: { auto p = made(); if (p) say("No mistakes: " + sizes(*p)); break; }
            case MAKE: {
                auto p = made();
                if (!p || !keep()) break;
                const std::string n = (place.name.empty() ? std::string("Untitled") : place.name.substr(0, place.name.rfind('.'))) + MADE_END;
                if (!card.write(place.folder, n, packed(*p), now().dos)) { say("It couldn't be saved: the card may be full, or have come out", true); break; }
                head();
                say(n + " is on the card. My programs can start it");
                break;
            }
            case BIGGER: if (code.size < 3) { code.size++; code.again(); } break;
            case SMALLER: if (code.size) { code.size--; code.again(); } break;
            case CAPS: caps = !caps; say(caps ? "Caps Lock is on" : "Caps Lock is off"); break;
            case KEYS: case UNITS: case ABOUT: help(d); draw(); break;
        }
        return true;
    }
    static std::string sizes(const pascal::Program& p) { auto kb = [](size_t n) { return n < 10240 ? std::to_string(n) + " bytes" : std::to_string(n / 1024) + " KB"; }; return std::to_string(p.lines.size() ? p.lines.back().line : 0) + " lines, " + kb(p.code.size() * 4) + " of code and " + kb(p.data.size() + p.below) + " of data"; }

    void look(bool here) { if (!code.find(sought, here)) say("\u201C" + sought + "\u201D isn't there"); }
    void replace() {
        std::string s = code.chosen();
        if (s.empty() || s.size() > 60 || s.find('\n') != s.npos) s = sought;
        if (!askWords("Replace", "What to look for", s) || s.empty()) return;
        sought = s;
        if (!askWords("Replace", "What to put instead", instead)) return;
        const int k = ask("Replace them all?", "Or only the next one.", "All of them", "The next one");
        if (k < 0) return;
        int n = 0;
        if (k == 1) { if (code.find(sought, true)) { code.put(instead); n = 1; } }
        else {
            // All in one go, so that it can be undone in one.
            const std::string low = lower(code.text), want = lower(sought);
            std::string o;
            size_t i = 0;
            for (size_t p; (p = low.find(want, i)) != low.npos; i = p + want.size(), n++) { o.append(code.text, i, p - i); o += instead; }
            if (n) { o.append(code.text, i); const size_t at = std::min(code.at, o.size()); code.from = 0; code.at = code.text.size(); code.put(o); code.go(at); }
        }
        say(n ? std::to_string(n) + (n == 1 ? " was replaced" : " were replaced") : "\u201C" + sought + "\u201D isn't there");
    }

    // ---- making it, and running it

    std::unique_ptr<pascal::Program> made(bool careful = false) {
        say("Compiling\u2026"); foot();
        auto p = std::make_unique<pascal::Program>();
        pascal::Mistake m;
        Source s{&card, place.folder, title(), &code.text};
        const std::string text = narrowed(code.text, false);
        const uint32_t t = hw::ticks();
        if (make(title(), text, *p, m, s, careful)) { say(""); (void)t; return p; }
        if (m.file.empty() || m.file == title()) {
            // Where it says is in bytes of what the compiler had, which has one for each letter.
            code.go(std::max(0, m.line - 1), 0);
            size_t at = code.at;
            for (int i = 1; i < m.column && at < code.text.size() && code.text[at] != '\n'; i++) next(code.text, at);
            code.go(at);
            say(m.why, true);
        } else {
            std::string f = m.file;
            draw();
            const int k = ask("There's a mistake in " + f, "Line " + std::to_string(m.line) + ": " + m.why, "Open it", "Not now", 0);
            if (k == 0 && keep()) {
                const FilePlace was = place;
                std::string got;
                for (const std::string& in : {place.folder, std::string(FOLDER)}) if (card.read(in, f, got)) { place = {in, f}; break; }
                if (load()) { code.go(m.line - 1, m.column - 1); say(m.why, true); } else { place = was; load(); }
            }
            draw();
        }
        return nullptr;
    }
    bool start(bool step = false) {
        const bool careful = step || !code.marks.empty();
        auto p = made(careful);
        if (!p) return true;
        if (code.changed) keep();
        if (!last) last = std::make_unique<pascal::Console>();
        int to = 0;
        made_ = p.get(); how = step ? INTO : GOING; wasLine = -1;
        const pascal::Ending e = ::go(card, *p, both(place.folder, title()), words, place.folder, to, last.get(), careful ? +[](void* w, const pascal::Place& at) { return static_cast<Desk*>(w)->pause(at); } : nullptr, this);
        p.reset(); made_ = nullptr; code.here = -1;
        if (to) { if (to == GO_PASCAL) to = 0; else if (keep()) { then = to; return false; } }
        if (!e.why.empty()) {
            if (e.line && (e.file.empty() || e.file == title())) code.go(e.line - 1, 0);
            say(e.why + (e.line ? ": line " + std::to_string(e.line) + (e.file.empty() || e.file == title() ? "" : " of " + e.file) : ""), true);
        } else if (e.left) say("Stopped"); else say("");
        draw();
        return true;
    }

    // ---- a line at a time

    enum How { GOING, INTO, PAST, OUT } how = GOING;
    const pascal::Program* made_ = nullptr;
    int wasLine = -1; uint32_t wasFrame = 0, wasAt = 0, fromFrame = 0;

    // It's got to a line. False if it's to stop altogether.
    bool pause(const pascal::Place& p) {
        if (how == GOING && code.marks.empty()) return true;
        const auto& l = made_->lines;
        auto i = std::upper_bound(l.begin(), l.end(), p.at, [](uint32_t a, const pascal::Program::Line& x) { return a < x.at; });
        if (i == l.begin()) return true;
        const int line = (--i)->line - 1;
        // There may be several things on a line, but going round again to the same one counts.
        const bool same = line == wasLine && p.frame == wasFrame && p.at > wasAt;
        wasLine = line; wasFrame = p.frame; wasAt = p.at;
        if (same) return true;
        if (!(how == INTO || (how == PAST && p.frame >= fromFrame) || (how == OUT && p.frame > fromFrame) || code.marked(line))) return true;
        Outside& o = *running;
        std::unique_ptr<uint8_t[]> under;
        if (o.itsOwn()) { under.reset(new (std::nothrow) uint8_t[hw::LINE * hw::HEIGHT]); if (under) memcpy(under.get(), hw::screen, hw::LINE * hw::HEIGHT); }
        o.covered = true;
        std::string where;
        const std::vector<pascal::Seen> seen = pascal::look(*made_, p, where);
        code.here = line; code.go(line, 0);
        constexpr int SPLIT = 128, EACH = 18;
        const int rows = (FOOT - SPLIT - 2) / EACH, n = int(seen.size());
        int top = 0;
        auto list = [&] {
            fill(0, SPLIT, W, FOOT - SPLIT, 0); fill(0, SPLIT, W, 1, 3);
            for (int k = 0; k < rows * 2 && top + k < n; k++) {
                const pascal::Seen& s = seen[size_t(top + k)];
                const int x = 8 + k / rows * (W / 2), y = SPLIT + 2 + k % rows * EACH, w = std::min(width(s.name, SMALL), 130);
                ui::text(x, y, fitted(s.name, 130, SMALL), SMALL, s.own ? 3 : 2);
                ui::text(x + std::max(w + 10, 90), y, fitted(s.value, W / 2 - std::max(w + 10, 90) - 14, SMALL), SMALL);
            }
            if (!n) ui::text(8, SPLIT + 2, "It has no variables", SMALL, 2);
            if (n > rows * 2) { const int t = FOOT - SPLIT - 4, h = std::max(10, t * rows * 2 / n); fill(W - 4, SPLIT + 2 + (t - h) * top / std::max(1, n - rows), 3, h, 2); }
        };
        auto show = [&] {
            fill(0, 0, W, H, 0);
            ui::text(10, 0, "Line " + std::to_string(line + 1) + ", in " + where, BOLD); ui::text(W - 14 - width(title()), 0, title()); invert(0, 0, W, MenuBar::TALL);
            code.place(MenuBar::TALL + 1, SPLIT); code.middle(); code.draw(); list();
            fill(0, FOOT, W, H - FOOT, 0); fill(0, FOOT, W, 1, 2);
            ui::text(10, FOOT + 1, "Space: next line    P: past it    O: out of here    R: run on    S: its screen    Esc: stop", SMALL, 2);
        };
        show();
        bool on = true;
        for (;;) {
            const Event e = ui::wait();
            if (e.kind != Event::KEY || !e.key) continue;
            const int k = e.key < 128 ? e.key | 32 : e.key;
            if (e.key == ' ' || (e.ctrl && k == 't')) { how = INTO; break; }
            if (e.key == ESC || e.key == DO_MENU) { on = false; break; }
            if (isGo(e.key)) { o.go = e.key; break; }
            if (k == 'p') { how = PAST; fromFrame = p.frame; break; }
            if (k == 'o') { how = OUT; fromFrame = p.frame; break; }
            if (k == 'r') { how = GOING; break; }
            if (k == 'b') { code.mark(line); code.draw(); continue; }
            if (k == 's') {
                if (under) memcpy(hw::screen, under.get(), hw::LINE * hw::HEIGHT); else { o.covered = false; o.all(); }
                for (;;) { const Event v = ui::wait(); if (v.kind == Event::PEN || (v.kind == Event::KEY && v.key)) break; }
                o.covered = true; show();
            }
            if (e.key == DOWN && top + rows * 2 < n) { top += rows; list(); }
            if (e.key == UP && top) { top = std::max(0, top - rows); list(); }
        }
        code.here = -1;
        if (o.itsOwn()) { o.covered = false; if (under) memcpy(hw::screen, under.get(), hw::LINE * hw::HEIGHT); }
        else if (how == GOING || !on) o.uncover();
        return on;
    }

    void help(int which) {
        static const char* const K[] = {"Ctrl+R\tRuns it, having made it into ARM code", "Ctrl+K\tOnly looks for mistakes", "Ctrl+C or Menu\tStops a program that's running", "Ctrl+U\tWhat was on its screen", "Ctrl+M\tMakes a file of it that runs by itself", "Ctrl+T, Ctrl+B\tA line at a time, with its variables; or marks a line to stop at", "Tab, Shift+Tab\tMoves what's chosen in and out", "Ctrl+1 to 0\tF1 to F10, in a program", "Ctrl+left, right\tA word at a time"};
        static const char* const U[] = {"System\tThe usual: files, strings, sets, New and Dispose, objects", "Crt\tClrScr GotoXY WhereX WhereY Window TextColor TextBackground", "\tReadKey KeyPressed Delay Sound NoSound ClrEol InsLine DelLine", "Dos\tGetDate GetTime FindFirst FindNext FSplit FExpand FSearch", "\tPackTime UnpackTime DiskFree DiskSize", "Graph\tOn 640 by 240. Its colours are greys here, and it needs no driver", "Pocket\tPocket's own letters, boxes, menus and pen, for programs like its own", "Your own\tuses Name; looks for Name.pas beside the program"};
        static const char* const A[] = {"It's the language of Turbo Pascal 5.5, objects and all, written afresh.", "Programs are made into ARM code, so they run at the Psion's full speed.", "Real is 8 bytes, not 6, so files of records from a PC may not match.", "Sums are done in 32 bits. Pointers are 4 bytes, and there's no 64 KB limit.", "Nothing that's only for a PC works: asm, inline, Mem, Port and Intr."};
        const char* const* l = which == KEYS ? K : which == UNITS ? U : A;
        const int n = which == KEYS ? N(K) : which == UNITS ? N(U) : N(A);
        const char* t = which == KEYS ? "Keys" : which == UNITS ? "What's in the units" : "About this Pascal";
        fill(0, 0, W, H, 0);
        ui::text(10, 0, t, BOLD); invert(0, 0, W, MenuBar::TALL);
        for (int i = 0; i < n; i++) {
            const char* tab = strchr(l[i], '\t');
            const int y = 26 + i * 21;
            if (tab) { ui::text(16, y, std::string_view(l[i], size_t(tab - l[i])), BOLD); ui::text(which == KEYS ? 160 : 100, y, tab + 1); } else ui::text(16, y, l[i]);
        }
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Press any key", SMALL, 2);
        for (;;) { const Event v = wait(); if (v.kind == Event::PEN || (v.kind == Event::KEY && v.key)) break; }
    }
};
Desk* Desk::self = nullptr;
int Desk::size = 1;
}

extern "C" void basicFlush();
extern "C" void pascalFlush() { basicFlush(); }
// While the program's own code is running, on every tick: true if it's to stop.
extern "C" int pascalBeat() { if (!running) return 0; hw::tick(); running->beat(); return running->leaving(); }

int pascalHere(Fat& card, const char* run) {
    if (!run) { Desk d(card); return d.run(); }
    std::string folder, name, s;
    split(run, folder, name);
    pascal::Program p;
    int then = 0;
    if (!card.read(folder, name, s)) { ask("It can't be read", "The card may have come out, or the file's too big.", "OK"); return 0; }
    if (lower(name).ends_with(".pas")) {
        pascal::Mistake m;
        Source from{&card, folder, "", nullptr};
        fill(0, 0, W, H, 0);
        ui::text((W - width("Compiling\u2026", BOLD)) / 2, 106, "Compiling\u2026", BOLD);
        if (!make(name, narrowed(widened(s), false), p, m, from)) { ask("There's a mistake in it", m.file + ", line " + std::to_string(m.line) + ": " + m.why, "OK"); return 0; }
    } else if (!unpack(s, p)) { ask("It can't be run", "It was made by another version of Pocket. Open it in Pascal and make it again.", "OK"); return 0; }
    s = std::string();
    go(card, p, run, "", folder, then);
    return then;
}
