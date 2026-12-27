// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A DOS PC on a bare Psion Series 5mx: Kilobyte Pocket's 200LX, with real hardware under it. Everything
// is arranged round the batteries: the processor is stopped whenever DOS is waiting, the screen is only
// drawn where it has changed, and it switches itself off when it's left alone.
#include "alarms.h"
#include "dos.h"
#include "drives5mx.h"
#include "ui.h"
#include "../core/lx200.h"
#include "../core/font8x8.inc"
#include "hardware.h"
#include <cstdlib>
#include <cstring>
#include <new>

// For the tests: how many batches of instructions there have been, and how often it has rested.
extern "C" { volatile uint32_t batches, rests; }

namespace {
constexpr int OFF_AFTER = 3 * 60 * 64;           // ticks: three minutes

// The serial port with the cable. It takes power, so it's only on while a program says it's ready.
struct Cable : SerialPlug {
    uint32_t baud = 115200;
    bool wanted = false, busy = false;           // busy: something has gone through it
    void wake() { if (wanted && !hw::serialLive()) hw::serialOn(baud); }
    void frame(uint64_t) override {}
    void take(uint8_t b) override { if (!wanted) { wanted = true; wake(); } busy = true; hw::serialWrite(&b, 1); }
    bool ready() const override { return hw::serialWaiting(); }
    uint8_t give() override { busy = true; const int b = hw::serialRead(); return b < 0 ? 0 : uint8_t(b); }
    // Few cables have all the wires, and programs wait for these two for ever.
    int lines() const override { return hw::serialLive() ? CTS | DSR | (hw::serialLines() & 4) : 0; }
    void setLines(bool dtr, bool rts) override { wanted = dtr || rts; if (wanted) wake(); else hw::serialOff(); }
    void setBaud(uint32_t b) override { if (b == baud || b < 110) return; baud = b; hw::serialBaud(b); }
};

class Dos : public Lx200 {
public:
    std::vector<std::string> written;            // the disks that have been changed, to be given a new date
    Drives drives;
    std::string typing;                          // when DOS is ready for it
    int still = 0;
    void toType(std::string p) {
        for (char& c : p) if (c == '/') c = '\\';
        const size_t cut = p.rfind('\\');
        if (cut != p.npos) typing = "CD \\" + p.substr(0, cut) + "\n";
        typing += p.substr(cut + 1) + "\n";
    }
    void typeSome() {
        if (!waited && ++still < 640) return;    // ten seconds, for anything that asks in some other way
        for (int n = 0; n < 8 && !typing.empty() && kbQueue.size() < 16 && word(0x41A) == word(0x41C); n++) { type(typing[0]); typing.erase(0, 1); }
    }
    bool restart = false;                         // start again, instead of leaving

    void begin(Fat& own, Fat& files, const char* run) {
        plug(&port);
        ownPart = &own; filesPart = &files;
        drives.load(own);
        if (run) { drives.hard.clear(); drives.fromFloppy = false; toType(run); }
        card = drives.hard.empty() ? INTERNAL : BIGCARD;
        if (const uint32_t n = std::min(hw::cardSectors(), disks::MOST); n && hw::cardSector(0, table, false)) {
            guard(table);
            disks::Shape s = disks::shape(n);
            Fat::Part p[4];
            if (&own != &files) {                // DOS only hears about the one that's for files
                if (Fat::parts([](uint32_t at, uint8_t* q, bool w) { return hw::cardSector(at, q, w); }, p)) for (const Fat::Part& q : p) if (q.fat() && files.startsAt(q.start)) mine = q;
                memset(table, 0, 512);
                disks::entry(table, 0, mine.start, std::min(mine.count, n - mine.start), s, true);
            } else {
                if (geometry(card, table, n) && uint32_t(disks[card].cyls * disks[card].heads * disks[card].spt) + 65536 > n) s = {disks[card].heads, disks[card].spt};
                for (int i = 0; i < 4; i++) { uint8_t& t = table[0x1C2 + i * 16]; if (t == 0x0E) t = 6; if (t == 0x0C) t = 0x0B; }       // the kinds that only a newer BIOS can reach
            }
            shaped(disks[card], n, s);
        }
        if (!drives.hard.empty()) {
            uint8_t b[512];
            if (files.open(DISKS, drives.hard, image[INTERNAL]) && driveSector(INTERNAL, 0, b, false)) {
                const uint32_t n = image[INTERNAL].size / 512;
                if (geometry(INTERNAL, b, n)) disks[INTERNAL].outside = n; else shaped(disks[INTERNAL], n, disks::shape(n));
                disks[INTERNAL].plain = true;
            } else missing = "\r\nThe disk that DOS was on isn't in the card's DISKS folder now.\r\nMenu and Enter: choose another.\r\n";
        }
        insert();
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t two = 0, one = 0;
            for (int b = 0; b < 8; b++) if (i >> (7 - b) & 1) two |= 3u << (b * 2);
            for (int b = 0; b < 4; b++) { const uint32_t c = i >> (6 - b * 2) & 3; one |= (c | c << 2) << (b * 4); }
            fine[i] = uint16_t(two); wide[i] = uint16_t(one);
        }
        memset(was, 0xFF, sizeof was);
        hw::keys(held);                          // what's down now isn't for DOS
        last = hw::ticks();
    }

    // Whatever's in drive A: now.
    void insert() {
        disks[CARD] = Disk();
        cardChanged = true;
        if (drives.floppy.empty()) return;
        wrote[CARD] = false;
        if (filesPart->open(DISKS, drives.floppy, image[CARD]) && floppy(disks[CARD], image[CARD].size / 512)) { disks[CARD].outside = image[CARD].size / 512; disks[CARD].plain = true; }
    }

    void go() {
        while (!home) {
            cpu.run(150);
            batches = batches + 1;
            passed();
            if (hw::tick()) sixtyFourth();
            if (port.busy) { port.busy = false; quiet = 0; }
            if (cpu.halted && !attention) { hw::rest(); rests = rests + 1; }
            else if (askedFor > 40 && asked) doze();
        }
    }

protected:
    // The card has everybody's notes on it, so FDISK and FORMAT mustn't have it: nothing that DOS runs can write the table of
    // the card's parts or where a part begins, or spoil the start of its list of what's used. Whatever tries can't
    // write anything else either, till DOS is next started.
    static uint32_t get(const uint8_t* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
    bool locked = false;
    uint32_t begins[4] = {}, lists[4][2] = {};
    void guard(const uint8_t* mbr) {
        uint8_t b[512];
        for (int i = 0; i < 4; i++) {
            const uint8_t* e = mbr + 0x1BE + i * 16;
            begins[i] = e[4] ? get(e + 8, 4) : 0;
            if (!begins[i] || !hw::cardSector(begins[i], b, false) || get(b + 11, 2) != 512) continue;
            lists[i][0] = begins[i] + get(b + 14, 2);
            lists[i][1] = b[16] > 1 ? lists[i][0] + (get(b + 22, 2) ? get(b + 22, 2) : get(b + 36, 4)) : 0;
        }
    }
    static int used(const uint8_t* p) { int n = 0; for (int i = 4; i < 512; i++) n += p[i] != 0; return n; }
    bool allowed(uint32_t at, const uint8_t* p) {
        if (!at || (mine.count && at - mine.start >= mine.count)) return false;
        for (const Fat::Whole& w : image) if (w.has(at)) return false;       // it's one of the disks
        for (int i = 0; i < 4; i++) {
            if (at == begins[i]) return false;
            if (lists[i][0] && (at == lists[i][0] || at == lists[i][1])) { uint8_t was[512]; if (!hw::cardSector(at, was, false) || p[0] != was[0] || (used(p) < 8 && used(was) >= 32)) return false; }
        }
        return true;
    }
    bool driveSector(int n, uint32_t at, uint8_t* p, bool write) override {
        quiet = 0;
        if (n != card) {
            if (write && n < 3 && !wrote[n]) { wrote[n] = true; written.push_back(n == INTERNAL ? drives.hard : drives.floppy); }
            at = image[n].at(at);
            return at && hw::cardSector(at, p, write);
        }
        if (write && (locked = locked || !allowed(at, p))) return false;
        if (!write && !at) { memcpy(p, table, 512); return true; }
        if (!write && mine.count && at - mine.start >= mine.count) { memset(p, 0, 512); return true; }
        return hw::cardSector(at, p, write);
    }

    int card = INTERNAL;                         // which of its drives the real card is
    uint8_t table[512] = {};                     // of its parts, as DOS sees them
    Fat::Part mine;                              // the one that DOS has, if there's one it hasn't
    Fat::Whole image[3];
    bool wrote[3] = {};
    Fat *ownPart = nullptr, *filesPart = nullptr;
    const char* missing = "\r\nThere's nothing to start on this disk.\r\nMenu and Enter: disks and floppies.\r\n";
    static void shaped(Disk& d, uint32_t n, disks::Shape s) { d.heads = s.heads; d.spt = s.spt; d.cyls = int(std::min<uint32_t>(1024, n / uint32_t(s.heads * s.spt))); d.outside = n; }
    const char* nothing() const override { return missing; }

    bool boot() override {
        if (drives.fromFloppy && disks[CARD].there()) return bootFrom(CARD);
        // FreeDOS's kernel is in Pocket's part, where nothing can happen to it.
        std::string k;
        if (drives.hard.empty() && ownPart != filesPart && ownPart->read("", "KERNEL.SYS", k) && k.size() > 1024 && k.size() < 0x70000) {
            memcpy(ram + 0x600, k.data(), k.size());
            for (int i = 0; i < 4; i++) cpu.sr[i] = 0x1FE0;      // well out of its way, as it unpacks itself
            cpu.sr[I8088::CS] = 0x60; cpu.ip = 0;
            cpu.r[I8088::SP] = 0x7B00; cpu.r[I8088::BP] = 0; cpu.r[I8088::BX] = 0x80; cpu.r[I8088::DX] = 0x80;
            cpu.flags |= I8088::IF;
            return true;
        }
        return disks[INTERNAL].there() && bootFrom(INTERNAL);
    }

    void choose() {
        ui::settle();
        switch (drivesMenu(*filesPart, drives)) {
            case After::FLOPPY: insert(); break;
            case After::RESTART: home = restart = true; break;
            case After::LEAVE: home = true; break;
            default: break;
        }
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        wasMode = uint8_t(~cgaMode);
        caughtUp();
    }

    uint8_t in(uint16_t port) override {
        if (port == 0x3DA) { beam++; return uint8_t(0xF0 | (beam & 1) | (beam & 32 ? 9 : 0)); }
        return Lx200::in(port);
    }
    void out(uint16_t port, uint8_t v) override {
        Lx200::out(port, v);
        if (port == 0x61 || port == 0x42) sound();
    }

private:
    Cable port;
    uint16_t fine[256], wide[256];
    uint8_t was[0x4000];
    uint32_t last = 0, fraction = 0, tone = 0;
    bool choosing = false;                       // Menu and Enter
    bool home = false;                           // Menu and Esc: back to where it was started
    uint32_t moves = 0;                          // of the keys
    int beam = 0, ticksOn = 0, quiet = 0, askedFor = 0, notAsked = 0;
    uint8_t held[8] = {};
    int again = 0, againWait = 0;                // the key that's repeating
    unsigned wasStart = 0; uint8_t wasMode = 0; int wasCursor = -1; bool wasBlink = false;

    void sound() {
        const uint32_t t = (portB & 3) == 3 && pit[2].on ? uint32_t(PIT_CLOCK) / (pit[2].reload ? pit[2].reload : 65536u) : 0;
        if (t != tone) { tone = t; hw::beep(t); }
    }

    // Some programs never wait: they ask for a key over and over. If that's all this one has been
    // doing, and nothing on the screen has changed, it can wait till a key is pressed, or a quarter of
    // a second in case there's something else it does now and then. Interrupts are still seen to, and
    // it's left as it was found.
    void doze() {
        const uint32_t held0 = moves;
        for (int n = 0; n < 16 && moves == held0 && !home;) {
            if (attention) {
                if (!(cpu.flags & I8088::IF)) return;
                const uint16_t cs = cpu.sr[I8088::CS], ip = cpu.ip, sp = cpu.r[I8088::SP];
                int left = 5000;
                do cpu.step(); while (--left && !(cpu.ip == ip && cpu.sr[I8088::CS] == cs && cpu.r[I8088::SP] == sp));
                if (!left) return;
                continue;
            }
            hw::rest();
            rests = rests + 1;
            passed();
            if (hw::tick()) { sixtyFourth(true); n++; }
        }
    }

    // Real time, for the PC's timers.
    void passed() {
        const uint32_t t = hw::ticks(), d = t - last;
        last = t;
        // 1193182 to 512000 is very nearly 2.33043.
        fraction += d * 9545;
        const uint32_t n = fraction >> 12;
        fraction &= 4095;
        now += int64_t(d) * CLOCK / int64_t(hw::TIMER);
        while (true) { pitTick(0, int(n)); break; }
        pitTick(2, int(n));
        ports(now);
        if (kbGap > 0) kbGap--;
        else if (!kbFull && !kbQueue.empty() && !(portB & 0x80)) {
            kbLatch = kbQueue.front();
            kbQueue.erase(kbQueue.begin());
            kbFull = true;
            kbGap = 4;
            irq(1, true);
        }
    }

    void sixtyFourth(bool dozing = false) {
        ticksOn++;
        frames++;
        booting = false;
        if (!typing.empty()) typeSome();
        if (!(ticksOn & 63) && alarms::due()) { alarms::attend(); caughtUp(); }
        if (asked) notAsked = 0;
        if (!dozing) { askedFor = ++notAsked < 6 ? askedFor + 1 : 0; asked = false; }
        if (!(ticksOn & 1)) { keyboard(); if (choosing) { choosing = false; choose(); } }
        if (!(ticksOn & 3)) if (show()) askedFor = 0;
        if (++quiet > OFF_AFTER && !hw::charging() && (cpu.halted || askedFor)) sleep();
    }

    void sleep() {
        alarms::off();
        caughtUp();
    }

    // After time has gone by without us.
    void caughtUp() {
        for (uint8_t& k : sent) { if (k) key(k, false); k = 0; }
        hw::keys(held);
        again = 0;
        tone = 0xFFFFFFFF; sound();
        port.wake();
        quiet = 0;
        last = hw::ticks();
        // The time of day has gone on without us.
        const uint32_t s = hw::clock() % 86400, t = uint32_t(uint64_t(s) * PIT_CLOCK / 65536);
        setWord(0x46C, t & 0xFFFF); setWord(0x46E, t >> 16);
    }

    // ---- the keyboard: what each does as a PC's, by column and bit
    void pressed(int code, bool down) {
        // Scan codes; or characters that a PC's keyboard has elsewhere, from 0x100.
        static const uint8_t PLAIN[64] = {
            0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0, 0,   0x28, 0x0E, 0x0B, 0x0A, 0x09, 0x08, 0, 0,
            0x15, 0x14, 0x13, 0x12, 0x11, 0x10, 0x01, 0,   0x1C, 0x26, 0x19, 0x18, 0x17, 0x16, 0x38, 0,
            0x22, 0x21, 0x20, 0x1F, 0x1E, 0x0F, 0x1D, 0,   0x50, 0x34, 0x32, 0x25, 0x24, 0x23, 0, 0,
            0x31, 0x30, 0x2F, 0x2E, 0x2D, 0x2C, 0x36, 0,   0x4D, 0x4B, 0x33, 0x48, 0x39, 0, 0x2A, 0};
        static const char SHIFT[] = "^%$\x9C\"!  ~ )(*&  ";
        static const char FN[64] = {'>', '<', '@', '\\', '#', '_', 0, 0, ':', 0, '}', '{', ']', '[', 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, ';', '=', '-', '+', 0, 0, 0};
        const bool shift = held[7] & 0x40 || held[6] & 0x40, fnDown = held[5] & 0x40, menu = held[3] & 0x40;
        const int c = code >> 4, b = code & 7, at = c * 8 + b;
        if (code == 0x56) return;                // Fn itself
        if (menu && down && code == 0x26) { home = true; return; }
        if (menu && down && code == 0x30) { choosing = true; return; }
        if (!down) { if (sent[at]) key(sent[at], false); sent[at] = 0; return; }
        if (fnDown) {
            if (code == 0x26) { sleep(); return; }
            if (code == 0x45) { key(0x3A, true); key(0x3A, false); return; }
            const uint8_t move = code == 0x73 ? 0x49 : code == 0x50 ? 0x51 : code == 0x71 ? 0x47 : code == 0x70 ? 0x4F : code == 0x11 ? 0x53 : 0;
            if (move) { key(move, true); sent[at] = move; return; }
            if (FN[at]) { type(shift && FN[at] == '\\' ? '|' : shift && FN[at] == ':' ? '`' : FN[at]); return; }
        }
        if (menu && c < 2 && PLAIN[at] >= 2 && PLAIN[at] <= 0x0B) {                  // Menu and a number: F1 to F10
            key(0x38, false);
            const uint8_t f = uint8_t(PLAIN[at] + 0x39);
            key(f, true); sent[at] = f;
            return;
        }
        if (shift && c < 2 && SHIFT[at] != ' ') { type(SHIFT[at]); return; }
        if (shift && code == 0x51) { type('?'); return; }
        if (shift && code == 0x72) { type('/'); return; }
        if (PLAIN[at]) { key(PLAIN[at], true); sent[at] = PLAIN[at]; }
    }
    uint8_t sent[64] = {};

    void keyboard() {
        uint8_t k[8];
        hw::keys(k);
        for (int c = 0; c < 8; c++) {
            const uint8_t changed = k[c] ^ held[c];
            if (!changed) continue;
            quiet = 0;
            askedFor = 0;
            moves++;
            const uint8_t before = held[c];
            held[c] = k[c];
            for (int b = 0; b < 7; b++) if (changed >> b & 1) {
                const bool down = !(before >> b & 1);
                pressed(c << 4 | b, down);
                const bool shifts = b == 6;
                if (down && !shifts) { again = c << 4 | b | 0x100; againWait = 16; }
                else if (again == (c << 4 | b | 0x100)) again = 0;
            }
        }
        if (again && !--againWait) { againWait = 2; quiet = 0; const int c = again & 0xFF, at = (c >> 4) * 8 + (c & 7); if (sent[at]) key(sent[at], true); else pressed(c, true); }
    }

    // ---- the screen: only what has changed. True if anything had.
    bool show() {
        const unsigned start = unsigned(crtc[12] << 8 | crtc[13]);
        const bool all = cgaMode != wasMode || start != wasStart;
        wasMode = cgaMode; wasStart = start;
        bool any = all;
        if (!(cgaMode & 8)) { if (all) memset(hw::screen, 0, size_t(hw::LINE * HEIGHT)); return any; }
        if (cgaMode & 2) {
            const uint16_t* t = cgaMode & 0x10 ? fine : wide;
            const unsigned base = start * 2;
            for (int y = 0; y < HEIGHT; y++) {
                const unsigned line = ((base + unsigned(y >> 1) * 80) & 0x1FFF) | (y & 1 ? 0x2000u : 0u);
                if (line % 0x2000 + 80 > 0x2000) continue;
                if (!all && !memcmp(vram + line, was + line, 80)) continue;
                any = true;
                memcpy(was + line, vram + line, 80);
                uint16_t* o = reinterpret_cast<uint16_t*>(hw::screen + y * hw::LINE);
                for (int x = 0; x < 80; x++) *o++ = t[vram[line + unsigned(x)]];
            }
            return any;
        }
        static const uint8_t SHADE[16] = {0, 1, 2, 2, 1, 2, 2, 3, 1, 2, 3, 3, 2, 3, 3, 3};
        const int columns = cgaMode & 1 ? 80 : 40;
        const bool seen = (crtc[10] & 0x60) != 0x20;
        const bool blink = seen && ticksOn & 32;
        const int cursor = blink ? int(crtc[14] << 8 | crtc[15]) : -1;
        const int from = crtc[10] & 31, to = crtc[11] & 31;
        for (int row = 0; row < 25; row++) {
            const unsigned line = (start + unsigned(row * columns)) * 2 & 0x3FFF;
            const bool here = cursor >= 0 || wasCursor >= 0;
            if (!all && !here && line + unsigned(columns * 2) <= 0x4000 && !memcmp(vram + line, was + line, size_t(columns * 2))) continue;
            for (int col = 0; col < columns; col++) {
                const int at = int(start) + row * columns + col;
                const unsigned v = unsigned(at) * 2 & 0x3FFF;
                const uint16_t now16 = uint16_t(vram[v] | vram[v + 1] << 8);
                if (!all && now16 == uint16_t(was[v] | was[v + 1] << 8) && (at == cursor) == (at == wasCursor)) continue;
                if (at != cursor && at != wasCursor) any = true;
                was[v] = vram[v]; was[v + 1] = vram[v + 1];
                const int a = vram[v + 1], fg = a & 15, bg = a >> 4 & (cgaMode & 0x20 ? 7 : 15);
                int f = SHADE[fg], b = SHADE[bg];
                if (f == b && fg != bg) f = b >= 2 ? 0 : 3;
                const uint16_t F = uint16_t(f * 0x5555), B = uint16_t(b * 0x5555);
                const uint8_t* glyph = FONT8 + vram[v] * 8;
                uint8_t* o = hw::screen + row * 8 * hw::LINE + col * (columns == 80 ? 2 : 4);
                for (int y = 0; y < 8; y++, o += hw::LINE) {
                    const uint8_t bits = at == cursor && y >= from && y <= to ? 0xFF : glyph[y];
                    if (columns == 80) { const uint16_t m = fine[bits]; *reinterpret_cast<uint16_t*>(o) = uint16_t((F & m) | (B & ~m)); }
                    else {
                        static const uint8_t TWICE[16] = {0, 3, 12, 15, 48, 51, 60, 63, 192, 195, 204, 207, 240, 243, 252, 255};
                        for (int h = 0; h < 2; h++) { const uint16_t m = fine[TWICE[h ? bits & 15 : bits >> 4]]; reinterpret_cast<uint16_t*>(o)[h] = uint16_t((F & m) | (B & ~m)); }
                    }
                }
            }
        }
        wasCursor = cursor;
        return any;
    }
};
}

void dos(Fat& own, Fat& files, const char* run) {
    for (bool again = true; again;) {
        // All of the PC's memory. (Nothing else is running, so there's plenty.)
        void* room = malloc(sizeof(Dos));
        if (!room) { ui::ask("DOS can't start", "There isn't enough memory just now. Switch off and on, and try again.", "OK"); return; }
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        Dos* d = new (room) Dos;
        d->begin(own, files, run);
        d->go();
        again = d->restart;
        const bool was = run;
        if (again) run = nullptr;                // whatever's been chosen now is what's wanted
        // DOS may have written to what they'd read already.
        if (!own.again() || !files.again()) again = false;
        else {
            for (auto& w : d->written) files.touch(DISKS, w, ui::now().dos);
            if (!was || again) d->drives.keep(own);
        }
        d->~Dos();
        free(room);
        hw::serialOff();
        hw::beep(0);
    }
}
