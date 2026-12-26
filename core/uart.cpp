// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "uart.h"

void Uart::reset() {
    ier = lcr = mcr = scratch = fcr = 0;
    divisor = 96; count = from = 0; sent = false; next = 0;
    tell();
    msr = 0; lines(); msr &= 0xF0;
}

void Uart::tell() { if (cable) { cable->setBaud(uint32_t(CLOCK / 16 / (divisor ? divisor : 1))); cable->setLines(!(mcr & 16) && mcr & 1, !(mcr & 16) && mcr & 2); } }

uint8_t Uart::source() const {
    if ((ier & 1) && count) return count >= ((fcr & 1) ? (fcr >> 6 == 3 ? 14 : fcr >> 6 == 2 ? 8 : fcr >> 6 == 1 ? 4 : 1) : 1) ? 4 : 12;
    if ((ier & 2) && sent) return 2;
    if ((ier & 8) && (msr & 15)) return 0;
    return 1;
}

void Uart::lines() {
    uint8_t v;
    if (mcr & 16) v = uint8_t((mcr & 2 ? 0x10 : 0) | (mcr & 1 ? 0x20 : 0) | (mcr & 4 ? 0x40 : 0) | (mcr & 8 ? 0x80 : 0));
    else { const int l = cable ? cable->lines() : 0; v = uint8_t((l & SerialPlug::CTS ? 0x10 : 0) | (l & SerialPlug::DSR ? 0x20 : 0) | (l & SerialPlug::DCD ? 0x80 : 0)); }
    const uint8_t was = msr & 0xF0;
    msr = uint8_t(v | (msr & 15) | (((v ^ was) >> 4) & 11) | (was & ~v & 0x40 ? 4 : 0));
}

uint8_t Uart::in(int r) {
    switch (r) {
        case 0:
            if (lcr & 0x80) return uint8_t(divisor);
            if (count) { const uint8_t b = queue[from]; from = (from + 1) & 15; count--; return b; }
            return 0;
        case 1: return lcr & 0x80 ? uint8_t(divisor >> 8) : ier;
        case 2: { const uint8_t s = source(); if (s == 2) sent = false; return uint8_t(s | (fcr & 1 ? 0xC0 : 0)); }
        case 3: return lcr;
        case 4: return mcr;
        case 5: return uint8_t(0x60 | (count ? 1 : 0));
        case 6: { lines(); const uint8_t v = msr; msr &= 0xF0; return v; }
        default: return scratch;
    }
}

void Uart::out(int r, uint8_t v) {
    switch (r) {
        case 0:
            if (lcr & 0x80) { divisor = uint16_t((divisor & 0xFF00) | v); return; }
            if (mcr & 16) receive(v); else if (cable) cable->take(v);
            sent = true;
            return;
        case 1:
            if (lcr & 0x80) { divisor = uint16_t((divisor & 0xFF) | v << 8); return; }
            if ((v & 2) && !(ier & 2)) sent = true;
            ier = v & 15;
            return;
        case 2:
            if ((v ^ fcr) & 1 || v & 2) count = 0;
            fcr = v & 1 ? v & 0xC9 : 0;
            return;
        case 3: { const bool set = lcr & 0x80 && !(v & 0x80); lcr = v; if (set) tell(); return; }
        case 4: mcr = v & 31; tell(); lines(); return;
        case 6: return;
        default: if (r == 7) scratch = v;
    }
}

void Uart::poll(int64_t t) {
    now = t;
    if (next > now + rate) next = now;
    if (!cable) return;
    // The next lot, once these have been read; and no faster than they'd come down a wire.
    if (!count && now >= next && !(mcr & 16) && cable->ready()) {
        const int room = fcr & 1 ? 16 : 1;
        while (count < room && cable->ready()) receive(cable->give());
        next = now + int64_t(rate) * 10 * 16 * (divisor ? divisor : 1) / CLOCK * count;
    }
    if (ier & 8) lines();
}
