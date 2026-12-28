// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "machine.h"
#include <algorithm>
#include <cstring>

extern "C" { extern uint8_t beebOs[]; extern const uint8_t beebBasic[], beebDfs[]; }       // roms.S

namespace beeb {
namespace {
// Where the OS goes round and round until a key's pressed (BIT &FF), and until the next vertical sync for *FX 19 (CMP &240). Each is
// marked with an instruction that there isn't, so that the Psion can rest, and is done here instead.
constexpr uint16_t KEY_WAIT = 0xDEE6, SYNC_WAIT = 0xE9BB;
}
extern "C" uint8_t beebRead(Cpu* c, uint32_t a) { return static_cast<Machine*>(c->owner)->outside(a); }
extern "C" void beebWrite(Cpu* c, uint32_t a, uint8_t v) { static_cast<Machine*>(c->owner)->outside(a, v); }

// ------------------------------------------------------------ the 6522

void Via::upTo(uint32_t now) {
    const int32_t n = int32_t((now >> 1) - at);
    if (n <= 0) return;
    at = now >> 1;
    t1 -= n;
    while (t1 < 0) {
        if (armed1) { ifr |= 0x40; if (!(acr & 0x40)) armed1 = false; }
        t1 += acr & 0x40 ? latch + 2 : 0x10000;
    }
    if (acr & 0x20) return;
    t2 -= n;
    while (t2 < 0) { if (armed2) { ifr |= 0x20; armed2 = false; } t2 += 0x10000; }
}
uint32_t Via::due(uint32_t now) const {
    int32_t n = 0x20000000;
    if (armed1 && ier & 0x40 && !(ifr & 0x40)) n = t1 + 1;
    if (armed2 && ier & 0x20 && !(ifr & 0x20) && !(acr & 0x20)) n = std::min(n, t2 + 1);
    return n == 0x20000000 ? now + 0x40000000 : (at + uint32_t(n)) << 1;
}
uint8_t Via::read(int r) {
    switch (r) {
        case 0: ifr &= (pcr & 0xA0) == 0x20 ? 0xEF : 0xE7; return uint8_t((orb & ddrb) | (inB & ~ddrb));
        case 1: ifr &= (pcr & 0x0A) == 2 ? 0xFD : 0xFC; [[fallthrough]];
        case 15: return uint8_t((ora & ddra) | (inA & ~ddra));
        case 2: return ddrb;
        case 3: return ddra;
        case 4: ifr &= 0xBF; return uint8_t(t1);
        case 5: return uint8_t(t1 >> 8);
        case 6: return uint8_t(latch);
        case 7: return uint8_t(latch >> 8);
        case 8: ifr &= 0xDF; return uint8_t(t2);
        case 9: return uint8_t(t2 >> 8);
        case 10: ifr &= 0xFB; return sr;
        case 11: return acr;
        case 12: return pcr;
        case 13: return uint8_t(ifr | (asking() ? 0x80 : 0));
        default: return ier | 0x80;
    }
}
void Via::write(int r, uint8_t v) {
    switch (r) {
        case 0: orb = v; ifr &= (pcr & 0xA0) == 0x20 ? 0xEF : 0xE7; break;
        case 1: ifr &= (pcr & 0x0A) == 2 ? 0xFD : 0xFC; [[fallthrough]];
        case 15: ora = v; break;
        case 2: ddrb = v; break;
        case 3: ddra = v; break;
        case 4: case 6: latch = uint16_t((latch & 0xFF00) | v); break;
        case 5: latch = uint16_t((latch & 0xFF) | v << 8); t1 = latch; ifr &= 0xBF; armed1 = true; break;
        case 7: latch = uint16_t((latch & 0xFF) | v << 8); ifr &= 0xBF; break;
        case 8: low = v; break;
        case 9: t2 = v << 8 | low; ifr &= 0xDF; armed2 = true; break;
        case 10: sr = v; ifr &= 0xFB; break;
        case 11: acr = v; break;
        case 12: pcr = v; break;
        case 13: ifr &= uint8_t(~(v & 0x7F)); break;
        case 14: if (v & 0x80) ier |= v & 0x7F; else ier &= uint8_t(~v); break;
    }
}

// ------------------------------------------------------------ all of it

Machine::Machine() {
    memset(nothing, 0xFF, sizeof nothing);
    for (auto& r : rom) r = nothing;
    rom[15] = beebBasic; rom[14] = beebDfs;
    cpu.mem = memory; cpu.touched = touched; cpu.owner = this;
    cpu.seg[0] = cpu.seg[1] = memory; cpu.seg[3] = reinterpret_cast<const uint8_t*>(uintptr_t(beebOs) - 0xC000);
    beebOs[KEY_WAIT - 0xC000] = beebOs[SYNC_WAIT - 0xC000] = 0x02;
    powerOn();
}
void Machine::powerOn() {
    memset(memory, 0, sizeof memory);
    allUp();
    deadline = 0; cpu.left = 0;
    for (uint32_t& d : due) d = NEVER;
    system.reset(0); user.reset(0);
    system.ier = user.ier = 0;
    latch = 255;
    memset(crtc, 0, sizeof crtc); crtc[0] = 127; crtc[4] = 38; crtc[9] = 7;
    crtcAt = 0; look = Look();
    sound = {};
    status = track = data = command = 0; sector = 1; phase = 0; finished = wants = motor = false; first = true;
    row = scan = adjust = 0; address = 0; displayed = synced = false;
    lineAt = syncAt = fieldAt = 0;
    drawing.begin(look); shown.begin(look);
    adcStatus = 0x40;
    slowBus();
    breakKey();
    whenRowEnds();
}
void Machine::breakKey() {
    bank = 0; cpu.seg[2] = rom[0] - 0x8000;
    cpu.a = cpu.x = cpu.y = 0; cpu.s = 0xFDu << 24; cpu.setFlags(4);
    cpu.irq = 0; nmiWas = nmi = still = false;
    cpu.go(uint16_t(beebOs[0x3FFC] | beebOs[0x3FFD] << 8));
}

void Machine::soonest() {
    const uint32_t n = now();
    int32_t least = 0x20000000;
    for (uint32_t d : due) least = std::min(least, int32_t(d - n));
    if ((cpu.irq && !(cpu.di & 4)) || nmi) least = std::min<int32_t>(least, -1);
    deadline = n + uint32_t(least); cpu.left = least;
}
void Machine::askOrNot() {
    cpu.irq = system.asking() || user.asking();
    const bool n = finished || wants;
    if (n && !nmiWas) nmi = true;
    nmiWas = n;
}
void Machine::perhapsSooner(uint32_t was) {
    const uint32_t asked = cpu.irq;
    askOrNot();
    if (nmi || (cpu.irq && !asked) || std::min(due[SYSTEM] - deadline + NEVER, due[USER] - deadline + NEVER) < was) soonest();
}
void Machine::happen(int e) {
    const uint32_t n = now();
    switch (e) {
        case SYSTEM: system.upTo(n); due[SYSTEM] = system.due(n); break;
        case USER: user.upTo(n); due[USER] = user.due(n); break;
        case ROW: rowEnds(); break;
        case SYNC_ENDS: system.upTo(n); system.setCA1(false); due[SYNC_ENDS] = n + NEVER; break;
        case ADC: adcStatus = uint8_t((adcStatus & 15) | 0x60); system.upTo(n); system.setCB1(false); due[ADC] = n + NEVER; break;       // (nothing's plugged in, so it's in the middle)
        case DISC: due[DISC] = n + NEVER; discGoesOn(); break;
        case MOTOR: due[MOTOR] = n + NEVER; motor = false; break;
    }
}
bool Machine::resting() {
    if (*cpu.pc != 0x02) return false;
    const uint16_t at = cpu.where();
    const uint8_t p = cpu.flags();
    bool on;
    if (at == KEY_WAIT) {
        const uint8_t v = memory[0xFF], a = uint8_t(cpu.a >> 24);
        cpu.setFlags(uint8_t((p & 0x3D) | (v & 0xC0) | (a & v ? 0 : 2)));
        cpu.pc += 2; cpu.left -= 3;
        on = !(v & 0x80);
    } else if (at == SYNC_WAIT) {
        const uint8_t v = memory[0x240], a = uint8_t(cpu.a >> 24), d = uint8_t(a - v);
        cpu.setFlags(uint8_t((p & 0x7C) | (d & 0x80) | (d ? 0 : 2) | (a >= v)));
        cpu.pc += 3; cpu.left -= 4;
        on = !d;
    } else return false;
    still = on;                                      // nothing will change until something happens
    return true;
}
void Machine::field() {
    synced = false;
    const uint32_t began = now();
    while (!synced && now() - began < 45000) {
        soonest();
        if (still) cpu.left = std::min<int32_t>(cpu.left, 0);
        else if (cpu.left >= 0 && beebRun(&cpu) && !resting()) cpu.step();
        const uint32_t n = now();
        for (int e = 0; e < EVENTS; e++) if (int32_t(due[e] - n) <= 0) happen(e);
        // Nothing's put off for so long that it would look like it had been.
        for (uint32_t& d : due) if (int32_t(d - n) > int32_t(NEVER) / 2) d = n + NEVER;
        askOrNot();
        if (nmi || cpu.irq) still = false;
        if (nmi) { nmi = false; cpu.interrupt(0xFFFA); } else if (cpu.irq && !(cpu.di & 4)) cpu.interrupt(0xFFFE);
    }
    fields++;
    if (!synced) { shown = drawing; drawing.begin(look); syncAt = now(); }
}

// ------------------------------------------------------------ what's at FC00 to FEFF

uint8_t Machine::outside(uint32_t a) {
    // The slower things make it wait for their own clock.
    if (a < 0xFE00 || ((a >> 5 & 7) != 1 && (a >> 5 & 7) != 7)) cpu.left -= 1 + int(now() & 1);
    if (a < 0xFE00) return 0xFF;
    uint8_t v = 0xFE;
    const uint32_t was = std::min(due[SYSTEM] - deadline + NEVER, due[USER] - deadline + NEVER);
    switch (a >> 5 & 7) {
        case 0:
            if (a < 0xFE08) v = a & 1 && crtcAt >= 14 && crtcAt <= 17 ? crtc[crtcAt] : 0;
            else if (a < 0xFE10) v = a & 1 ? 0 : 2;  // nothing comes from the cassette, and what's sent has gone
            break;
        case 2: system.upTo(now()); if ((a & 15) < 2 || (a & 15) == 15 || (a & 15) == 13) slowBus(); v = system.read(int(a & 15)); due[SYSTEM] = system.due(now()); break;
        case 3: user.upTo(now()); v = user.read(int(a & 15)); due[USER] = user.due(now()); break;
        case 4: if (a & 4) v = discRead(int(a & 3)); break;
        case 6: v = (a & 3) == 0 ? adcStatus : (a & 3) == 1 ? 0x80 : (a & 3) == 2 ? 0 : 0x40; break;
        default: return v;
    }
    perhapsSooner(was);
    return v;
}
void Machine::outside(uint32_t a, uint8_t v) {
    if (a < 0xFE00 || ((a >> 5 & 7) != 1 && (a >> 5 & 7) != 7)) cpu.left -= 1 + int(now() & 1);
    if (a < 0xFE00) return;
    const uint32_t was = std::min(due[SYSTEM] - deadline + NEVER, due[USER] - deadline + NEVER);
    switch (a >> 5 & 7) {
        case 0:
            if (a < 0xFE08) {
                if (!(a & 1)) { crtcAt = v & 31; return; }
                static const uint8_t MASK[16] = {255, 255, 255, 255, 127, 31, 127, 127, 0xF3, 31, 127, 31, 63, 255, 63, 255};
                if (crtcAt > 15) return;
                v &= MASK[crtcAt];
                if (crtc[crtcAt] == v) return;
                toLine();
                crtc[crtcAt] = v;
                if (crtcAt == 0 || crtcAt == 9 || crtcAt == 8) whenRowEnds();
                if (crtcAt == 6 && row == v) displayed = false;
                break;
            }
            if (a >= 0xFE10 && a < 0xFE18) serial = v;
            return;
        case 1:
            if (a & 16) { bank = v & 15; cpu.seg[2] = rom[bank] - 0x8000; if (cpu.where() >= 0x8000 && cpu.where() < 0xC000) cpu.go(cpu.where()); return; }
            if (a & 1) { const uint8_t c = (v & 15) ^ 7; if (look.palette[v >> 4] == c) return; look.palette[v >> 4] = c; }
            else { if (look.control == v) return; const bool speed = (look.control ^ v) & 16; if (speed) toLine(); look.control = v; if (speed) whenRowEnds(); }
            looksDifferent();
            break;
        case 2: system.upTo(now()); system.write(int(a & 15), v); systemWritten(int(a & 15)); due[SYSTEM] = system.due(now()); break;
        case 3: user.upTo(now()); user.write(int(a & 15), v); due[USER] = user.due(now()); break;
        case 4:
            if (a & 4) discWrite(int(a & 3), v);
            else { side = v; if (!(v & 0x20)) { status = 0; phase = 0; finished = wants = false; first = true; sector = 1; due[DISC] = now() + NEVER; } }
            break;
        case 6: if (!(a & 3)) { adcStatus = uint8_t((v & 15) | 0x80); due[ADC] = now() + (v & 8 ? 20000 : 8000); system.upTo(now()); system.setCB1(true); } break;
        case 7: return;
    }
    if ((a >> 5 & 7) == 2 || (a >> 5 & 7) == 3) perhapsSooner(was); else { askOrNot(); soonest(); }
}

// ------------------------------------------------------------ the keyboard, and what shares its wires

void Machine::systemWritten(int r) {
    if (r == 0 || r == 2) {
        const uint8_t b = uint8_t((system.orb & system.ddrb) | ~system.ddrb), was = latch;
        if (b & 8) latch |= uint8_t(1 << (b & 7)); else latch &= uint8_t(~(1 << (b & 7)));
        slowBus();
        if (was & 1 && !(latch & 1)) soundWrite(system.inA);
        drawing.wrap = latch >> 4 & 3;
    } else if (r == 1 || r == 3 || r == 15) slowBus();
}
void Machine::slowBus() {
    uint8_t v = uint8_t((system.ora & system.ddra) | ~system.ddra);
    const int column = v & 15, row_ = v >> 4 & 7;
    const bool one = !(latch & 8);                   // it's asking about one of them
    if (one && !(column < 10 && (row_ || column < 2) && keys[row_ << 4 | column])) v &= 127;
    system.inA = v;
    system.setCA2(one ? inColumn[column] : inAll);
}
void Machine::key(int n, bool down) {
    if (n < 0 || n > 127 || (n & 15) > 9 || keys[n] == down) return;
    keys[n] = down;
    if (n >> 4) { inColumn[n & 15] = uint8_t(inColumn[n & 15] + (down ? 1 : -1)); inAll = uint8_t(inAll + (down ? 1 : -1)); }
    system.upTo(now());
    slowBus();
    askOrNot();
}
void Machine::allUp() { memset(keys, 0, sizeof keys); memset(inColumn, 0, sizeof inColumn); inAll = 0; }

bool Machine::keyFor(uint32_t c, int& key, bool& shift) {
    static const uint8_t LETTERS[26] = {0x41, 0x64, 0x52, 0x32, 0x22, 0x43, 0x53, 0x54, 0x25, 0x45, 0x46, 0x56, 0x65, 0x55, 0x36, 0x37, 0x10, 0x33, 0x51, 0x23, 0x35, 0x63, 0x21, 0x42, 0x44, 0x61};
    static const uint8_t DIGITS[10] = {0x27, 0x30, 0x31, 0x11, 0x12, 0x13, 0x34, 0x24, 0x15, 0x26};
    static const struct { uint16_t c; uint8_t key; bool shift; } MORE[] = {{' ', SPACE, false}, {'-', 0x17, false}, {'=', 0x17, true}, {'^', 0x18, false}, {'~', 0x18, true}, {'\\', 0x78, false}, {'|', 0x78, true}, {'@', 0x47, false}, {'[', 0x38, false},
        {'{', 0x38, true}, {'_', 0x28, false}, {0xA3, 0x28, true}, {':', 0x48, false}, {'*', 0x48, true}, {';', 0x57, false}, {'+', 0x57, true}, {']', 0x58, false}, {'}', 0x58, true}, {',', 0x66, false}, {'<', 0x66, true}, {'.', 0x67, false}, {'>', 0x67, true}, {'/', 0x68, false}, {'?', 0x68, true}};
    shift = c >= 'A' && c <= 'Z';
    if ((c | 32) >= 'a' && (c | 32) <= 'z') { key = LETTERS[(c | 32) - 'a']; return true; }
    if (c >= '0' && c <= '9') { key = DIGITS[c - '0']; return true; }
    if (c >= '!' && c <= ')') { key = DIGITS[c - ' ']; shift = true; return true; }
    for (auto& m : MORE) if (m.c == c) { key = m.key; shift = m.shift; return true; }
    return false;
}

// ------------------------------------------------------------ sound

void Machine::soundWrite(uint8_t v) {
    auto& s = sound;
    if (v & 0x80) s.last = v >> 4 & 7;
    const int c = s.last >> 1;
    if (s.last & 1) s.volume[c] = v & 15;
    else if (c == 3) s.noise = v & 7;
    else s.period[c] = uint16_t(v & 0x80 ? (s.period[c] & 0x3F0) | (v & 15) : (s.period[c] & 15) | (v & 63) << 4);
}
uint32_t Machine::hertz() const {
    int best = -1;
    for (int c = 0; c < 3; c++) if (sound.volume[c] < 15 && sound.period[c] > 8 && (best < 0 || sound.volume[c] < sound.volume[best])) best = c;
    if (sound.volume[3] < 15 && (best < 0 || sound.volume[3] + 3 < sound.volume[best])) return 80 + (now() >> 9 & 7) * 45;        // the nearest thing to a noise
    return best < 0 ? 0 : 125000 / sound.period[best];
}

// ------------------------------------------------------------ the 6845, a row at a time

void Machine::toLine() {
    const uint32_t l = lineLength(), n = now() - lineAt;
    const uint32_t k = n / l;
    lineAt += k * l; scan = int((uint32_t(scan) + k) & 1023);
}
void Machine::whenRowEnds() {
    const int left = adjust ? adjust : lastScan() + 1 - scan;
    due[ROW] = lineAt + uint32_t(left > 0 ? left : left + 32) * lineLength();
}
void Machine::noteRow() {
    if (!displayed || adjust || drawing.nRows == Field::ROWS) return;
    Field::Row& r = drawing.rows[drawing.nRows++];
    r.line = uint16_t((lineAt - syncAt + 64) >> 7); r.start = address; r.lines = uint8_t(lastScan() + 1); r.across = crtc[1]; r.first = 0; r.mode = crtc[8];
    const uint16_t at = uint16_t((crtc[14] << 8 | crtc[15]) & 0x3FFF);
    const int m = crtc[10] >> 5 & 3;
    r.cursor = at - address < crtc[1] && at >= address && m != 1 && crtc[8] >> 6 != 3 && (m == 0 || blinks & (m == 2 ? 8 : 16)) ? uint16_t(at - address) : uint16_t(0xFFFF);
    const bool half = (crtc[8] & 3) == 3;
    drawing.cursorTop = uint8_t((crtc[10] & 31) >> half); drawing.cursorBottom = uint8_t((crtc[11] & 31) >> half);
}
void Machine::rowBegins() {
    if (row == crtc[6]) displayed = false;
    if (row == crtc[7] && !adjust && now() - fieldAt >= 20000) {
        shown = drawing;
        shown.wrap = latch >> 4 & 3;
        syncAt = fieldAt = lineAt;
        drawing.begin(look);
        synced = true;
        system.upTo(now()); system.setCA1(true);
        due[SYNC_ENDS] = lineAt + (crtc[3] >> 4 ? uint32_t(crtc[3] >> 4) + 1 : 17) * lineLength();
        due[SYSTEM] = system.due(now());
    }
    noteRow();
    whenRowEnds();
}
void Machine::rowEnds() {
    const int lines = adjust ? adjust : std::max(1, lastScan() + 1 - scan);
    lineAt += uint32_t(lines) * lineLength();
    scan = 0;
    auto top = [&] { displayed = crtc[6] != 0; address = uint16_t((crtc[12] << 8 | crtc[13]) & 0x3FFF); };
    if (adjust) { adjust = 0; top(); }
    else {
        const int was = row;
        address = uint16_t((address + crtc[1]) & 0x3FFF);
        row = (row + 1) & 127;
        if (was == crtc[4]) { row = 0; blinks++; adjust = crtc[5]; if (!adjust) top(); }
    }
    rowBegins();
}
void Machine::looksDifferent() {
    const uint32_t l = now() - syncAt + 40;          // what's changed once a line's well under way is for the next
    const uint16_t line = uint16_t(std::min<uint32_t>(l >> 7, 1000));
    Field& f = drawing;
    if (f.changes[f.nChanges - 1].line == line || f.nChanges == Field::CHANGES) f.changes[f.nChanges - 1].look = look;
    else f.changes[f.nChanges++] = {line, look};
}

// ------------------------------------------------------------ discs: a 1770, as Acorn's own board had it

Machine::Disc* Machine::drive() { Disc* d = (side & 3) == 1 ? &discs[0] : (side & 3) == 2 ? &discs[1] : nullptr; return d && !d->data.empty() ? d : nullptr; }
int Machine::offset() const { const Disc& d = discs[(side & 3) == 2]; const int s = side >> 2 & 1, h = head[(side & 3) == 2]; return ((d.both ? h * 2 + s : h) * 10 + sector) * 256; }

uint8_t Machine::discRead(int r) {
    switch (r) {
        case 0: {
            finished = false;
            if (!first) return uint8_t((status & 0x7D) | (motor ? 0x80 : 0) | (wants ? 2 : 0));
            uint8_t s = status & 0x19;
            if (motor) s |= 0xA0;
            if (!head[(side & 3) == 2]) s |= 4;
            if (drive() && motor && now() % 400000 < 8000) s |= 2;
            return s;
        }
        case 1: return track;
        case 2: return sector;
        default: wants = false; return data;
    }
}
void Machine::discWrite(int r, uint8_t v) {
    switch (r) {
        case 0: discCommand(v); break;
        case 1: if (!(status & 1)) track = v; break;
        case 2: if (!(status & 1)) sector = v; break;
        default: data = v; wants = false;
    }
}
void Machine::discDone(uint8_t s) { status = s & 0xFE; phase = 0; wants = false; finished = true; due[MOTOR] = now() + 2 * CLOCK; }
void Machine::discCommand(uint8_t v) {
    if ((v & 0xF0) == 0xD0) { phase = 0; due[DISC] = now() + NEVER; wants = false; first = true; status &= 0xFE; finished = v & 15; return; }
    if (status & 1) return;
    command = v;
    finished = wants = false;
    uint32_t wait = motor ? 200 : 20000;
    motor = true; due[MOTOR] = now() + NEVER;
    status = 1;
    uint8_t& h = head[(side & 3) == 2];
    if (!(v & 0x80)) {                               // moving the head
        first = true;
        int n = 0;
        switch (v >> 5) {
            case 0: if (v & 0x10) { n = data - track; track = data; } else { n = -h; track = 0; } if (n) step = n > 0 ? 1 : -1; break;
            case 1: n = step; break;
            case 2: n = step = 1; break;
            default: n = step = -1;
        }
        if (v >> 5 && v & 0x10) track = uint8_t(track + n);
        h = uint8_t(std::clamp(h + n, 0, 83));
        phase = 1;
        wait += uint32_t(std::abs(n)) * 3000;
    } else {
        first = false;
        phase = v >> 5 == 4 ? 2 : v >> 5 == 5 ? 3 : v >> 4 == 12 ? 4 : v >> 4 == 15 ? 5 : 6;
        position = -1;
        wait += 1000;
    }
    due[DISC] = now() + wait;
}
void Machine::discWrote(Disc& d, size_t at, size_t n) {
    d.changed = true;
    for (size_t k = at >> 9; k <= (at + n - 1) >> 9 && k < sizeof d.which * 8; k++) d.which[k >> 3] |= uint8_t(1 << (k & 7));
}
void Machine::discGoesOn() {
    Disc* d = drive();
    const int h = head[(side & 3) == 2];
    const bool there = d && side & 8 && track == h && h < 80 && sector < 10 && (d->both || !(side & 4));
    auto again = [&](uint32_t n) { due[DISC] = now() + n; };
    switch (phase) {
        case 1: discDone(command & 4 && (!d || h >= 80) ? 0x10 : 0); return;
        case 2:
            if (position < 0) {
                if (!there) { discDone(0x10); return; }
                const size_t o = size_t(offset());
                memset(buffer, 0, 256);
                if (o < d->data.size()) memcpy(buffer, d->data.data() + o, std::min<size_t>(256, d->data.size() - o));
                position = 0;
            }
            if (wants) { again(16); return; }        // the last one hasn't been taken
            if (position < 256) { data = buffer[position++]; wants = true; again(128); }
            else if (command & 0x10) { sector++; position = -1; again(1000); } else discDone(0);
            return;
        case 3: {
            if (position < 0) {
                if (!there) { discDone(0x10); return; }
                if (d->locked) { discDone(0x40); return; }
                position = 0; wants = true; again(256); return;
            }
            if (wants) { again(16); return; }
            buffer[position++] = data;
            if (position < 256) { wants = true; again(128); return; }
            const size_t o = size_t(offset());
            if (d->data.size() < o + 256) d->data.resize(o + 256);
            memcpy(d->data.data() + o, buffer, 256);
            discWrote(*d, o, 256);
            if (command & 0x10) { sector++; position = -1; again(1000); } else discDone(0);
            return;
        }
        case 4:
            if (position < 0) {
                if (!d || !(side & 8) || h >= 80) { discDone(0x10); return; }
                static uint8_t next = 0;
                next = uint8_t((next + 1) % 10);
                buffer[0] = uint8_t(h); buffer[1] = 0; buffer[2] = next; buffer[3] = 1; buffer[4] = buffer[5] = 0;
                position = 0;
            }
            if (wants) { again(16); return; }
            if (position < 6) { data = buffer[position++]; wants = true; again(128); } else { sector = buffer[0]; discDone(0); }
            return;
        case 5:                                      // formatting: what's sent is only counted, and the track's emptied
            if (position < 0) { if (!d || h >= 80) { discDone(0x10); return; } if (d->locked) { discDone(0x40); return; } position = 0; wants = true; again(256); return; }
            if (wants) { again(16); return; }
            if (++position < 3125) { wants = true; again(64); return; }
            { const uint8_t was = sector; sector = 0; const size_t o = size_t(offset()); sector = was; if (d->data.size() < o + 2560) d->data.resize(o + 2560); memset(d->data.data() + o, 0xE5, 2560); discWrote(*d, o, 2560); }
            discDone(0);
            return;
        default: discDone(0);
    }
}

// ------------------------------------------------------------ keeping it

namespace {
struct Out { std::string s; void operator()(const void* p, size_t n) { s.append(static_cast<const char*>(p), n); } };
struct In { const std::string& s; size_t at; bool fine = true; void operator()(void* p, size_t n) { if (at + n > s.size()) { fine = false; return; } memcpy(p, s.data() + at, n); at += n; } };
constexpr char MARK[8] = {'K', 'B', 'B', 'E', 'E', 'B', '0', '1'};
}
#define PARTS(f) f(memory, 0x8000); f(&bank, 1); f(&deadline, 4); f(due, sizeof due); f(&nmiWas, 1); f(&nmi, 1); f(&system, sizeof system); f(&user, sizeof user); f(&latch, 1); f(crtc, sizeof crtc); f(&crtcAt, 1); f(&look, sizeof look); \
    f(&lineAt, 4); f(&syncAt, 4); f(&fieldAt, 4); f(&row, 4); f(&scan, 4); f(&adjust, 4); f(&address, 2); f(&displayed, 1); f(&blinks, 4); f(&sound, sizeof sound); f(&adcStatus, 1); f(&serial, 1); \
    f(&side, 1); f(&status, 1); f(&track, 1); f(&sector, 1); f(&data, 1); f(&command, 1); f(head, 2); f(buffer, 256); f(&step, 4); f(&phase, 4); f(&position, 4); f(&finished, 1); f(&wants, 1); f(&first, 1); f(&motor, 1);
std::string Machine::save() const {
    Out o;
    o(MARK, 8);
    const uint32_t c[8] = {cpu.where(), uint32_t(cpu.left), cpu.a, cpu.x, cpu.y, cpu.s, cpu.flags(), cpu.irq};
    o(c, sizeof c);
    PARTS(o)
    return std::move(o.s);
}
bool Machine::load(const std::string& s) {
    if (s.size() < 8 || memcmp(s.data(), MARK, 8) || s.size() != save().size()) return false;
    In i{s, 8};
    uint32_t c[8];
    i(c, sizeof c);
    PARTS(i)
    if (!i.fine) return false;
    // Whatever's in it, nothing may be somewhere that there isn't.
    for (bool* b : {&nmiWas, &nmi, &system.armed1, &system.armed2, &system.ca1, &system.ca2, &system.cb1, &user.armed1, &user.armed2, &user.ca1, &user.ca2, &user.cb1, &displayed, &finished, &wants, &first, &motor}) { uint8_t v; memcpy(&v, b, 1); *b = v; }
    still = false;
    bank &= 15; crtcAt &= 31; position = std::clamp(position, -1, 3125); if (phase != 5) position = std::min(position, 256); phase = std::clamp(phase, 0, 6); head[0] = std::min<uint8_t>(head[0], 83); head[1] = std::min<uint8_t>(head[1], 83);
    row &= 127; scan = std::clamp(scan, 0, 31); adjust = std::clamp(adjust, 0, 31); sound.last &= 7;
    system.t1 = std::clamp<int32_t>(system.t1, 0, 0xFFFF); system.t2 = std::clamp<int32_t>(system.t2, 0, 0xFFFF); user.t1 = std::clamp<int32_t>(user.t1, 0, 0xFFFF); user.t2 = std::clamp<int32_t>(user.t2, 0, 0xFFFF);
    cpu.left = std::clamp<int32_t>(int32_t(c[1]), -100, 100000); cpu.a = c[2] & 0xFF000000; cpu.x = c[3] & 0xFF000000; cpu.y = c[4] & 0xFF000000; cpu.s = c[5] & 0xFF000000; cpu.setFlags(uint8_t(c[6])); cpu.irq = c[7];
    const uint32_t n = now();
    system.at = user.at = n >> 1;
    for (uint32_t* t : {&lineAt, &syncAt, &fieldAt}) if (n - *t > 100000) *t = n;
    for (uint32_t& d : due) if (int32_t(d - n) < 0 || int32_t(d - n) > int32_t(NEVER)) d = n + 100;
    cpu.seg[2] = rom[bank] - 0x8000;
    cpu.go(uint16_t(c[0]));
    allUp();
    memset(touched, 0, sizeof touched);
    drawing.begin(look); shown.begin(look);
    return true;
}
}
