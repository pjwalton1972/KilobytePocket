// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The 200LX's hardware. The interrupt controller and timer come from Kilobyte's PC.
#include "lx200.h"
#include "bios_image.inc"
#include "font8x8.inc"
#include <algorithm>
#include <cstring>

Lx200::Lx200() : cpu(this) {
    cpu.i186 = true;
    cpu.wordPenalty = 0;                             // a 16-bit bus
    memset(space, 0xFF, sizeof space);
    memset(rom, 0, sizeof rom);
#ifdef I8088_FLAT
    flat = space;
#endif
    for (const BiosRun& r : BIOS_RUNS) memcpy(rom + r.at, r.data, r.len);
    memcpy(rom + 0xFA6E, FONT8, 1024);
    memcpy(rom + 0xE000, FONT8 + 1024, 1024);
    reset();
}

void Lx200::reset() {
    memset(ram, 0, sizeof ram);
    memset(vram, 0, sizeof vram);
    pic = Pic{}; pic.imr = 0xFF;
    for (auto& p : pit) { p = Pit{}; p.gate = p.out = true; }
    pit[2].gate = false;
    pitFrac = 0;
    portB = 0; kbLatch = 0; kbFull = false; kbGap = 0;
    kbQueue.clear();
    shiftHeld[0] = shiftHeld[1] = false;
    crtcIndex = 0; memset(crtc, 0, sizeof crtc);
    cgaMode = cgaColour = 0;
    frames = 0; frameCycles = 0; now = 0; waitUntil = -1;
    diskStatus = 0; cardChanged = false;
    booting = true; waited = asked = false; askedFor = 0;
    com.reset();
    net.hangUp(); memset(handles, 0, sizeof handles); packetFor = -1;
    cpu.reset();
    render();
}

uint8_t Lx200::read(uint32_t a) {
    if (a < 0xA0000) return ram[a];
    if (a >= 0xF0000) return rom[a & 0xFFFF];
    if (a >= 0xB8000 && a < 0xC0000) return vram[a & 0x3FFF];
    return 0xFF;
}

void Lx200::write(uint32_t a, uint8_t v) {
    if (a < 0xA0000) ram[a] = v;
    else if (a >= 0xB8000 && a < 0xC0000) vram[a & 0x3FFF] = v;
}

// ------------------------------------------------------------ interrupts and timer

void Lx200::irq(int n, bool on) {
    const uint8_t bit = uint8_t(1 << n);
    if (on && !(pic.lines & bit)) pic.irr |= bit;    // edge triggered
    if (on) pic.lines |= bit; else pic.lines &= uint8_t(~bit);
    noticed();
}

bool Lx200::intr() {
    const uint8_t want = pic.irr & uint8_t(~pic.imr);
    if (!want) return false;
    const int first = want & -want;
    return !(pic.isr & (first | (first - 1)));       // unless as urgent a one is being served
}

uint8_t Lx200::inta() {
    const uint8_t want = pic.irr & uint8_t(~pic.imr);
    for (int i = 0; i < 8; i++) if (want & (1 << i)) {
        pic.irr &= uint8_t(~(1 << i));
        pic.isr |= uint8_t(1 << i);
        noticed();
        return uint8_t(pic.vector + i);
    }
    return uint8_t(pic.vector + 7);
}

void Lx200::pitOut(int ch, bool v) {
    if (pit[ch].out == v) return;
    pit[ch].out = v;
    if (ch == 0) irq(0, v);
}

void Lx200::pitWrite(int port, uint8_t v) {
    if (port == 3) {
        const int ch = v >> 6;
        if (ch == 3) return;
        Pit& p = pit[ch];
        const int rw = (v >> 4) & 3;
        if (!rw) {
            if (!p.latched) { p.latch = p.count; p.latched = true; p.readHigh = false; }
            return;
        }
        p.rw = uint8_t(rw);
        p.mode = uint8_t((v >> 1) & 7);
        if (p.mode > 5) p.mode -= 4;
        p.high = p.readHigh = p.latched = p.on = false;
        pitOut(ch, p.mode != 0);
        return;
    }
    Pit& p = pit[port];
    if (p.rw == 1) p.reload = v;
    else if (p.rw == 2) p.reload = uint16_t(v << 8);
    else if (!p.high) { p.low = v; p.high = true; if (!p.mode) pitOut(port, false); return; }
    else { p.reload = uint16_t(p.low | v << 8); p.high = false; }
    if (p.mode == 0 || p.mode == 4 || !p.on) {
        p.count = p.mode == 3 ? p.reload & 0xFFFE : p.reload;
        p.on = true;
        if (p.mode == 0) pitOut(port, false);
        if (p.mode == 2 || p.mode == 3) pitOut(port, true);
    }
}

uint8_t Lx200::pitRead(int port) {
    if (port == 3) return 0xFF;
    Pit& p = pit[port];
    const uint16_t v = p.latched ? p.latch : p.count;
    if (p.rw == 1) { p.latched = false; return uint8_t(v); }
    if (p.rw == 2) { p.latched = false; return uint8_t(v >> 8); }
    p.readHigh = !p.readHigh;
    if (p.readHigh) return uint8_t(v);
    p.latched = false;
    return uint8_t(v >> 8);
}

void Lx200::pitTick(int ch, int n) {
    Pit& p = pit[ch];
    if (!p.on || n <= 0) return;
    if (!p.gate && p.mode != 1 && p.mode != 5) { if (p.mode == 2 || p.mode == 3) pitOut(ch, true); return; }
    const int period = p.reload ? p.reload : 0x10000;
    int c = p.count ? p.count : 0x10000;
    if (p.mode == 2) {
        while (n >= c) { n -= c; pitOut(ch, false); pitOut(ch, true); c = period; }
        p.count = uint16_t(c - n);
    } else if (p.mode == 3) {
        n *= 2;
        while (n >= c) {
            n -= c;
            pitOut(ch, !p.out);
            c = period & 1 ? (p.out ? period + 1 : period - 1) : period;
            if (c <= 0) c = 2;
        }
        p.count = uint16_t(c - n);
    } else {
        if (n >= c) {
            if (p.mode >= 4) pitOut(ch, false);
            pitOut(ch, true);
        }
        p.count = uint16_t(c - n);
    }
}

// ------------------------------------------------------------ keyboard

namespace {
// The US keyboard's characters by scan code: plain and shifted.
const char PLAIN[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
const char SHIFTED[] = "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
}

void Lx200::key(int code, bool down) {
    code &= 0x7F;                                    // the cursor keys are the keypad's, as on an XT
    if (!code) return;
    if (code == 0x2A) shiftHeld[0] = down;
    if (code == 0x36) shiftHeld[1] = down;
    if (kbQueue.size() < 256) kbQueue.push_back(uint8_t(down ? code : code | 0x80));
}

void Lx200::type(char c) {
    if (c == '\n') c = '\r';
    int code = 0;
    bool shift = false;
    for (int i = 1; i < 0x3A && !code; i++) {
        if (PLAIN[i] && PLAIN[i] == c) code = i;
        else if (SHIFTED[i] && SHIFTED[i] == c) { code = i; shift = true; }
    }
    if (!code || kbQueue.size() > 240) return;
    const bool held = shiftHeld[0] || shiftHeld[1];
    auto send = [&](int b) { kbQueue.push_back(uint8_t(b)); };
    if (shift && !held) send(0x2A);
    if (!shift && held) { if (shiftHeld[0]) send(0xAA); if (shiftHeld[1]) send(0xB6); }
    send(code); send(code | 0x80);
    if (shift && !held) send(0xAA);
    if (!shift && held) { if (shiftHeld[0]) send(0x2A); if (shiftHeld[1]) send(0x36); }
}

// ------------------------------------------------------------ ports

uint8_t Lx200::in(uint16_t port) {
    if ((port & 0xFFF8) == 0x3F8) { const uint8_t v = com.in(port & 7); ports(now); return v; }
    switch (port) {
        case 0x20: return pic.readIsr ? pic.isr : pic.irr;
        case 0x21: return pic.imr;
        case 0x40: case 0x41: case 0x42: case 0x43: return pitRead(port & 3);
        case 0x60: return kbLatch;
        case 0x61: return portB;
        case 0x62: return uint8_t((pit[2].out ? 0x20 : 0) | ((portB & 8) ? 0x2 : 0xD));
        case 0x3D1: case 0x3D3: case 0x3D5: case 0x3D7:
            return crtcIndex >= 12 && crtcIndex < 18 ? crtc[crtcIndex] : 0xFF;
        case 0x3DA: {
            // The LCD is always readable, but programs wait for a CRT's rhythm.
            const int64_t line = frameCycles * 262 * FPS / CLOCK, into = frameCycles * 262 * FPS % CLOCK;
            const bool blank = line >= 200 || into > CLOCK / 10 * 7;
            return uint8_t(0xF0 | (blank ? 1 : 0) | (line >= 224 && line < 240 ? 8 : 0));
        }
    }
    return 0xFF;
}

void Lx200::picWrite(uint16_t port, uint8_t v) {
    switch (port) {
        case 0x20:
            if (v & 0x10) { pic.icw1 = v; pic.step = 1; pic.imr = pic.isr = pic.irr = pic.readIsr = 0; }
            else if (v & 8) { if (v & 2) pic.readIsr = v & 1; }
            else if ((v >> 5) == 1 || (v >> 5) == 5) pic.isr &= uint8_t(pic.isr - 1);     // the most urgent one is done
            else if ((v >> 5) == 3 || (v >> 5) == 7) pic.isr &= uint8_t(~(1 << (v & 7)));
            return;
        case 0x21:
            if (pic.step == 1) { pic.vector = v & 0xF8; pic.step = pic.icw1 & 2 ? (pic.icw1 & 1 ? 3 : 0) : 2; }
            else if (pic.step == 2) pic.step = pic.icw1 & 1 ? 3 : 0;
            else if (pic.step == 3) pic.step = 0;
            else pic.imr = v;
            return;
    }
}

void Lx200::out(uint16_t port, uint8_t v) {
    if (port >= 0xE0 && port <= 0xEF) { if (cpu.sr[I8088::CS] == 0xF000) service(port - 0xE0); return; }
    if (port == 0x20 || port == 0x21) { picWrite(port, v); noticed(); return; }
    if ((port & 0xFFF8) == 0x3F8) { if (net.active() && (port & 7) == 4 && (v & 1)) { net.hangUp(); } com.out(port & 7, v); ports(now); return; }        // a program wants the port itself
    switch (port) {
        case 0x40: case 0x41: case 0x42: case 0x43: pitWrite(port & 3, v); return;
        case 0x61:
            if ((v & 0x80) && !(portB & 0x80)) { kbFull = false; irq(1, false); }
            portB = v;
            pit[2].gate = v & 1;
            return;
        case 0x3D0: case 0x3D2: case 0x3D4: case 0x3D6: crtcIndex = v & 0x1F; return;
        case 0x3D1: case 0x3D3: case 0x3D5: case 0x3D7: if (crtcIndex < 18) crtc[crtcIndex] = v; return;
        case 0x3D8: cgaMode = v; return;
        case 0x3D9: cgaColour = v; return;
    }
}

// ------------------------------------------------------------ running

void Lx200::devices(int cycles) {
    now += cycles;
    frameCycles += cycles;
    pitFrac += int64_t(cycles) * PIT_CLOCK;
    if (pitFrac >= CLOCK) {
        const int n = int(pitFrac / CLOCK);
        pitFrac -= int64_t(n) * CLOCK;
        for (int i = 0; i < 3; i++) pitTick(i, n);
    }
    ports(now);
    if (kbGap > 0) kbGap -= cycles;
    else if (!kbFull && !kbQueue.empty() && !(portB & 0x80)) {
        kbLatch = kbQueue.front();
        kbQueue.erase(kbQueue.begin());
        kbFull = true;
        kbGap = CLOCK / 500;
        irq(1, true);
    } else if (kbFull && kbGap > -CLOCK / 20) {
        // a program that never answers the keyboard mustn't block it for good
        kbGap -= cycles;
        if (kbGap <= -CLOCK / 20) { kbFull = false; kbGap = 0; irq(1, false); }
    }
    const double speaker = (portB & 2) && pit[2].out ? 1 : 0;
    static constexpr double PER = double(CLOCK) / RATE;
    level += speaker * cycles;
    sampleAt += cycles;
    while (sampleAt >= PER) {
        const double over = sampleAt - PER, x = (level - speaker * over) / PER;
        level = speaker * over;
        sampleAt = over;
        dcOut = x - dcIn + 0.995 * dcOut;
        dcIn = x;
        if (sound) sound->push_back(int16_t(std::clamp(dcOut * 9000, -32000.0, 32000.0)));
    }
}

void Lx200::runFrame(std::vector<int16_t>& audio) {
    if (cable) cable->frame(uint64_t(now / (CLOCK / 1000)));
    // Until a program first waits for a key, start-up runs flat out and silently.
    const int times = booting ? 20 : 1;
    for (int k = 0; k < times; k++) {
        const bool last = !booting || k == times - 1;
        sound = last ? &audio : nullptr;
        const int fast = booting ? 1 : speed;
        int part = 0;
        while (frameCycles < CLOCK / FPS) {
            part += cpu.halted ? cpu.step() * fast : cpu.step();
            if (part < fast) continue;
            devices(part / fast);
            part %= fast;
        }
        frameCycles -= CLOCK / FPS;
        frames++;
        askedFor = asked ? askedFor + 1 : 0;
        asked = false;
        if (booting && (waited || askedFor > 90 || frames > 60 * 60)) booting = false;
        if (last) break;
    }
    sound = nullptr;
    render();
}

// ------------------------------------------------------------ the LCD

void Lx200::render() {
    // The 16 CGA colours in the LCD's four shades. Black is the clear LCD and white the
    // darkest, as on the real one, so ordinary DOS text is dark on light.
    static const uint8_t SHADE[16] = {0, 1, 2, 2, 1, 2, 2, 3, 1, 2, 3, 3, 2, 3, 3, 3};
    if (!(cgaMode & 8)) { std::fill(fb, fb + WIDTH * HEIGHT, shades[0]); return; }
    const int columns = cgaMode & 1 ? 80 : 40;
    const unsigned start = unsigned(crtc[12] << 8 | crtc[13]);
    if (cgaMode & 2) {
        for (int y = 0; y < HEIGHT; y++) {
            uint32_t* o = fb + y * WIDTH;
            const unsigned base = start * 2 + unsigned(y / 2) * 80;
            for (int x = 0; x < 80; x++) {
                const uint8_t b = vram[((base + unsigned(x)) & 0x1FFF) | (y & 1 ? 0x2000u : 0u)];
                if (cgaMode & 0x10) for (int i = 7; i >= 0; i--) *o++ = shades[b >> i & 1 ? 3 : 0];
                else for (int i = 6; i >= 0; i -= 2) { const uint32_t c = shades[b >> i & 3]; *o++ = c; *o++ = c; }
            }
        }
        return;
    }
    const int wide = columns == 80 ? 1 : 2;
    const unsigned cursor = unsigned(crtc[14] << 8 | crtc[15]);
    const int from = crtc[10] & 31, to = crtc[11] & 31;
    const bool cursorOn = (crtc[10] & 0x60) != 0x20 && frames / 16 % 2 == 0;
    const bool blinkOff = frames / 32 % 2;
    for (int row = 0; row < 25; row++) for (int col = 0; col < columns; col++) {
        const unsigned at = start + unsigned(row * columns + col);
        const uint8_t c = vram[at * 2 & 0x3FFF], a = vram[(at * 2 + 1) & 0x3FFF];
        int fg = a & 15, bg = a >> 4;
        if (cgaMode & 0x20) bg &= 7;
        int f = SHADE[fg], b = SHADE[bg];
        if (f == b && fg != bg) f = b >= 2 ? 0 : 3;  // different colours must stay readable
        if ((cgaMode & 0x20) && (a & 0x80) && blinkOff) f = b;
        for (int y = 0; y < 8; y++) {
            uint8_t bits = FONT8[c * 8 + y];
            if (cursorOn && at == cursor && y >= from && y <= to) bits = 0xFF;
            uint32_t* o = fb + (row * 8 + y) * WIDTH + col * 8 * wide;
            for (int i = 7; i >= 0; i--) for (int k = 0; k < wide; k++) *o++ = shades[bits >> i & 1 ? f : b];
        }
    }
}

bool Lx200::cursor(int& x, int& y) const {
    if ((cgaMode & 2) || (crtc[10] & 0x60) == 0x20) return false;
    const int columns = cgaMode & 1 ? 80 : 40, at = ((crtc[14] << 8 | crtc[15]) - (crtc[12] << 8 | crtc[13])) & 0x3FFF;
    if (at >= columns * 25) return false;
    x = at % columns * (columns == 80 ? 8 : 16); y = at / columns * 8;
    return true;
}

std::string Lx200::text() const {
    std::string s;
    const int columns = cgaMode & 1 ? 80 : 40;
    const unsigned start = unsigned(crtc[12] << 8 | crtc[13]);
    for (int row = 0; row < 25; row++) {
        std::string l;
        for (int c = 0; c < columns; c++) { const uint8_t ch = vram[(start + unsigned(row * columns + c)) * 2 & 0x3FFF]; l += ch >= 32 && ch < 127 ? char(ch) : ch ? '#' : ' '; }
        l.erase(l.find_last_not_of(' ') + 1);
        s += l + "\n";
    }
    return s;
}
