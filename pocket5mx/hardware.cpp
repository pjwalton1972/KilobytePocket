// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "hardware.h"
#include <cstring>

extern "C" {
void standby();                                      // in start.S, as is what fills these
volatile uint8_t serialRing[0x10000];
volatile uint32_t serialIn = 0, serialTick = 0;
}

namespace hw {
namespace {
// The palette and then the dots, as Windermere's screen wants them.
alignas(16) uint8_t shown[32 + LINE * HEIGHT];
uint32_t total = 0, last = 0;

enum { INTRSR = 0x504, INTENS = 0x508, INTENC = 0x50C, RTCINT = 1 << 10, TINT = 1 << 11, PENINT = 1 << 7 };

volatile uint8_t& etna(int r) { return *reinterpret_cast<volatile uint8_t*>(0x20000000u + uint32_t(r)); }
volatile uint8_t& port(int p) { return *reinterpret_cast<volatile uint8_t*>(0x48000000u + uint32_t(p)); }
volatile uint16_t& data() { return *reinterpret_cast<volatile uint16_t*>(0x4C000000u); }
volatile uint8_t& attribute(uint32_t a) { return *reinterpret_cast<volatile uint8_t*>(0x40000000u + a); }

void pause(uint32_t ms) { const uint32_t t = ticks(); while (ticks() - t < ms * (TIMER / 1000)) {} }
uint32_t sectors = 0;
bool serial = false, beating = false;
uint32_t serialOut = 0;
enum { SERIALINT = 1 << 13 };

bool ready(uint8_t want, uint32_t ms) {
    const uint32_t t = ticks();
    for (;;) {
        const uint8_t s = port(7);
        if (!(s & 0x80)) { if (s & 1) return false; if ((s & want) == want) return true; }
        if (ticks() - t > ms * (TIMER / 1000)) return false;
    }
}
}

uint8_t* screen = shown + 32;

void start() {
    reg(INTENC) = 0xFFFF;
    reg(0x404) = reg(0x404) | 4;                 // full speed
    memset(shown, 0, sizeof shown);
    static const uint8_t GREYS[4] = {0, 5, 10, 15};
    for (int i = 0; i < 4; i++) shown[i * 2] = GREYS[i];
    shown[1] = 0x10;                             // two bits a dot
    reg(0x210) = reinterpret_cast<uint32_t>(shown);
    reg(0x200) = reg(0x200) | 1;
    reg8(0xE0C) = reg8(0xE0C) | 0x64;            // power for the screen and the card
    reg(0x60C) = 0; reg(0x70C) = 0;              // EPOC may have left the serial ports on
    reg8(0xE18) = reg8(0xE18) & ~11;
    reg8(0xE08) = (reg8(0xE08) & ~8) | 3;
    reg(0xC20) = 0xFFFF;                         // timer 2 runs freely
    reg(0xC28) = 0xC8;
    last = reg(0xC24) & 0xFFFF;
    reg(0x418) = 1;
    reg(INTENS) = TINT;
}

uint32_t ticks() {
    const uint32_t v = reg(0xC24) & 0xFFFF;
    total += last >= v ? last - v : last + 0xFFFF - v;
    last = v;
    return total;
}

void rest() { reg(0x408) = 0; asm volatile("nop\nnop\nnop"); }
bool tick() {
    if (serial || beating) { if (!serialTick) return false; serialTick = 0; return true; }
    if (!(reg(INTRSR) & TINT)) return false;
    reg(0x418) = 0;
    return true;
}
uint32_t clock() {
    for (;;) { const uint32_t h = reg(0xD04) & 0xFFFF, l = reg(0xD00) & 0xFFFF; if ((reg(0xD04) & 0xFFFF) == h) return h << 16 | l; }
}
void setClock(uint32_t t) { reg(0xD04) = t >> 16; reg(0xD00) = t & 0xFFFF; }
bool charging() { return reg(0x400) & 0x80; }

bool penDown() { return reg(INTRSR) & PENINT; }

// The touch panel's converter, asked as EPOC asks it: once with the panel's supply on and once leaving it off.
static int panel(uint32_t ask, uint32_t then) {
    reg(0xB00) = 0x5B87;
    const uint32_t say[6] = {ask, 0, 0, then, 0, 0};
    for (uint32_t w : say) reg(0xB0C) = w;
    pause(1);
    uint32_t v[6];
    for (uint32_t& r : v) r = reg(0xB0C);
    return int((v[4] & 0x7F) << 5 | (v[5] >> 3 & 0x1F));
}

bool pen(int& x, int& y) {
    // The first of each is still settling. Of the next three, the middle one.
    auto middle = [](uint32_t ask, uint32_t then) {
        panel(ask, then);
        const int a = panel(ask, then), b = panel(ask, then), c = panel(ask, then);
        return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
    };
    x = middle(0xD300, 0xD000);
    y = middle(0x9300, 0x9000);
    return penDown();
}

void keys(uint8_t columns[8]) {
    // All of them at once first: usually nothing's down.
    reg8(0xE28) = 0;
    if (!(reg8(0xE00) & 0x7F)) { memset(columns, 0, 8); return; }
    for (int c = 0; c < 8; c++) {
        reg8(0xE28) = uint8_t(8 | c);
        for (int i = 0; i < 4; i++) { const uint8_t wait = reg8(0xE28); (void)wait; }           // for the wires to settle
        columns[c] = reg8(0xE00) & 0x7F;
    }
    reg8(0xE28) = 0;
}

bool off(uint32_t until) {
    const bool beaten = beating;
    beep(0);
    serialOff();
    beats(false);
    cardRest();
    uint8_t k[8];
    auto any = [&] { keys(k); for (uint8_t c : k) if (c) return true; return false; };
    while (any()) rest(), tick();
    const uint8_t power = reg8(0xE0C);
    reg8(0xE0C) = power & ~4;                    // the screen first
    reg(0x200) = reg(0x200) & ~1u;
    pause(20);                                   // for it to finish with the memory
    reg(INTENC) = 0xFFFF;
    reg(0xD10) = 0;
    if (until) {
        // It goes off as the clock moves on from this.
        const uint32_t t = (until > clock() + 2 ? until : clock() + 2) - 1;
        reg(0xD0C) = t >> 16; reg(0xD08) = t & 0xFFFF;
        reg(INTENS) = RTCINT;
    }
    standby();
    const bool byClock = until && reg(INTRSR) & RTCINT;
    reg(INTENC) = 0xFFFF;
    reg(0xD10) = 0;
    reg(0x41C) = 0;
    reg(INTENS) = TINT;
    reg(0x200) = reg(0x200) | 1;
    reg8(0xE0C) = power;
    last = reg(0xC24) & 0xFFFF;
    while (any()) rest(), tick();                // the key that woke it isn't for DOS
    if (sectors) cardStart();
    beats(beaten);
    return byClock;
}

void beep(uint32_t hertz) {
    if (hertz < 20 || hertz > 12000) { reg(0xC40) = 0; reg(0xC08) = 0; return; }
    reg(0xC00) = TIMER / 2 / hertz;
    reg(0xC08) = 0xC8;
    reg(0xC40) = 2;
}

// ------------------------------------------------------------ the serial port with the cable, as EPOC uses it

static void letIn(bool yes) {
    uint32_t v;
    asm volatile("mrs %0, cpsr" : "=r"(v));
    v = yes ? v & ~0x80u : v | 0x80;
    asm volatile("msr cpsr_c, %0" : : "r"(v) : "memory");
}

void serialOn(uint32_t baud) {
    serialOff();
    // Port C: 8 is power for the cable's chip, and 1 and 2 are RTS and DTR, which are low for yes. They're outputs
    // when the direction's bit is 0.
    reg8(0xE18) = reg8(0xE18) & ~11;
    reg8(0xE08) = (reg8(0xE08) & ~3) | 8;
    reg(0x70C) = 0;
    reg(0x708) = 7372800 / 16 / baud - 1;
    reg(0x704) = 0x70;                           // eight bits, and its queue of sixteen
    reg(0x714) = 0;
    reg(0x70C) = 1;
    serialIn = serialOut = 0;
    if (!beating) serialTick = 0;
    serial = true;
    reg(0x718) = 1;
    reg(INTENS) = SERIALINT;
    letIn(true);
}

void beats(bool on) { if (on == beating) return; beating = on; serialTick = 0; letIn(on || serial); }

void serialOff() {
    if (!serial) return;
    letIn(beating);
    reg(INTENC) = SERIALINT;
    reg(0x718) = 0;
    reg(0x70C) = 0;
    reg8(0xE08) = (reg8(0xE08) & ~8) | 3;
    serial = false;
}

bool serialLive() { return serial; }
uint32_t serialWaiting() { return (serialIn - serialOut) & 0xFFFF; }
void serialBaud(uint32_t baud) { if (serial && baud) { while (reg(0x710) & 8) {} reg(0x708) = 7372800 / 16 / baud - 1; } }
int serialLines() { const uint32_t f = reg(0x710); return serial ? int((f & 1 ? 0 : 1) | (f & 2 ? 2 : 0) | (f & 4 ? 0 : 4)) : 0; }

int serialRead() {
    if (serialOut == serialIn) return -1;
    const uint8_t b = serialRing[serialOut];
    serialOut = (serialOut + 1) & 0xFFFF;
    // Whoever's reading may be slow: with the ring mostly full, the other end is asked to wait.
    if (const uint32_t n = serialWaiting(); n > 48000 && !(reg8(0xE08) & 1)) reg8(0xE08) = reg8(0xE08) | 1;
    else if (n < 16000 && reg8(0xE08) & 1) reg8(0xE08) = reg8(0xE08) & ~1;
    return b;
}

void serialWrite(const uint8_t* p, uint32_t n) {
    if (!serial) return;
    while (n--) {
        for (const uint32_t t = ticks(); reg(0x710) & 0x20;) if (ticks() - t > TIMER / 4) return;
        reg(0x700) = *p++;
    }
    for (const uint32_t t = ticks(); reg(0x710) & 8;) if (ticks() - t > TIMER / 4) return;
}

// ------------------------------------------------------------ the CompactFlash card, as EPOC starts it

bool cardThere() { return !(etna(9) & 3); }

bool cardStart() {
    sectors = 0;
    etna(15) = 0x10; etna(12) = 0x80; etna(8) = 0x3F; etna(7) = 0;
    if (etna(9) & 3) return false;               // nothing in the slot
    reg8(0xE04) = reg8(0xE04) & 0x7F;            // power
    pause(20);
    etna(11) = 1; etna(11) = 3; pause(1); etna(11) = 1;          // reset
    pause(20);
    for (uint32_t t = ticks(); !(etna(9) & 0x80);) if (ticks() - t > TIMER * 2) return false;
    etna(13) = 0x68; etna(11) = 0x61;
    attribute(0x200) = 0x41;                     // sixteen ports
    etna(11) = 0x41;
    pause(2);
    port(14) = 2;                                // no interrupts: we wait for it
    port(6) = 0xE0;
    if (!ready(0x40, 3000)) return false;
    port(7) = 0xEC;
    if (!ready(0x48, 1000)) return false;
    uint16_t id[256];
    for (uint16_t& w : id) w = data();
    sectors = id[60] | uint32_t(id[61]) << 16;
    return sectors != 0;
}

uint32_t cardSectors() { return sectors; }

bool cardSector(uint32_t n, uint8_t* p, bool write) {
    if (n >= sectors || !ready(0x40, 1000)) return false;
    port(2) = 1;
    port(3) = uint8_t(n); port(4) = uint8_t(n >> 8); port(5) = uint8_t(n >> 16);
    port(6) = uint8_t(0xE0 | (n >> 24 & 15));
    port(7) = write ? 0x30 : 0x20;
    if (!ready(0x48, 3000)) return false;
    if (write) {
        for (int i = 0; i < 512; i += 2) data() = uint16_t(p[i] | p[i + 1] << 8);
        return ready(0x40, 3000);
    }
    for (int i = 0; i < 512; i += 2) { const uint16_t v = data(); p[i] = uint8_t(v); p[i + 1] = uint8_t(v >> 8); }
    return true;
}

void cardRest() { if (sectors && ready(0x40, 100)) port(7) = 0xE0; }
}
