// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "bbc.h"
#include "alarms.h"
#include "editor.h"
#include "fat.h"
#include "files.h"
#include "hardware.h"
#include "ui.h"
#include "vdu.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include "basic/calls.inc"

extern "C" {
struct Registers { uint32_t r[16], flags; };
extern Registers basicRegisters;
void basicRun();
void basicCall(); void basicTick(); void basicAbort(); void basicWild(); void basicStrange();
uint32_t* basicPages();
void basicFlush();
int basicStopped(int why);
extern char B_MODULEMAIN[], basic_escape[], basic_page[], basic_top[], basic_line[];
}

namespace {
using namespace ui;
constexpr const char* FOLDER = "BASIC";
constexpr const char* LAST = "_LAST";                // the program that was there when it was left
constexpr uint32_t WORLD = 0x8000, SECOND = hw::TIMER;
constexpr uint32_t V = 1u << 28, C = 1u << 29;
const FileUse USE = {"BBC BASIC", FOLDER, "New program", {{".bas", "BBC BASIC"}, {".txt", "Plain text"}}, GO_BASIC};

uint8_t& byte(uint32_t a) { return *reinterpret_cast<uint8_t*>(a); }
uint32_t get(uint32_t a) { uint32_t v; memcpy(&v, reinterpret_cast<const void*>(a), 4); return v; }
void set(uint32_t a, uint32_t v) { memcpy(reinterpret_cast<void*>(a), &v, 4); }
uint32_t name(const char* s) { return uint32_t(s); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
std::string trimmed(std::string s) { while (!s.empty() && uint8_t(s.back()) <= 32) s.pop_back(); size_t i = 0; while (i < s.size() && uint8_t(s[i]) <= 32) i++; return s.substr(i); }

// One of BASIC's own errors, or RISC OS's: thrown about as a value, as there are no exceptions here.
struct Wrong { uint32_t number = 0; const char* why = nullptr; };

class Machine {
public:
    std::string guest;                               // the program that it was started to run
    explicit Machine(Fat& f) : card(f) {}
    static Machine* self;

    int run() {
        if (!begin()) { ask("BASIC can't start", "There isn't enough memory just now. Switch off and on, and try again.", "OK"); return GO_HOME; }
        basicRun();
        end();
        return go;
    }

    int stopped(int why) {
        Registers& g = basicRegisters;
        if (why == 1) {
            tick();
            if (insisted) { insisted = false; noEscape(); raise(g.r[15], 17, "Escape"); }          // for machine code that isn't listening
            return leaving;
        }
        if (why == 0) {
            const uint32_t n = get(g.r[15] - 4) & 0xFFFFFF;
            const uint32_t from = g.r[15];
            g.flags &= ~V;
            wrong = {};
            call(n & ~0x20000u);
            if (leaving) return 1;
            if (wrong.why) {
                static struct { uint32_t number; char why[252]; } block;
                block.number = wrong.number;
                strncpy(block.why, wrong.why, sizeof block.why - 1);
                if (n & 0x20000 && g.r[15] == from) { g.r[0] = name(reinterpret_cast<const char*>(&block)); g.flags |= V; }
                else raise(from - 4, block.number, block.why);
            }
            return 0;
        }
        // It's done something that there's no way on from.
        static const char* const WHYS[] = {"No such address", "It went somewhere that isn't a program", "That isn't an instruction"};
        static const uint32_t NUMBERS[] = {0x80000002, 0x80000001, 0x80000000};
        const uint32_t at = g.r[15];
        raise(at, NUMBERS[why - 2], WHYS[why - 2]);
        return leaving;
    }

private:
    Fat& card;
    Vdu vdu;
    Wrong wrong;
    int go = GO_HOME, leaving = 0;
    uint8_t* block = nullptr;                        // BASIC's memory, wherever that really is
    uint32_t size = 0, slot = 0, keptVectors[8] = {}, keptPages[4] = {};
    alignas(1024) static uint32_t tables[4][256];

    // ------------------------------------------------ beginning and ending

    bool begin() {
        if (!vdu.mode(27)) return false;
        vdu.paper(paperWas);
        // As much as there is, leaving some for us: files, and a second screen.
        for (size = 3 << 20; size >= 256 << 10; size -= 128 << 10) {
            void* p = malloc(size + (700 << 10));
            if (!p) continue;
            free(p);
            block = static_cast<uint8_t*>(malloc(size + 4096));
            if (block) break;
        }
        if (!block) return false;
        const uint32_t real = (uint32_t(block) + 4095) & ~4095u;
        memset(reinterpret_cast<void*>(real), 0, size);
        slot = size;
        // It's to be at 8000, as programs expect, with nothing under that but the vectors.
        uint32_t* p = basicPages();
        memset(tables, 0, sizeof tables);
        tables[0][0] = 0xC0000000 | 0x550 | 0x2 | 0xC;         // which only the processor itself may use
        for (uint32_t i = 0; i < size >> 12; i++) { const uint32_t v = 8 + i; tables[v >> 8][v & 255] = (real + (i << 12)) | 0xFF0 | 0xE; }
        // It may look at the rest of memory, as its own instructions are there, but not change it; and the Psion's workings aren't its business.
        for (uint32_t i = 0; i < 4096; i++) p[i] = (p[i] & ~0xC00u) | (i >> 8 == 0xC ? 0x800 : 0x400);
        for (uint32_t i = 0; i < 4; i++) { keptPages[i] = p[i] | 0xC00; p[i] = uint32_t(tables[i]) | 0x11; }
        basicFlush();
        uint32_t* v = vectors();
        memcpy(keptVectors, v, sizeof keptVectors);
        v[1] = uint32_t(basicStrange); v[2] = uint32_t(basicCall); v[3] = uint32_t(basicWild); v[4] = uint32_t(basicAbort); v[6] = uint32_t(basicTick);
        basicFlush();
        self = this;
        vdu.bell = [] { self->ring(); };
        vdu.waitForShift = [] { return self->shiftWait(); };
        Registers& g = basicRegisters;
        memset(&g, 0, sizeof g);
        g.r[13] = WORLD + size;
        g.r[15] = uint32_t(B_MODULEMAIN);
        g.flags = 0x50;                              // user mode, and only the clock may interrupt
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        card.makeFolder(FOLDER, now().dos);
        std::string s;
        if (!guest.empty()) type("CHAIN \"" + guest + "\"\r");
        else if (card.ready() && card.read(FOLDER, LAST, s) && s.size() > 2) { type("LOAD \"" + std::string(LAST) + "\"\r"); starting = true; mute(true); }
        settle();
        return true;
    }
    static uint32_t* vectors() { return reinterpret_cast<uint32_t*>(0xC0000020u); }

    void end() {
        keepProgram();
        for (size_t i = 0; i < 8; i++) shut(int(i));
        hw::beep(0);
        memcpy(vectors(), keptVectors, sizeof keptVectors);
        uint32_t* p = basicPages();
        for (uint32_t i = 0; i < 4; i++) p[i] = keptPages[i];
        for (uint32_t i = 0; i < 4096; i++) p[i] |= 0xC00;
        basicFlush();
        free(block);
        self = nullptr;
        paperWas = vdu.light();
    }
    static bool paperWas;

    // Whether there's anything there that BASIC could look at.
    bool seen(uint32_t a) { if (good(a) || (a >= 0xC0000000 && a < 0xC0800000)) return true; fail(0x80000002, "No such address"); return false; }
    bool good(uint32_t a) const { return a >= WORLD && a < WORLD + size; }
    // The program, if it's in one piece: 0 for its length if not.
    uint32_t program(uint32_t& at) const {
        at = get(uint32_t(basic_page));
        if (!good(at)) return 0;
        for (uint32_t a = at; good(a + 4);) {
            if (byte(a) != 13) return 0;
            if (byte(a + 1) == 0xFF) return a + 2 - at;
            if (byte(a + 3) < 4) return 0;
            a += byte(a + 3);
        }
        return 0;
    }
    void keepProgram() {
        if (!card.ready()) return;
        uint32_t at;
        const uint32_t n = program(at);
        if (!n) return;
        const std::string s(reinterpret_cast<const char*>(at), n);
        std::string was;
        // One that was only run from the home screen doesn't take the place of the one that was being written.
        if (!guest.empty()) { const size_t cut = guest.rfind('/'); if (n <= 2 || lower(guest).ends_with(".txt") || (card.read(cut == guest.npos ? "" : guest.substr(0, cut), guest.substr(cut + 1), was) && was == s)) return; }
        if (n <= 2) { if (card.read(FOLDER, LAST, was)) card.remove(FOLDER, LAST); return; }
        if (card.read(FOLDER, LAST, was) && was == s) return;
        card.write(FOLDER, LAST, s, now().dos);
    }

    // ------------------------------------------------ errors and Escape

    uint32_t handlers[17][3] = {};
    bool escaped = false, escapeIsKey = false, insisted = false;

    void raise(uint32_t at, uint32_t number, const char* why) {
        Registers& g = basicRegisters;
        if (!handlers[6][0]) { leaving = 1; return; }
        const uint32_t b = handlers[6][2];
        set(b, at); set(b + 4, number);
        size_t n = std::min<size_t>(strlen(why), 251);
        memmove(reinterpret_cast<void*>(b + 8), why, n);
        byte(b + 8 + uint32_t(n)) = 0;
        g.r[0] = handlers[6][1];
        g.r[15] = handlers[6][0];
        g.flags = 0x50;
    }
    void fail(uint32_t n, const char* why) { wrong = {n, why}; }

    void escape() {
        if (escapeIsKey) { keys += char(27); return; }
        if (escaped) insisted = true;
        escaped = true;
        byte(uint32_t(basic_escape)) |= 0x80;
        execing.clear();
        since = 0;
        vdu.since = 0;
    }
    void noEscape() { escaped = insisted = false; byte(uint32_t(basic_escape)) &= 0x7F; }

    // ------------------------------------------------ time, twice or sixty-four times a second

    uint64_t passed = 0;                             // in the hardware's ticks
    uint32_t last = 0;
    int64_t clockAt = 0;                             // TIME, less what's passed: in hundredths
    void time() { const uint32_t t = hw::ticks(); passed += t - last; last = t; }
    int64_t hundredths() { time(); return int64_t(passed * 25 / (SECOND / 4)); }

    int beats = 0, since = 0;
    bool asked = false; int unasked = 0;             // whether it's been looking for keys

    // Between BASIC's own instructions, or while something here waits.
    void tick() {
        time();
        ui::poll();
        hw::tick();                                  // it's been seen, whatever that was
        events();
        beats++;
        music();
        if (asked) { asked = false; unasked = 0; } else unasked++;
        if (!(beats & 63) && alarms::due()) { alarms::attend(); last = hw::ticks(); }
        // How often the screen's done depends on how much of it there is to do.
        if (++since >= (vdu.changed() ? 5 : 16)) { since = 0; vdu.flashOff = false; draw(); }
        if (unasked < 64) { idle(true); last = hw::ticks(); } else idle(false);
    }
    void draw(bool all = false) { if (!muted) vdu.show(hw::screen, all); }

    // ------------------------------------------------ keys

    std::string keys, commands, execing;             // what's been pressed; what we'd like typed; and a file's words
    std::string softKeys[16];
    int cursorKeys = 0;                              // *FX 4
    int penX = 0, penY = 0; bool penDown = false;

    void type(const std::string& s) { commands += s; }

    // Everything that's been pressed since last time. Never waits.
    void events() {
        ui::watch = [] { return true; };
        for (;;) {
            const Event e = ui::wait();
            if (e.kind == Event::DATA) break;
            event(e);
            if (leaving) break;
        }
        ui::watch = nullptr;
    }

    void event(const Event& e) {
        if (e.kind == Event::PEN || e.kind == Event::MOVE) { penX = e.x; penY = e.y; penDown = true; return; }
        if (e.kind == Event::UP) { penDown = false; return; }
        if (e.kind != Event::KEY || !e.key) return;
        if (e.key == ESC) { escape(); return; }
        if (e.key == DO_MENU) { menuHere(); return; }
        if (e.key == DO_BIGGER || e.key == DO_SMALLER) { if (atPrompt) { type(e.key == DO_BIGGER ? "MODE 49\r" : "MODE 26\r"); } return; }
        if (e.key == DO_CLIP) { for (size_t i = 0; i < ui::clip.size() && keys.size() < 4000;) { const uint32_t c = next(ui::clip, i); if (c == '\n') keys += '\r'; else if (c >= 32 && c < 256) keys += char(c); } return; }
        if (e.key == GO_BASIC) return;
        if (isGo(e.key)) { go = e.key; leaving = 1; return; }
        if (e.key >= DO_MENU && e.key < DO_END) return;
        if (keys.size() > 200) return;
        switch (e.key) {
            case ENTER: keys += '\r'; return;
            case BACK: keys += char(127); return;
            case TAB: keys += '\t'; return;
            // As they are inside: 80 and up here for what's not a letter, after a nought.
            case LEFT: case RIGHT: case DOWN: case UP: moving(e.key == LEFT ? 0 : e.key == RIGHT ? 1 : e.key == DOWN ? 2 : 3, e); return;
            case ui::HOME: keys += char(0); keys += char(0x1E); return;
            case END: moving(-1, e); return;
            case PAGEUP: keys += char(0); keys += char(0x9F); return;
            case PAGEDOWN: keys += char(0); keys += char(0x9E); return;
            case FORWARD: keys += char(0); keys += char(0x7F); return;
        }
        if (e.key >= UP) return;
        if (e.ctrl) {
            if (e.key >= '0' && e.key <= '9') { soft(e.key - '0'); return; }
            if ((e.key | 32) >= 'a' && (e.key | 32) <= 'z') { keys += char(e.key & 31); return; }
        }
        const int c = e.key == 0x20AC ? 0x80 : e.key;
        if (c < 256) keys += char(c);
    }
    void moving(int which, const Event&) { keys += char(0); keys += char(which < 0 ? 0x87 : 0x88 + which); }
    void soft(int n) {
        if (!softKeys[n].empty()) { keys += softKeys[n]; return; }
        keys += char(0); keys += char(0x80 + n);
    }

    static constexpr int NOTHING = -1, SPECIAL = 0x100;

    // The next key: a letter, or SPECIAL and what it is. until: hundredths, or -1 for ever. NOTHING if there wasn't one.
    int key(int64_t until, bool line = false) {
        asked = true;
        bool shown = false;
        uint32_t flash = hw::ticks();
        int flashes = 0;
        for (;;) {
            if (leaving) return NOTHING;
            if (escaped) return 27;
            if (!commands.empty()) { const int c = uint8_t(commands[0]); commands.erase(0, 1); if (c == 1) { mute(false); continue; } return c; }
            if (muted && line) mute(false);
            if (!keys.empty()) {
                const int c = uint8_t(keys[0]);
                keys.erase(0, 1);
                if (c || keys.empty()) return c;
                const int s = uint8_t(keys[0]);
                keys.erase(0, 1);
                return SPECIAL | s;
            }
            if (!execing.empty()) { const int c = uint8_t(execing[0]); execing.erase(0, 1); if (c == 13 && !execing.empty() && execing[0] == '\n') execing.erase(0, 1); return c == '\n' ? '\r' : c; }
            if (until >= 0 && hundredths() >= until) return NOTHING;
            if (!shown || vdu.changed()) { draw(); shown = true; }
            // While there's a sound, or it won't be long, everything's looked at as it goes by. Otherwise the Psion can rest.
            if (until >= 0 || playing()) {
                while (!leaving && !hw::tick()) { hw::rest(); time(); }
                once();
                continue;
            }
            static uint32_t due;
            due = flash + SECOND * 9 / 20;
            // It stops flashing after a while, which saves some of the battery.
            if (flashes < 40) ui::watch = [] { return int32_t(hw::ticks() - due) >= 0; };
            const Event e = ui::wait();
            ui::watch = nullptr;
            time();
            if (e.kind == Event::DATA) { flash = hw::ticks(); flashes++; vdu.flashOff = flashes < 40 && !vdu.flashOff; draw(); continue; }
            if (e.kind == Event::TICK) continue;
            vdu.flashOff = false;
            event(e);
        }
    }
    // As tick() does, but the clock's already been seen.
    void once() { ui::watch = nullptr; time(); ui::looked(); events(); beats++; music(); if (++since >= 5) { since = 0; draw(); } idle(true); last = hw::ticks(); }

    // Whether a key's down, by the number that INKEY(-n) has for it.
    bool down(int n) {
        asked = true;
        if (n == 105) return down(103) || down(104);           // the / is on the comma's key here, but the next one's where a BBC has it
        const int code = keyOf(n);
        if (code < 0) return false;
        uint8_t k[8];
        hw::keys(k);
        return k[code >> 4] >> (code & 7) & 1;
    }
    // By the letter, from the Psion's own arrangement of them.
    static int keyOf(int n) {
        static const char32_t PLAIN[64] = {
            '6', '5', '4', '3', '2', '1', 0, 0,   ':', 127, '0', '9', '8', '7', 0, 0,
            'Y', 'T', 'R', 'E', 'W', 'Q', 27, 0,   13, 'L', 'P', 'O', 'I', 'U', 0, 0,
            'G', 'F', 'D', 'S', 'A', 9, 0, 0,   3, '.', 'M', 'K', 'J', 'H', 0, 0,
            'N', 'B', 'V', 'C', 'X', 'Z', 0, 0,   2, 1, ',', 4, ' ', 0, 0, 0};
        static const struct { uint8_t n; char c; } BBC[] = {{17, 'Q'}, {18, '3'}, {19, '4'}, {20, '5'}, {22, '8'}, {39, '9'}, {40, '0'}, {34, 'W'}, {35, 'E'}, {36, 'T'}, {37, '7'}, {38, 'I'}, {49, '1'}, {50, '2'},
            {51, 'D'}, {52, 'R'}, {53, '6'}, {54, 'U'}, {55, 'O'}, {56, 'P'}, {66, 'A'}, {67, 'X'}, {68, 'F'}, {69, 'Y'}, {70, 'J'}, {71, 'K'}, {82, 'S'}, {83, 'C'}, {84, 'G'}, {85, 'H'}, {86, 'N'}, {87, 'L'}, {98, 'Z'}, {99, ' '},
            {100, 'V'}, {101, 'B'}, {102, 'M'}, {103, ','}, {104, '.'}, {105, '.'}, {73, ':'}, {72, ':'}, {80, ':'}, {88, 'L'}, {74, 13}, {90, 127}, {113, 27}, {97, 9}, {26, 1}, {122, 2}, {42, 3}, {58, 4}};
        if (n == 1 || n == 4) return 0x76;
        if (n == 7) return 0x66;
        if (n == 2 || n == 5) return 0x46;
        if (n == 3 || n == 6) return 0x56;
        for (auto& b : BBC) if (b.n == n) for (int i = 0; i < 64; i++) if (PLAIN[i] == char32_t(uint8_t(b.c))) return (i >> 3) << 4 | (i & 7);
        return -1;
    }

    bool shiftWait() {
        if (muted) return true;
        draw();
        // Shift, as ever, or any key: Escape stops it.
        for (;;) {
            uint8_t k[8];
            hw::keys(k);
            if (k[7] & 0x40 || k[6] & 0x40 || escaped || leaving) return true;
            if (!keys.empty()) { keys.erase(0, 1); return true; }
            while (!hw::tick()) { hw::rest(); time(); }
            once();
        }
    }

    // ------------------------------------------------ a line of typing

    bool atPrompt = false;
    std::string history[16]; int remembered = 0;

    // True if Escape ended it.
    bool readLine(std::string& s, size_t most, int lowest, int highest) {
        s.clear();
        size_t at = 0;
        int back = 0;
        auto say = [&](const std::string& w) { for (char c : w) write(uint8_t(c)); };
        auto put = [&](const std::string& w) {       // instead of all of it
            vdu.moveCursor(-int(at));
            const size_t was = s.size();
            s = w; at = s.size();
            say(s);
            if (was > s.size()) { say(std::string(was - s.size(), ' ')); vdu.moveCursor(-int(was - s.size())); }
        };
        for (;;) {
            const int c = key(-1, true);
            if (leaving) return false;
            if (c == 27 && escaped) return true;
            if (c == 13) break;
            if (c == 127 || c == 8) {
                if (!at) continue;
                if (at == s.size() && !vdu.atGraphics()) { s.pop_back(); at--; write(127); continue; }
                if (vdu.atGraphics()) { s.pop_back(); at = s.size(); write(127); continue; }
                s.erase(--at, 1);
                vdu.moveCursor(-1);
                say(s.substr(at) + " ");
                vdu.moveCursor(-int(s.size() - at) - 1);
            } else if (c == 21) { while (at < s.size()) { vdu.moveCursor(1); at++; } while (!s.empty()) { s.pop_back(); at--; write(127); } }
            else if (c & SPECIAL && !vdu.atGraphics()) switch (c & 255) {
                case 0x88: if (at) { at--; vdu.moveCursor(-1); } break;
                case 0x89: if (at < s.size()) { at++; vdu.moveCursor(1); } break;
                case 0x1E: vdu.moveCursor(-int(at)); at = 0; break;
                case 0x87: vdu.moveCursor(int(s.size() - at)); at = s.size(); break;
                case 0x7F: if (at < s.size()) { s.erase(at, 1); say(s.substr(at) + " "); vdu.moveCursor(-int(s.size() - at) - 1); } break;
                case 0x8B: if (back < remembered) put(history[back++]); break;
                case 0x8A: if (back > 1) { back--; put(history[back - 1]); } else if (back) { back = 0; put(""); } break;
            } else if (!(c & SPECIAL) && c >= lowest && c <= highest && c >= 32) {
                if (s.size() >= most) { if (!muted) ring(); continue; }
                if (at == s.size()) { s += char(c); at++; write(uint8_t(c)); continue; }
                s.insert(at++, 1, char(c));
                say(s.substr(at - 1));
                vdu.moveCursor(-int(s.size() - at));
            }
        }
        if (at < s.size()) vdu.moveCursor(int(s.size() - at));
        write(10); write(13);
        if (atPrompt && !s.empty() && !muted && (!remembered || history[0] != s)) { for (int i = 15; i; i--) history[i] = history[i - 1]; history[0] = s; remembered = std::min(16, remembered + 1); }
        return false;
    }

    // ------------------------------------------------ what's printed

    bool muted = false, starting = false;            // while we're doing something of our own, such as loading the last program
    std::string unheard;
    int spool = 0;

    void write(uint8_t c) {
        if (muted) { if (unheard.size() < 2000) unheard += char(c); return; }
        if (spool) { File* f = file(spool); if (f) put(*f, c); }
        vdu.write(c);
    }
    void say(std::string_view s) { for (char c : s) write(uint8_t(c)); }
    void line(std::string_view s) { say(s); write(10); write(13); }

    void mute(bool on) {
        if (on == muted) return;
        muted = on;
        if (on) { unheard.clear(); return; }
        // Only what went wrong is worth seeing.
        std::string s;
        std::swap(s, unheard);
        if (starting) {
            starting = false;
            const std::string typed = ">LOAD \"" + std::string(LAST) + "\"\n\r";
            if (const size_t i = s.find(typed); i != s.npos) s.replace(i, typed.size(), "The program that you left is here: LIST shows it\n\r\n\r");
            say(s);
            return;
        }
        for (const char* w : {"Program renumbered\n\r", ">"}) for (size_t i; (i = s.find(w)) != s.npos;) s.erase(i, strlen(w));
        std::string kept;
        for (size_t i = 0; i < s.size();) {
            const size_t e = std::min(s.find('\r', i), s.size());
            const std::string l = s.substr(i, e - i);
            i = e + 1;
            const std::string t = trimmed(l);
            if (t.empty() || t.compare(0, 8, "TEXTSAVE") == 0 || t.compare(0, 8, "TEXTLOAD") == 0 || t.compare(0, 7, "*EDITOR") == 0 || t == "RENUMBER") continue;
            kept += t + "\n\r";
        }
        say(kept);
        write('>');
    }

    // ------------------------------------------------ the menu

    enum { RUN_IT = 0x130000, STOP_IT, EDIT_IT, OPEN_IT, SAVE_IT, NEW_IT, TURN, LOCK, BIG, SMALL_ };
    void menuHere() {
        std::vector<Item> I;
        const bool still = atPrompt && !muted;
        draw();
        if (still) { I = {{"Run it", RUN_IT}, {"Edit it", EDIT_IT}, {"Open a program\u2026", OPEN_IT}, {"Save it\u2026", SAVE_IT}, {"Start a new one", NEW_IT}}; } else I = {{"Stop (Escape)", STOP_IT}};
        I.push_back({"Copy the screen's words", 'c', true});
        I.push_back({vdu.light() ? "White on black" : "Black on white", TURN});
        if (still) I.push_back(vdu.columns() > 40 ? Item{"Bigger letters", BIG} : Item{"Smaller letters", SMALL_});
        I.push_back({caps ? "Caps Lock off (Fn Tab)" : "Caps Lock on (Fn Tab)", LOCK});
        I.push_back({"Home", GO_HOME});
        const Event e = menu(I.data(), int(I.size()));
        last = hw::ticks();
        switch (e.key) {
            case RUN_IT: type("RUN\r"); break;
            case STOP_IT: escape(); break;
            case EDIT_IT: type("EDIT\r"); break;
            case BIG: type("MODE 49\r"); break;
            case SMALL_: type("MODE 26\r"); break;
            case LOCK: caps = !caps; break;
            case TURN: vdu.paper(!vdu.light()); break;
            case NEW_IT: { uint32_t at; if (program(at) <= 2 || ask("Start a new program?", "The one that's here goes, unless it's been saved.", "New", "Keep it") == 0) type("NEW\r"); break; }
            case OPEN_IT: { FilePlace p; std::string note; int to = 0; if (chooseFile(card, USE, p, to, note) == Chosen::OPEN) { place = p; type("LOAD \"" + p.folder + "/" + p.name + "\"\r"); } else if (to && to != GO_BASIC && to != GO_HOME) { go = to; leaving = 1; } break; }
            case SAVE_IT: { FilePlace p = place; if (p.folder.empty()) p.folder = FOLDER; if (p.name == LAST) p.name.clear(); if (askName(card, USE, p)) { place = p; const std::string n = p.folder + "/" + p.name; type((lower(p.name).ends_with(".txt") ? "TEXTSAVE \"" : "SAVE \"") + n + "\"\r"); } break; }
            case 'c': copyScreen(); break;
            default: if (isGo(e.key) && e.key != GO_BASIC) { go = e.key; leaving = 1; }
        }
        settle();
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        draw(true);
        last = hw::ticks();
    }
    FilePlace place;
    void copyScreen() { ui::clip = vdu.words(); }

    // ------------------------------------------------ files

    struct File { bool open = false, writes = false, changed = false, bad = false; std::string folder, name, data; uint32_t at = 0; };
    File files[8];
    static constexpr int FIRST = 248;                // channels, much as a BBC has them
    std::string edited; bool haveEdited = false;     // the program's words, between BASIC and the editor

    File* file(int n) { return n >= FIRST && n < FIRST + 8 && files[n - FIRST].open ? &files[n - FIRST] : nullptr; }
    void put(File& f, uint8_t c) {
        if (f.at > f.data.size()) f.data.resize(f.at, 0);
        if (f.at < f.data.size()) f.data[f.at] = char(c); else f.data += char(c);
        f.at++; f.changed = true;
    }
    bool keep(File& f) { if (!f.open || !f.changed) return true; f.changed = false; return card.write(f.folder, f.name, f.data, now().dos); }
    bool shut(int i) {
        File& f = files[i];
        if (!f.open) return true;
        const bool fine = keep(f);
        if (spool == i + FIRST) spool = 0;
        f = File();
        return fine;
    }

    // Where a name leads: BASIC's own folder, unless it says another. RISC OS's ways of putting things are understood.
    static void where(std::string n, std::string& folder, std::string& nm) {
        n = trimmed(n);
        if (n.size() > 1 && n[0] == '"' && n.back() == '"') n = n.substr(1, n.size() - 2);
        if (const size_t d = n.rfind("::"); d != n.npos) n = n.substr(n.find('.', d) == n.npos ? n.size() : n.find('.', d) + 1);
        if (n.compare(0, 2, "$.") == 0 || n.compare(0, 2, "@.") == 0) n.erase(0, 2);
        if (n.size() > 3 && n[0] == ':' && n[2] == '.') n.erase(0, 3);
        for (char& c : n) if (c == '\\') c = '/';
        folder = FOLDER;
        const size_t s = n.rfind('/');
        if (s != n.npos) {
            folder = n.substr(0, s); n.erase(0, s + 1);
            while (!folder.empty() && folder[0] == '/') folder.erase(0, 1);
            if (const size_t t = folder.rfind('/'); t != folder.npos) folder.erase(0, t + 1);
        }
        for (char& c : n) if (uint8_t(c) < 32 || strchr(":*?\"<>|", c)) c = '_';
        nm = n;
    }
    // One that's there, whichever of its likely endings it has.
    bool find(const std::string& n, std::string& folder, std::string& nm, uint32_t& size_, bool& isFolder) {
        where(n, folder, nm);
        if (nm.empty() || !card.ready()) return false;
        std::vector<Fat::Entry> l;
        if (!card.list(folder, l)) return false;
        const std::string want = lower(nm);
        for (const char* end : {"", ".bas", ".bbc", ".txt"}) for (auto& e : l) if (lower(e.name) == want + end) { nm = e.name; size_ = e.size; isFolder = e.folder; return true; }
        // A folder at the top of the card.
        l.clear();
        if (folder == FOLDER && card.list("", l)) for (auto& e : l) if (e.folder && lower(e.name) == want) { nm = e.name; size_ = 0; isFolder = true; return true; }
        return false;
    }
    std::string text(uint32_t a, char other = 0) { std::string s; for (; seen(a) && byte(a) >= 32 && byte(a) != other && s.size() < 1000; a++) s += char(byte(a)); return s; }
    // Letters beyond ASCII are Latin 1 to BASIC, and UTF-8 on the card.
    static std::string wideName(const std::string& s) { std::string o; for (char c : s) o += uint8_t(c) < 128 ? std::string(1, c) : utf8(uint8_t(c)); return o; }
    static uint32_t kind(const std::string& nm, const std::string& d) { return d.size() > 1 && d[0] == 13 && (d.size() == 2 || uint8_t(d[1]) < 0xFF) && !lower(nm).ends_with(".txt") ? 0xFFB : 0xFFF; }

    void osFile() {
        Registers& g = basicRegisters;
        const std::string n = wideName(text(g.r[1]));
        std::string folder, nm, d;
        uint32_t sz = 0; bool isFolder = false;
        const int what = int(g.r[0]);
        const bool ours = n == "@E";
        const bool there = ours ? haveEdited : (what == 5 || what == 6 || what == 255 || what == 12 || what == 14 || what == 16 || what == 17 || what == 13 || what == 15 || what <= 4 || what == 18) && find(n, folder, nm, sz, isFolder);
        switch (what) {
            case 0: case 10: {
                const uint32_t type_ = what == 10 ? g.r[2] : g.r[2] >> 20 == 0xFFF ? g.r[2] >> 8 & 0xFFF : 0;
                if (g.r[5] < g.r[4]) return;
                d.assign(reinterpret_cast<const char*>(g.r[4]), g.r[5] - g.r[4]);
                if (ours) { edited = d; haveEdited = true; return; }
                if (!there) where(n, folder, nm);
                if (nm.empty()) { fail(0xCC, "Bad name"); return; }
                if (isFolder) { fail(0xC4, "There's a folder with that name"); return; }
                if (!there && type_ == 0xFFB && nm.find('.') == nm.npos) nm += ".BAS";
                if (!save(folder, nm, d)) return;
                g.r[0] = 1;
                return;
            }
            case 6:
                if (!there) { g.r[0] = 0; return; }
                if (isFolder) { fail(0xB4, "Folders have to be deleted somewhere else"); return; }
                card.remove(folder, nm);
                [[fallthrough]];
            case 5: case 13: case 15: case 17:
                g.r[0] = there ? isFolder ? 2 : 1 : 0;
                if (there && !isFolder) { if (ours) d = edited; else if (what != 6) card.read(folder, nm, d, Fat::BIGGEST); g.r[2] = 0xFFF00000 | kind(nm, d) << 8; g.r[3] = 0; g.r[4] = ours ? uint32_t(edited.size()) : sz; g.r[5] = 3; }
                return;
            case 255: case 12: case 14: case 16:
                if (!there || isFolder) { fail(0xD6, "File not found"); return; }
                if (ours) d = edited; else if (!card.read(folder, nm, d, Fat::BIGGEST)) { fail(0xC7, "The card can't be read"); return; }
                if (!good(g.r[2]) || !good(g.r[2] + uint32_t(d.size()))) { fail(0, "No room"); return; }
                memcpy(reinterpret_cast<void*>(g.r[2]), d.data(), d.size());
                g.r[0] = 1; g.r[2] = 0xFFF00000 | kind(nm, d) << 8; g.r[3] = 0; g.r[4] = uint32_t(d.size()); g.r[5] = 3;
                return;
            case 8: where(n, folder, nm); card.makeFolder(nm, now().dos); return;
            default: g.r[0] = there ? 1 : 0;
        }
    }
    bool save(const std::string& folder, const std::string& nm, const std::string& d) {
        if (!card.ready()) { fail(0xD5, "There's no card"); return false; }
        card.makeFolder(folder, now().dos);
        if (!card.write(folder, nm, d, now().dos)) { fail(0xC6, "The card's full, or won't have it"); return false; }
        return true;
    }

    void osFind() {
        Registers& g = basicRegisters;
        const uint32_t how = g.r[0];
        if (!(how & 0xC0)) {
            bool fine = true;
            if (!g.r[1]) { for (int i = 0; i < 8; i++) fine = shut(i) && fine; }
            else if (!file(int(g.r[1]))) { fail(0xDE, "Channel"); return; } else fine = shut(int(g.r[1]) - FIRST);
            if (!fine) fail(0xC6, "The card's full, or won't have it");
            return;
        }
        int i = 7;
        while (i >= 0 && files[i].open) i--;
        if (i < 0) { fail(0xC0, "Too many open files"); return; }
        std::string folder, nm; uint32_t sz = 0; bool isFolder = false;
        const std::string n = wideName(text(g.r[1]));
        const bool there = find(n, folder, nm, sz, isFolder);
        File f;
        if ((how & 0xC0) != 0x80) {
            if (!there || isFolder) { if (how & 8) fail(0xD6, "File not found"); g.r[0] = 0; return; }
            if (!card.read(folder, nm, f.data, Fat::BIGGEST)) { fail(0xC7, "The card can't be read"); return; }
            f.writes = (how & 0xC0) == 0xC0;
        } else {
            if (!there) where(n, folder, nm);
            if (nm.empty() || isFolder) { fail(0xCC, "Bad name"); return; }
            if (!save(folder, nm, "")) return;
            f.writes = true;
        }
        f.open = true; f.folder = folder; f.name = nm;
        files[i] = std::move(f);
        g.r[0] = uint32_t(FIRST + i);
    }

    void osArgs() {
        Registers& g = basicRegisters;
        const uint32_t w = g.r[0];
        if (!g.r[1]) { if (w == 255) for (File& f : files) keep(f); else if (w == 0) g.r[0] = 8; return; }
        File* f = file(int(g.r[1]));
        if (!f) { fail(0xDE, "Channel"); return; }
        switch (w) {
            case 0: g.r[2] = f->at; break;
            case 1: if (g.r[2] > f->data.size()) { if (!f->writes) { fail(0xDF, "End of file"); return; } if (g.r[2] > Fat::BIGGEST) { fail(0xC6, "That's too big"); return; } f->data.resize(g.r[2], 0); f->changed = true; } f->at = g.r[2]; break;
            case 2: g.r[2] = uint32_t(f->data.size()); break;
            case 3: if (g.r[2] > Fat::BIGGEST) { fail(0xC6, "That's too big"); return; } f->data.resize(g.r[2], 0); f->at = std::min(f->at, g.r[2]); f->changed = true; break;
            case 4: g.r[2] = uint32_t(f->data.size()); break;
            case 5: g.r[2] = f->at >= f->data.size(); break;
            case 255: keep(*f); break;
        }
    }

    void bget() {
        Registers& g = basicRegisters;
        File* f = file(int(g.r[1]));
        if (!f) { fail(0xDE, "Channel"); return; }
        if (f->at >= f->data.size()) { if (f->bad) { fail(0xDF, "End of file"); return; } f->bad = true; g.r[0] = 0xFE; g.flags |= C; return; }
        f->bad = false;
        g.r[0] = uint8_t(f->data[f->at++]); g.flags &= ~C;
    }
    void bput() {
        Registers& g = basicRegisters;
        File* f = file(int(g.r[1]));
        if (!f) { fail(0xDE, "Channel"); return; }
        if (!f->writes) { fail(0xC1, "It's only open for reading"); return; }
        if (f->data.size() >= Fat::BIGGEST) { fail(0xC6, "The file's too big"); return; }
        put(*f, uint8_t(g.r[0]));
    }
    void gbpb() {
        Registers& g = basicRegisters;
        const uint32_t w = g.r[0];
        if (w >= 1 && w <= 4) {
            File* f = file(int(g.r[1]));
            if (!f) { fail(0xDE, "Channel"); return; }
            if (w & 1) f->at = std::min(g.r[4], uint32_t(Fat::BIGGEST));
            uint32_t n = g.r[3];
            if (n && (!good(g.r[2]) || !good(g.r[2] + n - 1))) { fail(0x80000002, "No such address"); return; }
            if (w <= 2) {
                if (!f->writes) { fail(0xC1, "It's only open for reading"); return; }
                if (f->at + n > Fat::BIGGEST) { fail(0xC6, "The file's too big"); return; }
                if (f->data.size() < f->at + n) f->data.resize(f->at + n, 0);
                memcpy(&f->data[f->at], reinterpret_cast<const void*>(g.r[2]), n);
                f->changed = true;
            } else {
                n = f->at >= f->data.size() ? 0 : std::min(n, uint32_t(f->data.size()) - f->at);
                memcpy(reinterpret_cast<void*>(g.r[2]), f->data.data() + f->at, n);
            }
            f->at += n; g.r[2] += n; g.r[3] -= n; g.r[4] = f->at;
            if (g.r[3]) g.flags |= C; else g.flags &= ~C;
            return;
        }
        if (w == 9) {                                // names of what's in a folder
            std::string folder = wideName(text(g.r[1])), nm;
            if (folder.empty() || folder == "@" || folder == "$") folder = FOLDER; else { where(folder + "/x", folder, nm); }
            std::vector<Fat::Entry> l;
            if (!card.list(folder, l)) { fail(0xD6, "Folder not found"); return; }
            uint32_t i = g.r[4], n = 0, a = g.r[2];
            const uint32_t stop = a + g.r[5];
            for (; i < l.size() && n < g.r[3]; i++, n++) { const std::string& s = l[i].name; if (a + s.size() + 1 > stop) break; memcpy(reinterpret_cast<void*>(a), s.c_str(), s.size() + 1); a += uint32_t(s.size()) + 1; }
            g.r[3] = n; g.r[4] = i >= l.size() ? 0xFFFFFFFF : i;
            return;
        }
        fail(0x100 + w, "That isn't done here");
    }

    // ------------------------------------------------ star commands

    void command(std::string s) {
        size_t i = 0;
        while (i < s.size() && (s[i] == ' ' || s[i] == '*')) i++;
        s.erase(0, i);
        s = trimmed(s);
        if (s.empty() || s[0] == '|') return;
        size_t e = 0;
        while (e < s.size() && ((s[e] | 32) >= 'a' && (s[e] | 32) <= 'z')) e++;
        std::string w = lower(s.substr(0, e));
        const bool cut = e < s.size() && s[e] == '.';
        std::string rest = trimmed(s.substr(std::min(s.size(), e + cut)));
        if (w.empty() && s[0] == '.') { w = "cat"; rest = trimmed(s.substr(1)); }
        static const char* const ALL[] = {"cat", "dir", "delete", "rename", "copy", "type", "fx", "key", "help", "spool", "exec", "load", "save", "cdir", "time", "echo", "armbe", "editor", "quit", "tv", "motor", "opt", "rmensure", "basic", "remove", "ex", "info", "disc", "adfs",
            "disk", "tape", "card", "configure", "pointer", "wipe", "shadow", "screensave", "list", "dump", "run"};
        if (cut) for (const char* a : ALL) if (std::string_view(a).starts_with(w)) { w = a; break; }
        std::vector<std::string> a;
        for (size_t k = 0; k < rest.size();) { while (k < rest.size() && rest[k] == ' ') k++; if (k >= rest.size()) break; std::string x; if (rest[k] == '"') { k++; while (k < rest.size() && rest[k] != '"') x += rest[k++]; k++; } else while (k < rest.size() && rest[k] != ' ') x += rest[k++]; a.push_back(wideName(x)); }
        std::string folder, nm; uint32_t sz = 0; bool isFolder = false;
        auto have = [&](size_t n) { if (a.size() >= n) return true; fail(0xDC, "Something's missing after that"); return false; };
        auto there = [&](const std::string& n) { if (find(n, folder, nm, sz, isFolder) && !isFolder) return true; fail(0xD6, "File not found"); return false; };
        if (w == "cat" || w == "dir" || w == "ex" || w == "info") { catalogue(a.empty() ? "" : a[0]); return; }
        if (w == "delete" || w == "remove" || w == "wipe") { if (have(1) && (w != "remove" || find(a[0], folder, nm, sz, isFolder)) && there(a[0])) card.remove(folder, nm); return; }
        if (w == "rename" || w == "copy") {
            if (!have(2) || !there(a[0])) return;
            std::string d, f2, n2, f3, n3; uint32_t s2; bool dir;
            if (!card.read(folder, nm, d, Fat::BIGGEST)) { fail(0xC7, "The card can't be read"); return; }
            where(a[1], f2, n2);
            if (find(a[1], f3, n3, s2, dir) && lower(n3) == lower(n2)) { if (dir) n2 = nm, f2 = n3; else { fail(0xC4, "There's already one with that name"); return; } }
            if (n2.find('.') == n2.npos && nm.find('.') != nm.npos) n2 += nm.substr(nm.rfind('.'));
            if (save(f2, n2, d) && w == "rename") card.remove(folder, nm);
            return;
        }
        if (w == "type" || w == "list") { std::string d; if (!have(1) || !there(a[0])) return; card.read(folder, nm, d, Fat::BIGGEST); for (size_t k = 0; k < d.size() && !escaped && !leaving; k++) { const uint8_t c = uint8_t(d[k]); if (c == 13 || c == 10) { if (k + 1 < d.size() && d[k + 1] == (c == 13 ? 10 : 13)) k++; write(10); write(13); busy(); } else if (c >= 32 || c == 9) write(c == 9 ? 32 : c); } write(10); write(13); return; }
        if (w == "fx") { uint32_t v[3] = {}; int n = 0; const char* p = rest.c_str(); while (*p && n < 3) { char* q; v[n] = uint32_t(strtoul(p, &q, 10)); if (q == p) { p++; continue; } n++; p = q; } if (!n) { fail(0xFE, "Bad command"); return; } uint32_t x = v[1], y = v[2]; osByte(v[0], x, y); return; }
        if (w == "key") { char* q; const long n = strtol(rest.c_str(), &q, 10); if (q == rest.c_str() || n < 0 || n > 15) { fail(0xFB, "Bad key"); return; } softKeys[n] = special(trimmed(q)); return; }
        if (w == "spool") { if (spool) shut(spool - FIRST); spool = 0; if (a.empty()) return; Registers was = basicRegisters; static char kept[256]; strncpy(kept, a[0].c_str(), 255); basicRegisters.r[0] = 0x80; basicRegisters.r[1] = name(kept); osFind(); const uint32_t h = basicRegisters.r[0]; basicRegisters = was; if (!wrong.why) spool = int(h); return; }
        if (w == "exec") { execing.clear(); if (a.empty()) return; if (there(a[0])) card.read(folder, nm, execing, Fat::BIGGEST); return; }
        if (w == "load") { std::string d; if (!have(2) || !there(a[0])) return; card.read(folder, nm, d, Fat::BIGGEST); const uint32_t to = uint32_t(strtoul(a[1].c_str(), nullptr, 16)); if (!good(to) || !good(to + uint32_t(d.size()))) { fail(0x80000002, "No such address"); return; } memcpy(reinterpret_cast<void*>(to), d.data(), d.size()); return; }
        if (w == "save") { if (!have(3)) return; const uint32_t f = uint32_t(strtoul(a[1].c_str(), nullptr, 16)), t = a[2][0] == '+' ? f + uint32_t(strtoul(a[2].c_str() + 1, nullptr, 16)) : uint32_t(strtoul(a[2].c_str(), nullptr, 16)); if (!good(f) || t < f || !good(t - 1)) { fail(0x80000002, "No such address"); return; } where(a[0], folder, nm); save(folder, nm, std::string(reinterpret_cast<const char*>(f), t - f)); return; }
        if (w == "cdir") { if (have(1)) { where(a[0], folder, nm); card.makeFolder(nm, now().dos); } return; }
        if (w == "time") { line(date()); return; }
        if (w == "echo") { line(special(rest)); return; }
        if (w == "quit") { leaving = 1; return; }
        if (w == "armbe") { haveEdited = false; tries = 0; type("TEXTSAVEO 8,\"@E\"\r*EDITOR\r"); mute(true); return; }
        if (w == "editor") { edit(); return; }
        if (w == "help") { line(""); line("BBC BASIC on Kilobyte Pocket"); line("  CAT DELETE RENAME COPY TYPE SPOOL EXEC LOAD SAVE CDIR KEY FX TIME QUIT"); line("  HELP on its own is about BASIC's words"); return; }
        for (const char* n : {"tv", "motor", "opt", "rmensure", "basic", "disc", "adfs", "disk", "tape", "card", "configure", "pointer", "shadow"}) if (w == n) return;
        fail(0xFE, "Bad command");
    }
    void busy() { if (hw::tick()) { once(); } }      // between lines of something long

    std::string special(const std::string& s) {      // |M is Return, and so on
        std::string o; uint8_t top = 0;
        size_t i = 0, n = s.size();
        if (n > 1 && s[0] == '"' && s[n - 1] == '"') { i = 1; n--; }
        for (; i < n; i++) {
            uint8_t c = uint8_t(s[i]);
            if (c == '|' && i + 1 < n) { c = uint8_t(s[++i]); if (c == '!') { top = 128; continue; } if (c == '?') c = 127; else if (c != '|' && c != '"') c = c & 31; }
            o += char(c | top); top = 0;
        }
        return o;
    }

    void catalogue(const std::string& of) {
        std::string folder = FOLDER, nm;
        if (!of.empty()) where(of == "$" ? "/x" : of + "/x", folder, nm);
        std::vector<Fat::Entry> l;
        if (!card.list(folder, l)) { fail(0xD6, "Folder not found"); return; }
        std::sort(l.begin(), l.end(), [](const Fat::Entry& x, const Fat::Entry& y) { return lower(x.name) < lower(y.name); });
        line((folder.empty() ? "The card" : folder) + ", " + std::to_string(card.freeKB()) + " KB free");
        size_t w = 14;
        for (auto& e : l) w = std::max(w, e.name.size() + 2);
        w = std::min<size_t>(w, size_t(vdu.columns()));
        const int across = std::max(1, vdu.columns() / int(w));
        int k = 0;
        for (auto& e : l) {
            if (escaped || leaving) return;
            if (e.name == LAST) continue;
            std::string s;
            for (size_t i = 0; i < e.name.size();) { const uint32_t c = next(e.name, i); s += c < 256 ? char(c) : '?'; }
            if (e.folder) s += "/";
            s.resize(w - 1, ' ');
            say(s);
            if (++k % across == 0) line(""); else write(' ');
        }
        if (k % across) line("");
    }

    // ------------------------------------------------ the editor

    int tries = 0;
    void edit() {
        // With the lines' numbers, if something in it goes by them.
        if (!haveEdited) { unheard.clear(); if (!tries++) type("TEXTSAVEO 0,\"@E\"\r*EDITOR\r"); return; }
        std::string s;
        for (size_t i = 0; i < edited.size(); i++) { const uint8_t c = uint8_t(edited[i]); if (c == '\r') continue; s += c == '\n' || (c >= 32 && c < 127) ? std::string(1, char(c)) : utf8(c); }
        edited.clear(); haveEdited = false;
        if (s.size() > 100000) { mute(false); fail(0, "It's too long for the editor"); return; }
        Editor e;
        e.most = 120000;
        settle();
        fill(0, 0, W, H, 0);
        ui::text(10, 0, "The program", BOLD); invert(0, 0, W, 23);
        auto foot = [&] { fill(0, 220, W, 20, 0); fill(0, 220, W, 1, 2); ui::text(10, 221, "Done", SMALL); const char* f = "Ctrl+R runs it    Ctrl+Z puts it all back    Esc when you've finished"; ui::text(W - 14 - width(f, SMALL), 221, f, SMALL, 2); };
        foot();
        e.set(s);
        e.place(6, 26, W - 12, 192);
        e.draw(true);
        bool runs = false;
        for (;;) {
            const Event v = wait();
            if (v.kind == Event::KEY) {
                if (v.key == ESC) break;
                if (v.ctrl && (v.key | 32) == 'r') { runs = true; break; }
                if (v.ctrl && (v.key | 32) == 'z') { e.set(s); e.again(); e.draw(true); continue; }
                if (isGo(v.key) && v.key != GO_BASIC) { go = v.key; type("*QUIT\r"); break; }
                Event k = v;
                if (k.key == DO_MENU || k.key == DO_CLIP) k = clipMenu();
                if (k.key == TAB) { for (int i = 0; i < 2; i++) { Event sp{Event::KEY, ' '}; e.key(sp); } } else if (k.key) e.key(k);
                e.draw(true);
            } else if (v.kind == Event::PEN && v.y >= 218) { if (v.x < 80) break; }
            else if (v.kind == Event::PEN || v.kind == Event::MOVE) { e.pen(v); e.draw(true); }
        }
        std::string back;
        if (e.text != s) {
            for (size_t i = 0; i < e.text.size();) { const uint32_t c = next(e.text, i); back += c == '\n' ? '\n' : c == 0x20AC ? char(0x80) : c < 256 ? char(c) : '?'; }
            while (!back.empty() && back.back() == '\n') back.pop_back();
            std::string leave;
            std::swap(leave, commands);
            if (back.empty()) type("NEW\r"); else { edited = back + "\n"; haveEdited = true; type("TEXTLOAD \"@E\"\r"); if (!tries) type("RENUMBER\r"); }
            type(leave);
        }
        if (runs) type("\x01" "RUN\r");
        settle();
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        last = hw::ticks();
        const bool m = muted;
        muted = false; draw(true); muted = m;
    }

    // ------------------------------------------------ sound: there's one voice, and whichever channel spoke last has it

    struct Note { int amplitude, pitch, length; };
    struct Channel { Note waiting[4]; int n = 0; bool on = false; int amplitude = 0, pitch = 0, left = 0; int envelope = 0, stage = 0, steps = 0, wait = 0; };
    Channel channels[4];
    int8_t envelopes[17][14] = {};
    uint32_t sounding_ = 0;
    bool playing() const { for (auto& c : channels) if (c.on || c.n) return true; return bellLeft > 0; }
    int bellLeft = 0;
    void ring() { bellLeft = 8; }

    static uint32_t hertz(int pitch) {               // in quarter semitones: 53 is middle C, as a BBC had it
        static const uint16_t STEP[48] = {4186, 4247, 4309, 4371, 4435, 4499, 4565, 4631, 4699, 4767, 4836, 4906, 4978, 5050, 5124, 5198, 5274, 5351, 5429, 5508, 5588, 5669, 5751, 5835,
            5920, 6006, 6093, 6182, 6272, 6363, 6456, 6550, 6645, 6742, 6840, 6939, 7040, 7143, 7247, 7352, 7459, 7568, 7678, 7790, 7903, 8018, 8135, 8253};
        const int p = pitch - 53 + 48 * 4;
        const int o = p >= 0 ? p / 48 : -1, k = p >= 0 ? p % 48 : 0;
        return o < 0 ? 0 : uint32_t(STEP[k]) << std::min(o, 8) >> 8;
    }
    void sound(int channel, int amplitude, int pitch, int length) {
        Channel& c = channels[channel & 3];
        if (channel & 0x10) { c.n = 0; c.on = false; }
        const Note n{amplitude, pitch & 0xFFFF, length};
        if (c.n < 4) c.waiting[c.n++] = n;
    }
    void music() {
        uint32_t want = 0;
        for (int i = 0; i < 4; i++) {
            Channel& c = channels[i];
            if (c.on && c.left > 0 && --c.left == 0) c.on = false;
            if (!c.on && c.n) {
                const Note n = c.waiting[0];
                c.n--;
                memmove(c.waiting, c.waiting + 1, sizeof(Note) * size_t(c.n));
                c.on = true; c.pitch = n.pitch; c.amplitude = n.amplitude;
                c.left = n.length == 255 || n.length < 0 ? -1 : std::max(1, n.length * 64 / 20);
                c.envelope = n.amplitude > 0 && n.amplitude <= 16 ? n.amplitude : 0;
                c.stage = c.steps = 0; c.wait = 0;
            }
            if (c.on && c.envelope) {                // only how its pitch goes: there's no loudness here
                const int8_t* e = envelopes[c.envelope];
                const int each = std::max(1, (e[1] & 127) * 64 / 100);
                if (++c.wait >= each && c.stage < 3) {
                    c.wait = 0;
                    if (c.steps < uint8_t(e[5 + c.stage])) { c.pitch = (c.pitch + e[2 + c.stage]) & 255; c.steps++; }
                    while (c.stage < 3 && c.steps >= uint8_t(e[5 + c.stage])) { c.stage++; c.steps = 0; if (c.stage == 3 && !(e[1] & 128)) { c.stage = 0; if (!(uint8_t(e[5]) | uint8_t(e[6]) | uint8_t(e[7]))) { c.stage = 3; break; } } }
                }
            }
            if (c.on && c.amplitude) want = i ? c.pitch >= 0x100 ? wide(c.pitch) : hertz(c.pitch) : uint32_t(60 + (beats * 37 & 63) * 6);
        }
        if (bellLeft > 0) { bellLeft--; want = 1000; }
        if (want != sounding_) { sounding_ = want; hw::beep(want); }
    }
    // The Archimedes' own numbers: 4096 to an octave, and middle C at 4000.
    static uint32_t wide(int p) { const int q = (p - 0x4000) * 48 / 4096 + 53; return hertz(q); }

    // ------------------------------------------------ OS_Byte and OS_Word

    void osByte(uint32_t a, uint32_t& x, uint32_t& y) {
        static uint8_t bytes[256];
        switch (a & 255) {
            case 0: if (x == 0) fail(0xF7, "BBC BASIC on Kilobyte Pocket"); else x = 6; return;
            case 4: { const uint32_t was = uint32_t(cursorKeys); cursorKeys = int(x); x = was; return; }
            case 15: case 21: keys.clear(); return;
            case 19: {
                // The screen's done, and then it waits for the next tick.
                draw();
                while (!leaving && !hw::tick()) { hw::rest(); time(); }
                once();
                return;
            }
            case 106: { x = 1; return; }
            case 112: { const uint32_t was = bankDrawn; if (x) { bankDrawn = uint8_t(x); vdu.bank(int(x)); } else vdu.bank(1); x = was; return; }
            case 113: { const uint32_t was = bankShown; if (x) { bankShown = uint8_t(x); vdu.showBank(int(x)); } else vdu.showBank(1); draw(); x = was; return; }
            case 114: x = 0; return;
            case 117: x = (vdu.paged ? 4u : 0u) | (vdu.atGraphics() ? 32u : 0u); return;
            case 118: return;
            case 121: case 122: {
                asked = true;
                uint8_t k[8]; hw::keys(k);
                if (a == 121 && x & 128) { x = down(int((x & 127) ^ 0) + 1) ? 255 : 0; return; }
                for (int n = a == 122 ? 16 : int(x); n < 128; n++) { const int c = keyOf(n + 1); if (c >= 0 && n >= 16 && k[c >> 4] >> (c & 7) & 1) { x = uint32_t(n); return; } }
                x = 255; return;
            }
            case 124: noEscape(); return;
            case 125: escape(); return;
            case 126: x = escaped ? 255 : 0; if (escaped) { keys.clear(); commands.clear(); noEscape(); } return;
            case 127: { File* f = file(int(x)); if (!f) { fail(0xDE, "Channel"); return; } x = f->at >= f->data.size() ? 255 : 0; return; }
            case 128: {
                asked = true;
                const int n = int8_t(x);
                if (n == -1) { x = uint32_t(keys.size()); y = 0; } else if (n < -4 && n >= -8) { x = uint32_t(4 - channels[(-n - 5) & 3].n); y = 0; } else x = y = 0;
                return;
            }
            case 129: {
                if (y & 128) {
                    const int n = int(256 - (x & 255));
                    if (n == 256) { x = 0xA7; y = 0; return; }       // which sort of computer it is: a late RISC OS one
                    const bool d = down(n); x = d ? 255 : 0; y = d ? 255 : 0; return;
                }
                const int64_t until = hundredths() + int64_t((x & 255) | (y & 127) << 8);
                const int c = keyOnly(until);
                if (escaped) { x = 27; y = 27; return; }
                if (c == NOTHING) { x = 255; y = 255; return; }
                x = uint32_t(c); y = 0; return;
            }
            case 130: x = y = 0; return;
            case 131: x = 0; y = 0x8F; return;
            case 132: x = 0; y = 0x80; return;
            case 134: case 165: x = uint32_t(vdu.column()); y = uint32_t(vdu.row()); return;
            case 135: x = vdu.charAt(); y = uint32_t(vdu.modeNow()); return;
            case 138: if (x == 0) keys += char(y); return;
            case 145: if (keys.empty()) { basicRegisters.flags |= C; } else { y = uint8_t(keys[0]); keys.erase(0, 1); basicRegisters.flags &= ~C; } return;
            case 160: x = vdu.variable(int(x)); return;
            case 161: x = 0; y = 0; return;
            case 200: case 218: { const uint32_t was = bytes[a & 255]; bytes[a & 255] = uint8_t((was & y) ^ x); x = was; y = 0; return; }
            case 229: { const uint32_t was = escapeIsKey; escapeIsKey = ((was & y) ^ x) & 1; x = was; return; }
            case 202: x = 0; return;
            case 217: vdu.since = 0; return;
            default:
                if (a >= 166) { const uint32_t was = bytes[a & 255]; bytes[a & 255] = uint8_t((was & y) ^ x); x = was; y = 0; }
                return;
        }
    }
    uint8_t bankDrawn = 1, bankShown = 1;

    // As GET has it: what isn't a letter depends on *FX 4.
    int keyOnly(int64_t until) {
        for (;;) {
            const int c = key(until);
            if (c == NOTHING || !(c & SPECIAL)) return c;
            const int k = c & 255;
            if (k == 0x1E) return 30;
            if (k == 0x7F) return 127;
            if (k >= 0x87 && k <= 0x8B) { return cursorKeys == 2 ? k - 0x87 + 0x8B : k; }
            return k;
        }
    }

    std::string date() const {
        const Now n = now();
        char s[40];
        snprintf(s, sizeof s, "%.3s,%02d %.3s %d.%02d:%02d:%02d", DAYS[n.weekday], n.day, MONTHS[n.month], n.year, n.hour, n.minute, n.second);
        return s;
    }

    void osWord(uint32_t a, uint32_t b) {
        switch (a) {
            case 0: {
                std::string s;
                Registers& g = basicRegisters;
                const uint32_t to = byte(b) | uint32_t(byte(b + 1)) << 8;
                const bool e = readLine(s, byte(b + 2), byte(b + 3), byte(b + 4));
                memcpy(reinterpret_cast<void*>(to), s.data(), s.size()); byte(to + uint32_t(s.size())) = 13;
                g.r[2] = uint32_t(s.size()); if (e) g.flags |= C; else g.flags &= ~C;
                return;
            }
            case 1: { const int64_t t = hundredths() + clockAt; memcpy(reinterpret_cast<void*>(b), &t, 5); return; }
            case 2: { int64_t t = 0; memcpy(&t, reinterpret_cast<const void*>(b), 5); clockAt = t - hundredths(); return; }
            case 7: { int16_t v[4]; memcpy(v, reinterpret_cast<const void*>(b), 8); sound(v[0], v[1], v[2], v[3]); return; }
            case 8: { int8_t v[14]; memcpy(v, reinterpret_cast<const void*>(b), 14); if (v[0] > 0 && v[0] <= 16) memcpy(envelopes[int(v[0])], v, 14); return; }
            case 9: { int c, t; vdu.point(int16_t(byte(b) | byte(b + 1) << 8), int16_t(byte(b + 2) | byte(b + 3) << 8), c, t); byte(b + 4) = uint8_t(c); return; }
            case 11: { const uint32_t c = vdu.paletteOf(byte(b)); byte(b + 1) = 16; byte(b + 2) = uint8_t(c); byte(b + 3) = uint8_t(c >> 8); byte(b + 4) = uint8_t(c >> 16); return; }
            case 12: vdu.write(19); for (uint32_t i = 0; i < 5; i++) vdu.write(byte(b + i)); return;
            case 14: {
                const uint8_t how = byte(b);
                if (how == 0) { const std::string s = date(); memcpy(reinterpret_cast<void*>(b), s.data(), s.size()); byte(b + uint32_t(s.size())) = 13; return; }
                if (how == 3) { const uint64_t t = (uint64_t(hw::clock()) + 3155673600u) * 100; memcpy(reinterpret_cast<void*>(b), &t, 5); return; }          // hundredths since 1900
                const Now n = now();
                auto bcd = [](int v) { return uint8_t(v / 10 << 4 | v % 10); };
                const uint8_t v[7] = {bcd(n.year % 100), bcd(n.month + 1), bcd(n.day), uint8_t((n.weekday + 6) % 7 + 1), bcd(n.hour), bcd(n.minute), bcd(n.second)};
                memcpy(reinterpret_cast<void*>(b), v, 7);
                return;
            }
            case 21: if (byte(b) == 4) { mouse(); set(b + 1, basicRegisters.r[0] & 0xFFFF); } return;
            default: return;
        }
    }
    void mouse() {
        Registers& g = basicRegisters;
        asked = true;
        const int high = int(vdu.variable(12) + 1) << vdu.variable(5), top = 239;
        g.r[0] = uint32_t(penX * 2 - int(vdu.variable(136))); g.r[1] = uint32_t((top - penY) * high / 240 - int(vdu.variable(137))); g.r[2] = penDown ? 4 : 0;
        g.r[3] = uint32_t(hundredths());
    }

    // ------------------------------------------------ everything it can ask for

    void call(uint32_t n) {
        Registers& g = basicRegisters;
        uint32_t* r = g.r;
        if (n >= 0x100 && n < 0x200) { write(uint8_t(n)); return; }
        switch (n) {
            case 0x00: write(uint8_t(r[0])); return;
            case 0x01: { uint32_t a = r[15]; while (seen(a) && byte(a)) write(byte(a++)); r[15] = (a + 4) & ~3u; return; }
            case 0x02: { uint32_t a = r[0]; while (seen(a) && byte(a)) write(byte(a++)); r[0] = a + 1; return; }
            case 0x03: write(10); write(13); return;
            case 0x04: { const int c = keyOnly(-1); if (escaped && !escapeIsKey) { r[0] = 27; g.flags |= C; } else { r[0] = uint32_t(c); g.flags &= ~C; } return; }
            case 0x05: { std::string s; for (uint32_t a = r[0]; seen(a) && byte(a) != 13 && byte(a) != 10 && byte(a) && s.size() < 1000; a++) s += char(byte(a)); if (!wrong.why) command(s); return; }
            case 0x06: osByte(r[0], r[1], r[2]); return;
            case 0x07: osWord(r[0], r[1]); return;
            case 0x08: osFile(); return;
            case 0x09: osArgs(); return;
            case 0x0A: bget(); return;
            case 0x0B: bput(); return;
            case 0x0C: gbpb(); return;
            case 0x0D: osFind(); return;
            case 0x0E: {
                std::string s;
                atPrompt = (r[0] & 0x7FFFFFFF) == uint32_t(basic_line) && r[1] == 238;
                vdu.since = 0;
                const uint32_t to = r[0] & 0x3FFFFFFF;
                const bool e = readLine(s, r[1], int(r[2] & 255), int(r[3] & 255));
                atPrompt = false;
                if (leaving) return;
                memcpy(reinterpret_cast<void*>(to), s.data(), s.size()); byte(to + uint32_t(s.size())) = 13;
                r[1] = uint32_t(s.size());
                if (e) g.flags |= C; else g.flags &= ~C;
                return;
            }
            case 0x10: { static const char LINE[] = "BASIC"; static uint8_t when[5]; r[0] = name(LINE); r[1] = WORLD + slot; r[2] = uint32_t(when); return; }
            case 0x11: leaving = 1; return;
            case 0x16: case 0x13: case 0x14: return;
            case 0x1C: mouse(); return;
            case 0x21: readUnsigned(); return;
            case 0x23: r[2] = 0; if (int(r[3]) >= 0) r[3] = 0; fail(0x124, "That isn't there"); return;
            case 0x2B: { if (!seen(r[0])) return; static char why[252]; strncpy(why, reinterpret_cast<const char*>(r[0] + 4), 251); fail(get(r[0]), why); return; }
            case 0x2C: if (escaped) g.flags |= C; else g.flags &= ~C; return;
            case 0x30: return;
            case 0x31: { uint32_t i = r[0], o = r[1]; for (; seen(i) && good(o) && int(get(i)) != -1; i += 4, o += 4) set(o, vdu.variable(int(get(i)))); return; }
            case 0x32: { int c, t; const bool in = vdu.point(int(r[0]), int(r[1]), c, t); r[2] = uint32_t(c); r[3] = uint32_t(t); r[4] = in ? 0 : 0xFFFFFFFF; return; }
            case 0x34: if (r[9] == 0x23 && r[4] == 2) { vdu.palette(int(r[0]), r[2] >> 8); r[4] = 0; } return;
            case 0x35: { const uint32_t m = r[0]; (void)m; if (int(m) == -1 || int(m) == vdu.modeNow()) r[2] = vdu.variable(int(r[1])); else r[2] = 0; return; }
            case 0x38: { const uint32_t to = r[1]; const uint32_t w = r[0]; std::string s = "User"; for (auto& c : CALLS) if (c.n == (w & ~0x20000u)) { s = c.name; break; } if (w & 0x20000) s = "X" + s; s = s.substr(0, r[2] ? r[2] - 1 : 0); memcpy(reinterpret_cast<void*>(to), s.c_str(), s.size() + 1); r[2] = uint32_t(s.size() + 1); return; }
            case 0x39: {
                std::string s = text(r[1]);
                const bool x = !s.empty() && s[0] == 'X';
                if (x) s.erase(0, 1);
                if (const size_t p = s.find("OS_WriteI+"); !p) { r[0] = 0x100 + uint8_t(s.size() > 11 ? s[11] : 0); return; }
                for (auto& c : CALLS) if (s == c.name) { r[0] = c.n | (x ? 0x20000 : 0); return; }
                fail(0x1E6, "SWI name not known");
                return;
            }
            case 0x40: {
                const uint32_t h = r[0];
                if (h == 0 || h == 14) { r[1] = WORLD + slot; return; }
                if (h > 16) return;
                for (int i = 0; i < 3; i++) { const uint32_t was = handlers[h][i]; if (r[1 + i]) handlers[h][i] = r[1 + i]; r[1 + i] = was; }
                return;
            }
            case 0x42: r[0] = uint32_t(hundredths()); return;
            case 0x44: pretty(); return;
            case 0x45: vdu.plot(int(r[0]), int(r[1]), int(r[2])); return;
            case 0x46: for (uint32_t i = 0; i < r[1] && seen(r[0] + i); i++) write(byte(r[0] + i)); return;
            case 0x61: vdu.setColour(int(r[1]), int(r[0] & 7), r[0] & 0x40, r[0] & 0x10); return;
            case 0x65: screenMode(); return;
            case 0x6E: basicFlush(); return;
            case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xD6: case 0xD7: case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: {
                char s[16];
                static const uint8_t DIGITS[] = {1, 2, 4, 6, 8};
                if (n <= 0xD4) { const int d = DIGITS[n - 0xD0]; snprintf(s, sizeof s, "%0*lX", d, static_cast<unsigned long>(d == 8 ? r[0] : r[0] & ((1u << d * 4) - 1))); }
                else {
                    const int bytes = int(n - (n < 0xD9 ? 0xD4 : 0xD8)), shift = 32 - bytes * 8;
                    if (n < 0xD9) snprintf(s, sizeof s, "%lu", static_cast<unsigned long>(r[0] << shift >> shift)); else snprintf(s, sizeof s, "%ld", static_cast<long>(int32_t(r[0] << shift) >> shift));
                }
                const uint32_t l = uint32_t(strlen(s)), to = r[1];
                if (l + 1 > r[2]) { fail(0x1E4, "There isn't room for that"); return; }
                memcpy(reinterpret_cast<void*>(to), s, l + 1);
                r[0] = to; r[1] = to + l; r[2] -= l;
                return;
            }
            case 0x400EC: { if (int(r[0]) != -1) slot = std::clamp<uint32_t>(r[0], 0x4000, size); r[0] = slot; r[1] = 0; r[2] = size - slot; return; }
            case 0x40140: r[0] = std::max<uint32_t>(1, r[0]); return;
            case 0x40141: if (r[0] == 1) for (auto& c : channels) { c.n = 0; c.on = false; } r[0] = 2; return;
            case 0x40142: r[1] = 0; return;
            case 0x4018A: return;
            case 0x40189: sound(int(r[0]), int16_t(r[1]), int(r[2]), int(r[3])); return;
            case 0x401C1: { sound(int(r[2] & 0xFFFF), int16_t(r[2] >> 16), int(r[3] & 0xFFFF), int(r[3] >> 16)); r[0] = 0; return; }
            case 0x401C5: { const uint32_t was = tempo; if (r[0]) tempo = r[0]; r[0] = was; return; }
            case 0x401C6: { const uint32_t was = r[0] == 0 ? uint32_t(beatsAt()) : bar; if (int(r[0]) > 0) { bar = r[0]; barBegan = hundredths(); } r[0] = was; return; }
            case 0x40743: { const uint32_t rgb = r[0] >> 8; const int c = vdu.nearest(rgb); vdu.setColour(c, int(r[4] & 7), false, r[3] & 0x80); return; }
            case 0x40761: { const int c = vdu.nearest(r[0] >> 8); vdu.setColour(c, 0, true, r[3] & 0x80); return; }
            case 0x41501: case 0x41504: case 0x41506: return;
            case 0x41502: lookUp(); return;
            case 0x4306B: for (uint32_t i = 0; i < 48; i += 4) set(r[1] + i, 9); return;
            default: fail(0x1E6, "SWI not known"); return;
        }
    }
    uint32_t tempo = 0x1000, bar = 0; int64_t barBegan = 0;
    int64_t beatsAt() { return bar ? (hundredths() - barBegan) * int64_t(tempo) / 0x1000 % bar : 0; }

    void readUnsigned() {
        uint32_t* r = basicRegisters.r;
        uint32_t base = r[0] & 0xFF, a = r[1], v = 0;
        if (base < 2 || base > 36) base = 10;
        while (seen(a) && byte(a) == ' ') a++;
        if (wrong.why) return;
        if (byte(a) == '&') { base = 16; a++; } else if (byte(a + 1) == '_') { base = byte(a) - '0'; a += 2; } else if (byte(a) && byte(a + 1) && byte(a + 2) == '_') { base = (byte(a) - '0') * 10u + byte(a + 1) - '0'; a += 3; }
        int n = 0;
        for (;; a++, n++) { const uint8_t c = byte(a); const uint32_t d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? uint32_t((c | 32) - 'a' + 10) : 99; if (d >= base) break; v = v * base + d; }
        if (!n) { fail(0x16B, "Bad number"); return; }
        r[1] = a; r[2] = v;
    }

    void screenMode() {
        uint32_t* r = basicRegisters.r;
        if (r[0] == 1) { r[1] = uint32_t(vdu.modeNow()); return; }
        if (r[0] == 0) {
            if (r[1] < 256) { if (!vdu.mode(int(r[1]))) fail(0x19, "Bad MODE"); return; }
            if (!vdu.select(int(get(r[1] + 4)), int(get(r[1] + 8)), int(std::min<uint32_t>(3, get(r[1] + 12))))) fail(0x19, "Bad MODE");
            return;
        }
        if (r[0] == 15) {
            const std::string s = text(r[1]);
            int x = 640, c = 16;
            for (size_t i = 0; i < s.size(); i++) { if (s[i] == 'X' && (!i || s[i - 1] != 'E')) x = atoi(s.c_str() + i + 1); if (s[i] == 'C' || s[i] == 'G') c = atoi(s.c_str() + i + 1); }
            if (!s.empty() && s[0] >= '0' && s[0] <= '9') { if (!vdu.mode(atoi(s.c_str()))) fail(0x19, "Bad MODE"); return; }
            if (!vdu.select(x, 0, c == 2 ? 0 : c == 4 ? 1 : c == 16 ? 2 : 3)) fail(0x19, "Bad MODE");
            return;
        }
    }

    // ------------------------------------------------ HELP

    void lookUp() {
        uint32_t* r = basicRegisters.r;
        const std::string want = text(r[1], ':') + ":";
        const char* p = HELP_WORDS;
        while (*p) {
            const char* e = strchr(p, '\n');
            if (!strncmp(p, want.c_str(), want.size())) {
                p += want.size();
                const size_t n = std::min<size_t>(size_t(e - p), r[3] ? r[3] - 1 : 0);
                if (r[2]) { memcpy(reinterpret_cast<void*>(r[2]), p, n); byte(r[2] + uint32_t(n)) = 0; }
                r[3] = uint32_t(n);
                return;
            }
            p = e + 1;
        }
        fail(0xAC2, "There's no help for that");
    }
    void pretty() {                                  // words kept whole, and 27 with a number after it for a new line
        uint32_t a = basicRegisters.r[0];
        std::string w;
        auto out = [&] { if (vdu.column() && vdu.column() + int(w.size()) > vdu.columns() - 1) line(""); say(w); w.clear(); };
        for (; seen(a) && byte(a); a++) {
            const uint8_t c = byte(a);
            if (c == 27) { a++; out(); line(""); }
            else if (c == 13) { out(); line(""); }
            else if (c == 9) { out(); while (vdu.column() % 8) write(32); }
            else if (c == ' ') { out(); if (vdu.column() < vdu.columns() - 1) write(' '); }
            else w += c == 31 ? ' ' : char(c);
        }
        out();
    }
};
Machine* Machine::self = nullptr;
bool Machine::paperWas = true;
alignas(1024) uint32_t Machine::tables[4][256];
}

int basicStopped(int why) { return Machine::self->stopped(why); }

int bbc(Fat& card, const char* run) {
    auto m = std::make_unique<Machine>(card);
    if (run) m->guest = run;
    const int go = m->run();
    ui::watch = nullptr;
    return go;
}
