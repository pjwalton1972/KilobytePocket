// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A BBC Micro Model B, guided by RetroBeeb's, but arranged so that nothing's done until it matters: everything besides the processor
// says when it next has something to do, and is only asked about before that if the processor looks at it.
#pragma once
#include "cpu6502.h"
#include <string>
#include <vector>

namespace beeb {
constexpr uint32_t CLOCK = 2000000;

// A 6522, at half the processor's speed.
struct Via {
    uint8_t ora = 0, orb = 0, ddra = 0, ddrb = 0, pcr = 0, acr = 0, ifr = 0, ier = 0, sr = 0, inA = 255, inB = 255;
    int32_t t1 = 0xFFFF, t2 = 0xFFFF;
    uint16_t latch = 0xFFFF; uint8_t low = 255;
    bool armed1 = false, armed2 = false, ca1 = false, ca2 = false, cb1 = false;
    uint32_t at = 0;                                 // when it was last brought up to date, by its own clock
    void reset(uint32_t now) { const uint8_t a = inA, b = inB; *this = Via(); inA = a; inB = b; at = now >> 1; }
    void upTo(uint32_t now);
    uint8_t read(int r);
    void write(int r, uint8_t v);
    bool asking() const { return ifr & ier & 0x7F; }
    uint32_t due(uint32_t now) const;                // when a timer next asks, if nothing's changed: or a long time
    void setCA1(bool level) { if (level != ca1) { if (bool(pcr & 1) == level) ifr |= 2; ca1 = level; } }
    void setCA2(bool level) { if (level != ca2) { if (!(pcr & 8) && bool(pcr & 4) == level) ifr |= 1; ca2 = level; } }
    void setCB1(bool level) { if (level != cb1) { if (bool(pcr & 16) == level) ifr |= 16; cb1 = level; } }
};

// How the picture's to look from some line of it on.
struct Look { uint8_t control = 0, palette[16] = {}; bool operator==(const Look&) const = default; };
struct Field {                                       // one time down the screen
    struct Row { uint16_t line, start; uint8_t lines, across, first, mode; uint16_t cursor; };       // line: counted from the last sync. start: the 6845's address. first: of its lines. mode: R8. cursor: which one it's on, or FFFF
    struct Change { uint16_t line; Look look; };
    static constexpr int ROWS = 80, CHANGES = 40;
    Row rows[ROWS]; int nRows = 0;
    Change changes[CHANGES]; int nChanges = 0;
    uint8_t wrap = 0, cursorTop = 0, cursorBottom = 0;
    void begin(const Look& l) { nRows = 0; nChanges = 1; changes[0] = {0, l}; }
};

class Machine {
public:
    Machine();                                       // it needs about 92 KB, and starts at a multiple of 256
    void powerOn();
    void breakKey();                                 // which only resets the processor
    // Until the next vertical sync, or 40,000 cycles if there isn't one.
    void field();
    Field shown;                                     // the one that's just been finished
    uint32_t fields = 0;                             // how many there have been
    Cpu cpu;
    uint32_t now() const { return deadline - uint32_t(cpu.left); }

    enum Key { SHIFT = 0x00, CTRL = 0x01, RETURN = 0x49, SPACE = 0x62, ESCAPE = 0x70, CAPS = 0x40, COPY = 0x69, DELETE = 0x59, TAB = 0x60, UP = 0x39, DOWN = 0x29, LEFT = 0x19, RIGHT = 0x79, SHIFTLOCK = 0x50 };
    void key(int n, bool down);                      // n: its row in the top half, and column
    bool isDown(int n) const { return keys[n & 127]; }
    void allUp();
    static bool keyFor(uint32_t letter, int& key, bool& shift);        // which types that
    bool lights(int n) const { return !(latch >> (n ? 7 : 6) & 1); }   // 0 for Caps Lock and 1 for Shift Lock

    // The sound chip. Its tone's what's loudest of the three, or 0.
    uint32_t hertz() const;
    struct { uint16_t period[4] = {}; uint8_t volume[4] = {15, 15, 15, 15}, noise = 0, last = 0; } sound;

    struct Disc { std::vector<uint8_t> data; bool both = false, changed = false, locked = false; uint8_t which[256] = {}; };      // both: it has two sides, a track of each in turn. which: of its 512s have been written to, a bit each
    Disc discs[2];
    bool discRunning() const { return motor; }

    // Everything but the discs, for carrying on from later.
    std::string save() const;
    bool load(const std::string& s);

    uint8_t outside(uint32_t a);                     // reading FC00 to FEFF
    void outside(uint32_t a, uint8_t v);

    alignas(256) uint8_t nothing[0x4000];            // what's in the empty ROM sockets
    uint8_t memory[0x10000 + 512];
    uint8_t touched[0x2080];                         // see Cpu
    const uint8_t* rom[16];
    uint8_t bank = 0;                                // which of those is in

private:
    static constexpr uint32_t NEVER = 0x40000000;
    enum { SYSTEM, USER, ROW, SYNC_ENDS, ADC, DISC, MOTOR, EVENTS };
    uint32_t deadline = 0, due[EVENTS];
    void perhapsSooner(uint32_t was);                // after something's been read or written. was: when the nearest VIA was due
    void soonest();                                  // sets how long the processor has
    void happen(int e);
    bool resting();                                  // whether it's only waiting, and time can go by at once
    void askOrNot();                                 // whether anything's asking for the processor
    bool nmiWas = false, nmi = false, still = false;  // still: the processor's only waiting for an interrupt

    Via system, user;
    uint8_t latch = 255;                             // IC32: eight things, a bit each
    bool keys[128] = {};
    uint8_t inColumn[16] = {}, inAll = 0;            // how many are down, but for the top row, which doesn't interrupt
    void slowBus();
    void systemWritten(int r);
    void soundWrite(uint8_t v);

    uint8_t crtc[18] = {}, crtcAt = 0;
    Look look;
    uint32_t lineAt = 0, syncAt = 0, fieldAt = 0;    // when the present line of the row began; the last sync; and this field
    int row = 0, scan = 0, adjust = 0; uint16_t address = 0; bool displayed = false, synced = false;
    uint32_t blinks = 0;
    Field drawing;
    uint32_t lineLength() const { return (uint32_t(crtc[0]) + 1) << (look.control & 16 ? 0 : 1); }
    int lastScan() const { return (crtc[8] & 3) == 3 ? crtc[9] >> 1 : crtc[9]; }
    void toLine();                                   // counts the lines that have gone by in this row
    void whenRowEnds();
    void rowBegins();
    void noteRow();
    void rowEnds();
    void looksDifferent();

    uint8_t adcStatus = 0x40, serial = 0, aciaControl = 0;

    // The 1770
    uint8_t side = 0, status = 0, track = 0, sector = 0, data = 0, command = 0, head[2] = {}, buffer[256];
    int step = 1, phase = 0, position = 0;
    bool finished = false, wants = false, first = true, motor = false;
    uint8_t discRead(int r);
    void discWrite(int r, uint8_t v);
    void discCommand(uint8_t v);
    void discDone(uint8_t s);
    void discGoesOn();
    void discWrote(Disc& d, size_t at, size_t n);
    Disc* drive();
    int offset() const;
};
}
