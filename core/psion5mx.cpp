// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Windermere and ETNA were never publicly documented. This is written from what Ash Wolf's
// WindEmu found out about them, with MAME's (Ryan Holtz, Nigel Barnes) and NetBSD's notes.
#include "psion5mx.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
enum { EXTFIQ, BATTERY, WATCHDOG, DOOR, CODEC, EXT1, EXT2, PEN, TIMER1, TIMER2, ALARM, TICK, UART1, UART2, LCD, SPI };
constexpr uint32_t FIQS = 0x000F;
constexpr uint64_t TICK_CLOCKS = Psion5mx::CLOCK / 64, CODEC_CLOCKS = Psion5mx::CLOCK / 8000;
constexpr uint32_t EPOCH_2000 = 946684800;
}

Psion5mx::Psion5mx() : cpu(*this, arm::Arm::Model::ARM710T), ram(RAM_SIZE) {
    setShades(0x99AA88, 0x101410);
    memset(columns, 0, sizeof columns);
    // Which machine it is: a name hidden with a key, a number, and a check at the end.
    memset(prom, 0, sizeof prom);
    prom[0xA] = prom[0xB] = prom[0xC] = 20; prom[0xD] = 30;                // where the touch panel's edges are
    prom[0x18] = 0x01; prom[0x19] = 0x4D; prom[0x1A] = 0x50; prom[0x1B] = 0x4B;
    const char* key = "PSIONPSIONPSION"; const char* name = "SERIES5mx";
    prom[0x28] = uint8_t(strlen(name));
    for (int i = 0; name[i]; i++) prom[0x29 + i] = uint8_t(name[i] ^ key[i]);
    uint8_t sum = 0;
    for (int i = 0; i < 127; i++) sum ^= prom[i];
    prom[127] = sum ^ 66;
    reset();
}

bool Psion5mx::setRom(const std::vector<uint8_t>& image) {
    // It starts with a branch, and its header says that it lives at 50000000.
    if (image.size() < 9u << 20 || image.size() > 16u << 20 || image[3] != 0xEA || memcmp(&image[0x8C], "\0\0\0\x50", 4)) return false;
    rom.assign(16u << 20, 0xFF);
    // Two chips; a smaller second one is seen over and over.
    const size_t first = 8u << 20, rest = image.size() - first;
    memcpy(rom.data(), image.data(), first);
    size_t chip = 1u << 20;
    while (chip < rest) chip *= 2;
    for (size_t at = first; at < rom.size(); at += chip) memcpy(&rom[at], &image[first], std::min(rest, rom.size() - at));
    reset();
    return true;
}

void Psion5mx::setShades(uint32_t light, uint32_t dark) {
    for (int i = 0; i < 16; i++) {
        uint32_t c = 0xFF;
        for (int s = 16; s >= 0; s -= 8) { const int a = int(light >> s & 255), b = int(dark >> s & 255); c = c << 8 | uint32_t(a + (b - a) * i / 15); }
        shades[i] = c;
    }
}

void Psion5mx::reset() {
    std::fill(ram.begin(), ram.end(), 0);
    now = 0;
    restart();
    power = 1u << 7 | 1u << 12 | 1u << 13;           // on the mains, and starting cold
}

void Psion5mx::restart() {
    const uint32_t clock = rtc;
    memset(regs, 0, sizeof regs);
    pending = enabled = 0;
    memset(timer, 0, sizeof timer);
    memset(uart, 0, sizeof uart);
    lcdLost = false;
    power = 1u << 7 | 1u << 11;                      // the reset button
    rtc = clock; rtcMatch = 0; lcdBase = 0;
    memset(ports, 0, sizeof ports); memset(directions, 0, sizeof directions); scan = 0;
    memset(columns, 0, sizeof columns);
    adcRequest = 0; adcStep = 0; adcIns = 0; adcAt = 0; charge = 0; chargeAt = 0;
    penDown = penWas = penWant = false;
    keyQueue.clear(); typing.clear(); keyWait = 0;
    codecOut.clear(); codecControl = buzzer = 0; buzz = false; edges.clear(); voice = level = heard = 0;
    memset(etna, 0, sizeof etna); promBits = 0; promOut = false;
    card.reset();
    sleeping = false;
    cpu.reset();
    sliceCycles = cpu.cycles();
    tickAt = now + TICK_CLOCKS; codecAt = now + CODEC_CLOCKS;
    interrupts();
    draw();
}

bool Psion5mx::startImage(const std::vector<uint8_t>& image, uint32_t offset) {
    if (image.empty() || offset > RAM_SIZE || image.size() > RAM_SIZE - offset) return false;
    if (rom.empty()) rom.assign(16u << 20, 0xFF);
    const uint32_t right = today + uint32_t((now - todayAt) / CLOCK);
    reset();
    memcpy(&ram[offset], image.data(), image.size());
    cpu.setReg(15, 0xC0000000u + offset);
    if (today) { todayAt = now; rtc = today = right; }     // no one else will set its clock
    return true;
}

void Psion5mx::setClock(uint32_t t) { today = t - EPOCH_2000; todayAt = now; }

void Psion5mx::passTime(uint32_t seconds) {
    if (rtcMatch - rtc - 1 < seconds) pending |= 1u << ALARM;
    rtc += seconds;
    // It switches itself off after a few minutes, but this wasn't it being left alone.
    if (!sleeping && seconds > 30) stayOn = FPS * 4;
    interrupts();
}

void Psion5mx::note(const char* what, uint32_t pa, uint32_t v, bool wrote) {
    if (!log) return;
    const uint32_t k = pa << 1 | wrote;
    if (std::find(noted.begin(), noted.end(), k) != noted.end()) return;
    noted.push_back(k);
    char s[120];
    snprintf(s, sizeof s, "%s: %s %08X %s %08X (at %08X)", what, wrote ? "wrote" : "read", pa, wrote ? "=" : "->", v, cpu.current());
    log(s);
}

// ------------------------------------------------------------ the memory map

uint8_t* Psion5mx::hostPage(uint32_t pa, bool forWrite) {
    switch (pa >> 28) {
        case 0: case 1: return forWrite || rom.empty() ? nullptr : &rom[(pa >> 28) << 23 | (pa & 0x7FFFFF)];
        case 12: return &ram[pa & (RAM_SIZE - 1)];
    }
    return nullptr;
}

uint32_t Psion5mx::read(uint32_t pa, int bytes) {
    if (uint8_t* p = hostPage(pa & ~0x3FFu, false)) {
        uint32_t v = 0;
        memcpy(&v, p + (pa & 0x3FF), size_t(bytes));
        return v;
    }
    const uint32_t mask = bytes == 4 ? ~0u : (1u << (bytes * 8)) - 1;
    if (pa >> 28 == 8) return readChip(pa & 0xFFC) >> ((pa & 3) * 8) & mask;
    if (pa >> 28 == 2) { const uint32_t v = readEtna(pa & 0xFFF); if (slotLog) slotLog(pa, v, false); return v; }
    if (pa >> 28 == 4) {                             // the card, by what kind of access it is
        if (!card.present()) return mask;
        const uint32_t v = card.read(space(pa), pa & 0x3FFFFFF, bytes) & mask;
        slotInterrupt();
        if (slotLog) slotLog(pa, v, false);
        return v;
    }
    note("nothing there", pa, 0, false);
    return mask;
}

void Psion5mx::write(uint32_t pa, uint32_t v, int bytes) {
    if (uint8_t* p = hostPage(pa & ~0x3FFu, true)) { memcpy(p + (pa & 0x3FF), &v, size_t(bytes)); return; }
    if (pa >> 28 == 8) { writeChip(pa & 0xFFC, v); return; }
    if (pa >> 28 == 2) { if (slotLog) slotLog(pa, v, true); writeEtna(pa & 0xFFF, uint8_t(v)); return; }
    if (pa >> 28 == 4) { if (slotLog) slotLog(pa, v, true); card.write(space(pa), pa & 0x3FFFFFF, v, bytes); slotInterrupt(); return; }
    if (pa >> 28 >= 12 || pa < 0x20000000) return;
    note("nothing there", pa, v, true);
}

// ------------------------------------------------------------ Windermere

void Psion5mx::interrupts() {
    cpu.setFiq(pending & enabled & FIQS);
    cpu.setIrq(pending & enabled & ~FIQS);
}

uint8_t Psion5mx::keyWires() const { uint8_t in = 0; for (int c = 0; c < 8; c++) if (scan & 8 ? c == (scan & 7) : !(scan & 15)) in |= columns[c]; return in; }

uint32_t Psion5mx::readChip(uint32_t r) {
    if (r >= 0x600 && r < 0x800) return readUart(r >> 8 & 1, r & 0xFF);
    switch (r) {
        case 0x204: return 0;
        case 0x210: return lcdBase;
        case 0x400: return power;
        case 0x500: return pending & enabled;
        case 0x504: return pending;
        case 0x508: return enabled;
        case 0xA00: return 0xD5;                     // silence
        case 0xA08: return (codecOut.size() >= 16 ? 2 : 0) | 1;
        case 0xB0C: {                                // the converter for the touch panel and the batteries, a byte at a time
            // There's nothing there until it's had time to come.
            if (!adcIns || adcIn[0].at > time()) return 0;
            const uint8_t v = adcIn[0].v;
            memmove(adcIn, adcIn + 1, sizeof adcIn[0] * size_t(--adcIns));
            return v;
        }
        case 0xB14: return adcIns && adcIn[0].at <= time() ? 4 : 0;      // whether there's an answer waiting
        case 0xC04: case 0xC24: { const int n = r >> 5 & 1; count(n, time()); return timer[n].value & 0xFFFF; }
        case 0xD00: return rtc & 0xFFFF;
        case 0xD04: return rtc >> 16;
        case 0xE00: {
            // They keep what they had for a while, unless they're held low: Psiren found that out on a real one.
            const uint8_t in = uint8_t(keyWires() | (time() - chargeAt < CLOCK / 100000 ? charge : 0));
            return (ports[0] & directions[0]) | (in & ~directions[0]);
        }
        case 0xE04: return ports[1];
        case 0xE08: return ports[2];
        case 0xE0C: return (ports[3] & ~0x80u) | 0x80;
        case 0xE10: case 0xE14: case 0xE18: case 0xE1C: return directions[(r - 0xE10) / 4];
        case 0xE20: return ports[4];
        case 0xE24: return directions[4];
        case 0xE28: return scan;
    }
    return regs[r / 4];
}

// ------------------------------------------------------------ the serial ports

uint32_t Psion5mx::uartWants(const Uart& u, uint64_t t) const {
    if (!(u.control & 1)) return 0;
    return uint32_t(u.ins >= room(u) / 2 + (room(u) == 1) || (u.ins && t >= u.quietAt) ? 1 : 0) | (u.outs <= room(u) / 2 ? 2 : 0) | (u.changed ? 4 : 0);
}

void Psion5mx::serial(uint64_t to) {
    for (int n = 0; n < 2; n++) {
        Uart& u = uart[n];
        SerialPlug* p = n == 1 ? cable : nullptr;
        if (u.control & 1) {
            while (u.outs && u.outAt <= to) {
                if (p) p->take(u.out[0]);
                memmove(u.out, u.out + 1, size_t(--u.outs));
                u.outAt += charTime(u);
            }
            while (p && p->ready() && u.inAt <= to && u.ins < room(u)) {
                u.in[u.ins++] = p->give();
                u.inAt = std::max(u.inAt, to - std::min<uint64_t>(to, charTime(u))) + charTime(u);
                u.quietAt = u.inAt + 3 * charTime(u);
            }
            // CTS and the carrier are low when they're saying yes, and the other is high: found by what EPOC's
            // Comms and Email would and wouldn't dial with.
            const int on = p ? p->lines() : 0;
            const uint8_t l = uint8_t((on & SerialPlug::CTS ? 0 : 1) | (on & SerialPlug::DSR ? 2 : 0) | (on & SerialPlug::DCD ? 0 : 4));
            if (l != u.lines) { u.lines = l; u.changed = true; }
        }
        if (uartWants(u, to) & u.mask) pending |= 1u << (UART1 + n); else pending &= ~(1u << (UART1 + n));
    }
}

// The cable's chip is only on while the port is. Two of these are its DTR and RTS, low when they're saying yes.
void Psion5mx::wires() { if (cable) cable->setLines((ports[2] & 10) == 8, !(ports[2] & 1)); }

uint32_t Psion5mx::readUart(int n, uint32_t r) {
    Uart& u = uart[n];
    const uint64_t t = time();
    switch (r) {
        case 0x00: if (u.ins) { u.data = u.in[0]; memmove(u.in, u.in + 1, size_t(--u.ins)); serial(t); interrupts(); cpu.stop(); } return u.data;
        case 0x04: return u.frame;
        case 0x08: return u.divide;
        case 0x0C: return u.control;
        case 0x10: serial(t); return uint32_t((u.outs >= room(u) ? 0x20 : 0) | (u.ins ? 0 : 0x10) | (u.outs ? 8 : 0) | u.lines);
        case 0x14: case 0x1C: return uartWants(u, t) & u.mask;
        case 0x18: return u.mask;
    }
    return 0;
}

void Psion5mx::writeUart(int n, uint32_t r, uint32_t v) {
    Uart& u = uart[n];
    const uint64_t t = time();
    switch (r) {
        case 0x00: if (u.outs < 16) { if (!u.outs) u.outAt = t + charTime(u); u.out[u.outs++] = uint8_t(v); } break;
        case 0x04: u.frame = uint8_t(v); break;
        case 0x08: u.divide = uint16_t(v); break;
        case 0x0C: u.control = uint8_t(v); if (!(v & 1)) u.ins = u.outs = 0; break;
        case 0x14: u.changed = false; break;
        case 0x18: u.mask = uint8_t(v); break;
    }
    serial(t);
    interrupts();
    cpu.stop();
}

void Psion5mx::writeChip(uint32_t r, uint32_t v) {
    if (r >= 0x600 && r < 0x800) { writeUart(r >> 8 & 1, r & 0xFF, v); return; }
    regs[r / 4] = v;
    switch (r) {
        case 0x210: lcdBase = v; return;
        case 0x220: lcdLost = false; return;
        case 0x408: power &= ~0x200u; if (!(pending & enabled)) cpu.halt(); return;
        case 0x40C:
            power &= ~0x200u;
            if (log) { char s[60]; snprintf(s, sizeof s, "standby at %08X, enabled %04X", cpu.current(), enabled); log(s); }
            sleeping = true;
            lcdLost = true;                          // Psiren found that out on a real one
            cpu.halt();
            return;
        case 0x410: pending &= ~(1u << BATTERY); interrupts(); return;
        case 0x414: pending &= ~(1u << DOOR); interrupts(); return;
        case 0x418: pending &= ~(1u << TICK | 1u << WATCHDOG); interrupts(); return;
        case 0x41C: power &= ~0x3E00u; return;
        case 0x420: pending &= ~(1u << EXT2); interrupts(); return;
        case 0x508: enabled |= v; interrupts(); return;
        case 0x50C: enabled &= ~v; interrupts(); return;
        case 0xA00: if (codecOut.size() < 16) codecOut.push_back(uint8_t(v)); return;
        case 0xA04: codecControl = uint8_t(v); codecCount = 0; if (!(v & 1)) { codecOut.clear(); voice = 0; sound(); } return;
        case 0xA0C: pending &= ~(1u << CODEC); interrupts(); return;
        case 0xB0C: {
            if (v) adcRequest = uint16_t(adcRequest >> 8 | (v & 0xFF00));
            int n = 0;
            switch (adcRequest) {
                case 0xD0D3: n = int(50 + (penX - PEN_LEFT) * 5.7); break;
                case 0x9093: n = int(3834 - (penY - PEN_TOP) * 13.225); break;
                case 0xA4A4: case 0xE4E4: n = 3100; break;
            }
            const uint8_t out = uint8_t(adcStep == 4 ? n >> 5 & 0x7F : adcStep == 5 ? n << 3 & 0xF8 : 0);
            adcStep = (adcStep + 1) % 6;
            adcAt = std::max(adcAt, time()) + 8 * 2 * ((regs[0xB00 / 4] >> 8 & 0xFF) + 1) * (CLOCK / 3686400);
            if (adcIns < 8) adcIn[adcIns++] = {adcAt, out};
            return;
        }
        case 0xC00: case 0xC20: { auto& t = timer[r >> 5 & 1]; count(r >> 5 & 1, time()); t.load = t.value = v & 0xFFFF; t.next = time() + period(t); cpu.stop(); return; }
        case 0xC08: case 0xC28: { auto& t = timer[r >> 5 & 1]; count(r >> 5 & 1, time()); t.control = v; t.next = time() + period(t); cpu.stop(); return; }
        case 0xC0C: pending &= ~(1u << TIMER1); interrupts(); return;
        case 0xC2C: pending &= ~(1u << TIMER2); interrupts(); return;
        case 0xC40: buzzer = uint8_t(v); sound(); return;
        case 0xD00: rtc = (rtc & 0xFFFF0000) | (v & 0xFFFF);
            // Starting from nothing, it says it's ten past ten on the first of January 2000.
            if (today && rtc == 36600) rtc = today + uint32_t((time() - todayAt) / CLOCK);
            return;
        case 0xD04: rtc = (rtc & 0xFFFF) | v << 16; return;
        case 0xD08: rtcMatch = (rtcMatch & 0xFFFF0000) | (v & 0xFFFF); return;
        case 0xD0C: rtcMatch = (rtcMatch & 0xFFFF) | v << 16; return;
        case 0xD10: pending &= ~(1u << ALARM); interrupts(); return;
        case 0xE04: {                                // the little memory's wires are here and in ETNA
            const uint8_t up = uint8_t(v & ~ports[1]);
            ports[1] = uint8_t(v);
            if (up & 1) { promBits = 0; promAddress = 0; promOut = false; }
            if ((up & 2) && (v & 1)) {
                if (promBits < 10) {                 // a start bit, two for reading, and seven of address
                    promAddress = uint16_t(promAddress << 1 | (etna[12] >> 2 & 1));
                    if (++promBits == 10) { const int a = promAddress % 64 * 2; promValue = uint16_t(prom[a] | prom[a + 1] << 8); }
                } else { promOut = promValue & 0x8000; promValue = uint16_t(promValue << 1); }
            }
            return;
        }
        case 0xE00: ports[0] = uint8_t(v); return;
        case 0xE08: ports[2] = uint8_t(v); wires(); return;
        case 0xE0C: ports[3] = uint8_t(v); return;
        case 0xE20: ports[4] = uint8_t(v); return;
        case 0xE10: charge &= uint8_t(~(v & ~ports[0])); directions[0] = uint8_t(v); return;
        case 0xE14: case 0xE18: case 0xE1C: directions[(r - 0xE10) / 4] = uint8_t(v); return;
        case 0xE24: directions[4] = uint8_t(v); return;
        case 0xE28: charge = uint8_t(keyWires() | (time() - chargeAt < CLOCK / 100000 ? charge : 0)); chargeAt = time(); scan = uint8_t(v); return;
    }
}

void Psion5mx::count(int n, uint64_t to) {
    Timer& t = timer[n];
    if (!(t.control & 0x80)) return;
    const uint64_t p = period(t);
    while (t.next <= to) {
        // Straight to the last count, if there's time for it.
        const uint64_t steps = std::min<uint64_t>((to - t.next) / p + 1, t.value ? t.value : 0x10000);
        t.next += steps * p;
        t.value = uint32_t((t.value ? t.value : 0x10000) - steps);
        if (t.value) continue;
        if (t.control & 0x40) t.value = t.load;
        if (n == 0 && (buzzer & 2)) { buzz = !buzz; sound(); }
        pending |= 1u << (TIMER1 + n);
    }
}

uint64_t Psion5mx::nextEvent() const {
    uint64_t t = tickAt;
    if (codecControl & 3) t = std::min(t, codecAt);
    for (const Timer& c : timer) if (c.control & 0x80) t = std::min(t, c.next + (uint64_t(c.value ? c.value : 0x10000) - 1) * period(c));
    for (const Uart& u : uart) {
        if (!(u.control & 1)) continue;
        if (u.outs) t = std::min(t, u.outAt);
        if (u.ins && u.quietAt > now) t = std::min(t, u.quietAt);
        if (&u == &uart[1] && cable && u.ins < room(u) && cable->ready()) t = std::min(t, std::max(u.inAt, now + 1));
    }
    return t;
}

void Psion5mx::advance(uint64_t to) {
    now = to;
    sliceCycles = cpu.cycles();
    count(0, now); count(1, now);
    serial(now);
    while (tickAt <= now) {
        tickAt += TICK_CLOCKS;
        pending |= 1u << TICK;
        if ((power & 63) == 63) { power &= ~63u; if (++rtc == rtcMatch) pending |= 1u << ALARM; } else power++;
    }
    while (codecAt <= now) {
        codecAt += CODEC_CLOCKS;
        if (!(codecControl & 3)) continue;
        int v = 0;
        if (!codecOut.empty()) {
            // A-law, with every other bit upside down.
            const int a = codecOut.front() ^ 0x55, seg = a >> 4 & 7;
            codecOut.erase(codecOut.begin());
            v = (a & 15) << 4 | 8;
            if (seg) v = (v | 0x100) << (seg - 1);
            if (!(a & 0x80)) v = -v;
        }
        voice = int16_t(v);
        sound();
        // It asks for more, or says there's more to read, every eight samples.
        if (++codecCount >= 8) { codecCount = 0; if (codecOut.size() <= 8) pending |= 1u << CODEC; }
    }
    interrupts();
}

// ------------------------------------------------------------ ETNA

uint8_t Psion5mx::readEtna(uint32_t r) {
    switch (r) {
        case 6: return slotPending;
        case 8: return 0;
        case 9: return card.present() ? uint8_t((card.interrupting() ? 0 : 0x80) | 0x30) : 0x03;    // ready, its battery, protected, voltage, and which end is in
        case 12: return uint8_t((etna[12] & ~8) | (promOut ? 8 : 0));
    }
    return r < 16 ? etna[r] : 0xFF;
}

void Psion5mx::writeEtna(uint32_t r, uint8_t v) {
    if (r < 16) etna[r] = v;
    if (r == 8) slotPending &= uint8_t(~v);
    slotInterrupt();
}

CfCard::Space Psion5mx::space(uint32_t pa) { return pa >> 26 & 2 ? CfCard::IO : pa >> 26 & 1 ? CfCard::COMMON : CfCard::ATTRIBUTE; }

void Psion5mx::slotInterrupt() {
    if (card.interrupting()) slotPending |= 1; else slotPending &= ~1;
    const uint32_t before = pending;
    if (slotPending & etna[7]) pending |= 1u << EXT1; else pending &= ~(1u << EXT1);
    if (pending != before) interrupts();
}

void Psion5mx::door(bool open) {
    if (open) power |= 1u << 6; else power &= ~(1u << 6);
    interrupt(DOOR);
    slotInterrupt();
}

bool Psion5mx::insertCard(std::vector<uint8_t> image, uint64_t id) {
    CfCard c;
    if (!c.insert(std::move(image), id)) return false;
    if (stateCard == id && !card.present()) {        // it's the one that was in when this was saved
        stateCard = 0;
        card.image = std::move(c.image);
        card.id = id;
        return true;
    }
    if (card.present()) card.remove();
    stateCard = 0;
    cardWaiting = std::move(c.image);
    cardWaitingId = id;
    door(true);
    doorWait = FPS;
    return true;
}

void Psion5mx::removeCard() {
    cardWaiting.clear();
    stateCard = 0;
    if (!card.present()) return;
    card.remove();
    door(true);
    doorWait = FPS;
}

// ------------------------------------------------------------ the keyboard and the pen

void Psion5mx::key(int code, bool down) { if (keyQueue.size() < 400) keyQueue.push_back({code & 0x7F, down}); }
void Psion5mx::type(char c) { if (typing.size() < 4000) typing += c; }

void Psion5mx::pen(int x, int y, bool down) {
    penX = std::clamp(x, PEN_LEFT, PEN_RIGHT);
    penY = std::clamp(y, PEN_TOP, PEN_BOTTOM);
    penWant = down;
    if (down) penDown = true;
}

namespace {
// The key for a character as column << 4 | bit, and whether it needs Shift (0x100) or Fn (0x200).
int keyFor(char c) {
    static const struct { char c; int k; } KEYS[] = {
        {'1', 0x05}, {'2', 0x04}, {'3', 0x03}, {'4', 0x02}, {'5', 0x01}, {'6', 0x00}, {'7', 0x15}, {'8', 0x14}, {'9', 0x13}, {'0', 0x12}, {'\'', 0x10},
        {'q', 0x25}, {'w', 0x24}, {'e', 0x23}, {'r', 0x22}, {'t', 0x21}, {'y', 0x20}, {'u', 0x35}, {'i', 0x34}, {'o', 0x33}, {'p', 0x32}, {'l', 0x31},
        {'a', 0x44}, {'s', 0x43}, {'d', 0x42}, {'f', 0x41}, {'g', 0x40}, {'h', 0x55}, {'j', 0x54}, {'k', 0x53}, {'m', 0x52}, {'.', 0x51},
        {'z', 0x65}, {'x', 0x64}, {'c', 0x63}, {'v', 0x62}, {'b', 0x61}, {'n', 0x60}, {' ', 0x74}, {',', 0x72}, {'\n', 0x30}, {'\r', 0x30}, {'\t', 0x45}, {8, 0x11}, {27, 0x26},
        {'!', 0x105}, {'"', 0x104}, {'$', 0x102}, {'%', 0x101}, {'^', 0x100}, {'&', 0x115}, {'*', 0x114}, {'(', 0x113}, {')', 0x112}, {'~', 0x110}, {'?', 0x151}, {'/', 0x172},
        {'_', 0x205}, {'#', 0x204}, {'\\', 0x203}, {'@', 0x202}, {'<', 0x201}, {'>', 0x200}, {'[', 0x215}, {']', 0x214}, {'{', 0x213}, {'}', 0x212}, {':', 0x210},
        {';', 0x231}, {'=', 0x232}, {'-', 0x233}, {'+', 0x234}, {'|', 0x303}, {'`', 0x310},
    };
    if (c >= 'A' && c <= 'Z') return keyFor(char(c + 32)) | 0x100;
    for (const auto& k : KEYS) if (k.c == c) return k.k;
    return -1;
}
}

// ------------------------------------------------------------ running

void Psion5mx::wake() {
    if (log) log("woken");
    sleeping = false;
    cpu.unhalt();
}

void Psion5mx::draw() {
    const uint32_t base = lcdBase & (RAM_SIZE - 1);
    if (sleeping || lcdLost || !(regs[0x200 / 4] & 1) || lcdBase >> 28 != 12 || base + 0x20 + WIDTH * HEIGHT / 2 > RAM_SIZE) { std::fill(fb, fb + WIDTH * HEIGHT, shades[0]); return; }
    // The palette comes first, and says how many bits a dot takes.
    const uint8_t* p = &ram[base];
    const int bits = std::min(1 << (p[1] >> 4 & 3), 4), each = 8 / bits;
    uint32_t colour[16];
    for (int i = 0; i < 16; i++) colour[i] = shades[p[i * 2] & 15];
    p += 0x20;
    for (int i = 0; i < WIDTH * HEIGHT; i++) fb[i] = colour[p[i / each] >> (i % each * bits) & ((1 << bits) - 1)];
}

void Psion5mx::runFrame(std::vector<int16_t>& audio) {
    if (stateCard) { stateCard = 0; if (!card.present()) { card.remove(); door(true); doorWait = FPS; } }      // its card has gone
    if (cable) cable->frame(now / (CLOCK / 1000));
    if (stayOn && stayOn-- && sleeping) { stayOn = 0; wake(); }
    if (doorWait && !--doorWait) {
        if (!cardWaiting.empty()) card.insert(std::move(cardWaiting), cardWaitingId);
        cardWaiting.clear();
        door(false);
    }
    if (!typing.empty() && keyQueue.empty()) {
        const int k = keyFor(typing[0]), with = k & 0x100 ? 0x76 : 0x56;
        typing.erase(0, 1);
        if (k >= 0) {
            if (k > 0xFF) key(with, true);
            if (k > 0x2FF) key(0x56, true);          // both of them
            key(k, true); key(k, false);
            if (k > 0xFF) key(with, false);
            if (k > 0x2FF) key(0x56, false);
        }
    }
    // Its keyboard is looked at now and then: hold each one long enough to be seen.
    if (keyWait) keyWait--;
    else if (!keyQueue.empty()) {
        const auto [code, down] = keyQueue.front();
        keyQueue.erase(keyQueue.begin());
        if (down) columns[code >> 4] |= uint8_t(1 << (code & 7)); else columns[code >> 4] &= uint8_t(~(1 << (code & 7)));
        keyWait = 3;
        if (sleeping && down) wake();
    }
    if (!penWant && penWas && penFrames >= 4) penDown = false;
    if (penDown != penWas) { penWas = penDown; penFrames = 0; if (penDown) pending |= 1u << PEN; else pending &= ~(1u << PEN); interrupts(); if (sleeping && penDown) wake(); }
    else if (penDown) penFrames++;

    const uint64_t start = now, end = now + CLOCK / FPS;
    uint64_t rested = 0;
    edges.clear();
    while (now < end) {
        const uint64_t until = std::min(nextEvent(), end);
        if (sleeping || rom.empty()) {               // only the clock goes on
            const uint64_t c = cpu.cycles();
            sliceCycles = c;
            advance(std::max(until, now + 1));
            rested = end - start;
            if (sleeping && (pending & enabled & ~(1u << TICK))) wake();
            continue;
        }
        sliceCycles = cpu.cycles();
        const bool was = cpu.halted();
        if (until > now) cpu.run(std::max<uint64_t>(1, (until - now) * uint64_t(pace) / 100));
        const uint64_t took = std::max<uint64_t>(1, (cpu.cycles() - sliceCycles) * 100 / uint64_t(pace));
        if (was && cpu.halted()) rested += took;
        advance(now + took);
    }
    idleShare = int(rested * 100 / (CLOCK / FPS));

    // The speaker, averaged over each sample.
    const int n = RATE / FPS;
    size_t e = 0;
    uint64_t at = start;
    for (int i = 0; i < n; i++) {
        const uint64_t to = start + uint64_t(CLOCK / FPS) * uint64_t(i + 1) / uint64_t(n);
        double sum = 0;
        while (e < edges.size() && edges[e].at < to) { sum += double(heard) * double(edges[e].at > at ? edges[e].at - at : 0); at = std::max(at, edges[e].at); heard = edges[e++].level; }
        sum += double(heard) * double(to - at);
        const double v = sum / double(to - (start + uint64_t(CLOCK / FPS) * uint64_t(i) / uint64_t(n)));
        at = to;
        smooth += (v - smooth) * 0.5;
        steady += (smooth - steady) * 0.002;
        audio.push_back(int16_t(std::clamp(smooth - steady, -32767.0, 32767.0)));
    }
    draw();
}

// ------------------------------------------------------------ keeping it

namespace {
template <class S, class T> void list(S& s, std::vector<T>& v) {
    uint32_t n = uint32_t(v.size());
    s(n);
    if (n > 4096) n = 0;
    v.resize(n);
    for (T& x : v) s(x);
}
constexpr uint32_t STATE_MAGIC = 0x786D3550;         // "P5mx"
}

template <class S> void Psion5mx::state(S& s) {
    cpu.state(s);
    s.block(ram.data(), ram.size());
    s(sleeping); s(now); s(sliceCycles); s(tickAt); s(codecAt); s(regs); s(pending); s(enabled); s(timer);
    s(power); s(rtc); s(rtcMatch); s(lcdBase); s(ports); s(directions); s(scan); s(adcRequest); s(adcStep);
    list(s, codecOut); s(codecControl); s(codecCount); s(buzzer); s(buzz); s(voice); s(level);
    s(etna); s(promBits); s(promAddress); s(promValue); s(promOut); s(slotPending);
}

std::vector<uint8_t> Psion5mx::save() {
    arm::StateWriter w;
    const uint32_t head[2] = {STATE_MAGIC, 2};
    w(head);
    state(w);
    const uint64_t id = card.id;
    w(id); card.state(w); w(uart);
    return std::move(w.out);
}

bool Psion5mx::load(const std::vector<uint8_t>& from, uint32_t seconds) {
    arm::StateReader r(from.data(), from.size());
    uint32_t head[2] = {};
    r(head);
    if (head[0] != STATE_MAGIC || head[1] < 1 || head[1] > 2) return false;
    state(r);
    card.remove();
    cardWaiting.clear(); stateCard = 0;
    r(stateCard); card.state(r);
    memset(uart, 0, sizeof uart);
    if (head[1] > 1) r(uart);                        // the first ones had no serial ports
    if (power & 1u << 6) doorWait = 1;
    if (!r.finished()) { reset(); return false; }
    lcdLost = false;
    adcStep = std::clamp(adcStep, 0, 5); adcIns = 0; adcAt = 0; charge = 0; chargeAt = 0;
    for (Uart& u : uart) { u.ins = std::clamp(u.ins, 0, 16); u.outs = std::clamp(u.outs, 0, 16); }
    wires();
    memset(columns, 0, sizeof columns);
    keyQueue.clear(); typing.clear(); keyWait = 0;
    penDown = penWas = penWant = false; pending &= ~(1u << PEN);
    tickAt = std::clamp(tickAt, now, now + TICK_CLOCKS); codecAt = std::clamp(codecAt, now, now + CODEC_CLOCKS);
    for (Timer& t : timer) { t.value &= 0xFFFF; t.next = std::clamp(t.next, now, now + period(t)); }
    edges.clear(); heard = level;
    cpu.stateLoaded();
    passTime(seconds);
    draw();
    return true;
}
