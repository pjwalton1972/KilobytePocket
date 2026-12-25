// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Written from the SA-1110 and SA-1111 manuals' descriptions as Linux and MAME (Ryan
// Holtz's Jornada driver, BSD-3-Clause) use them, and John Ankcorn's hardware notes.
#include "jornada.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
enum { IRQ_UART3 = 17, IRQ_SSP = 19, IRQ_TIMER0 = 26, IRQ_RTC_TICK = 30, IRQ_RTC_ALARM = 31 };
// The CompactFlash slot is the second; the first, for PC Cards, is empty.
constexpr uint32_t SLOT = 0x30000000;
enum { SLOT_READY = 50, SLOT_DETECT = 52 };
enum { KEYBOARD_PIN = 0, COMPANION_PIN = 1, MAINS_PIN = 4, PEN_PIN = 9, CRADLE_PIN = 15, SETTINGS_PIN = 24, CHARGED_PIN = 26 };
enum { AUDIO_A = 32, AUDIO_B = 34, SOCKET0_READY = 49, SOCKET1_READY = 50 };
uint8_t reversed(uint8_t v) { v = uint8_t(v >> 4 | v << 4); v = uint8_t((v & 0xCC) >> 2 | (v & 0x33) << 2); return uint8_t((v & 0xAA) >> 1 | (v & 0x55) << 1); }
constexpr uint8_t DUMMY = 0x11;
}

Jornada::Jornada() : cpu(*this, arm::Arm::Model::SA1110), ram(RAM_SIZE) { reset(); }

bool Jornada::setRom(std::vector<uint8_t> image, const std::vector<uint8_t>& chip) {
    if (image.size() != ROM_SIZE || memcmp(&image[0x40], "ECEC", 4)) return false;
    rom = std::move(image);
    if (chip.size() == sizeof settings) memcpy(settings, chip.data(), sizeof settings);
    reset();
    return true;
}

void Jornada::reset() {
    std::fill(ram.begin(), ram.end(), 0);
    display.reset();
    display.log = [this](const char* s) { if (log) log(s); };
    now = sliceCycles = 0;
    std::fill(match, match + 4, 0u); timerStatus = timerEnable = clockBase = 0;
    // The clock counts seconds; Windows CE works out the date from its own notes about it.
    rtc = 0; rtcAlarm = 0; rtcTrim = 0x7FFF; rtcStatus = 0; rtcNext = TICKS;
    pending = icmr = iclr = iccr = 0;
    gpioIn = 1u << KEYBOARD_PIN | 1u << PEN_PIN | 1u << CRADLE_PIN; gpioOut = gpioDir = gpioRise = gpioFall = gpioEdge = gpioAlt = 0;
    memset(power, 0, sizeof power); memset(ppc, 0, sizeof ppc); memset(memory, 0, sizeof memory);
    memset(dma, 0, sizeof dma); memset(uart, 0, sizeof uart); memset(mcp, 0, sizeof mcp); memset(udc, 0, sizeof udc); memset(lcd, 0, sizeof lcd);
    resetStatus = 1;                                 // switched on, rather than woken
    sspControl[0] = sspControl[1] = sspStatus = 0; sspIn.clear();
    mcuState = 0; mcuAt = 0; mcuReply.clear(); keyCodes.clear(); keyQueue.clear(); typing.clear(); typeWait = 0;
    penDown = penWas = penWant = false; penFrames = 0;
    card.reset(); slotWas = false;
    memset(companion, 0, sizeof companion);
    memset(intStatus, 0, sizeof intStatus); memset(intEnable, 0, sizeof intEnable); memset(intPolarity, 0, sizeof intPolarity);
    chipIn.clear(); chipState = 0; chipWritable = false;
    playStatus = playAt = playLeft = 0; playStart[0] = playStart[1] = playCount[0] = playCount[1] = 0; playing = false; playNext = 0; playLast = 0;
    played.clear(); mixAt = 0; codecMode = codecVolume = 0; codecMute = false;
    sleeping = false;
    cpu.reset();
    interrupts();
    display.draw(fb);
}

void Jornada::restart() {
    sleeping = false;
    resetStatus = 2;
    cpu.reset();
    sliceCycles = cpu.cycles();
    memset(power, 0, sizeof power);
    icmr = iclr = 0; timerEnable = 0;
    keyQueue.clear(); typing.clear();
    card.reset(); slotWas = false;
    interrupts();
}

void Jornada::passTime(uint32_t seconds) {
    if ((rtcStatus & 4) && rtcAlarm - rtc - 1 < seconds) rtcStatus |= 1;   // an alarm that was missed
    rtc += seconds;
    interrupts();
}

namespace {
// Lists that are short, whatever a damaged file says.
template <class S, class T> void list(S& s, std::vector<T>& v) {
    uint32_t n = uint32_t(v.size());
    s(n);
    if (n > 65536) n = 0;
    v.resize(n);
    for (T& x : v) s(x);
}
}

template <class S> void Jornada::state(S& s) {
    cpu.state(s);
    s.block(ram.data(), ram.size());
    display.state(s);
    s(settings); s(sleeping); s(now); s(sliceCycles); s(match); s(timerStatus); s(timerEnable); s(clockBase);
    s(rtc); s(rtcAlarm); s(rtcTrim); s(rtcStatus); s(rtcNext); s(pending); s(icmr); s(iclr); s(iccr);
    s(gpioIn); s(gpioOut); s(gpioDir); s(gpioRise); s(gpioFall); s(gpioEdge); s(gpioAlt);
    s(power); s(resetStatus); s(ppc); s(memory); s(dma); s(uart); s(mcp); s(udc); s(lcd); s(sspControl); s(sspStatus);
    list(s, sspIn); s(mcuState); list(s, mcuReply); list(s, keyCodes); s(contrast); s(brightness);
    s(companion); s(intStatus); s(intEnable); s(intPolarity);
    list(s, chipIn); s(chipState); s(chipCommand); s(chipAddress); s(chipWritable);
    s(playStatus); s(playStart); s(playCount); s(playAt); s(playLeft); s(playing); s(codecMode); s(codecVolume); s(codecMute);
}

static constexpr uint32_t STATE_MAGIC = 0x3037324A;   // "J720"; the next number is the version

std::vector<uint8_t> Jornada::save() {
    arm::StateWriter w;
    const uint32_t head[2] = {STATE_MAGIC, 2};
    w(head);
    state(w);
    const uint64_t id = card.id;
    w(id); card.state(w); w(slotWas);
    return std::move(w.out);
}

bool Jornada::load(const std::vector<uint8_t>& from, uint32_t seconds) {
    arm::StateReader r(from.data(), from.size());
    uint32_t head[2] = {};
    r(head);
    if (head[0] != STATE_MAGIC || head[1] < 1 || head[1] > 2) return false;
    state(r);
    card.remove();
    cardWaiting.clear(); slotWait = 0; slotWas = false; stateCard = 0;
    if (head[1] >= 2) { r(stateCard); card.state(r); r(slotWas); }
    if (!r.finished()) { reset(); return false; }
    // Conversations with the little controllers start afresh.
    mcuState = 0; mcuAt = 0; mcuReply.clear();
    chipState &= 3;
    keyQueue.clear(); typing.clear(); penDown = penWas = penWant = false; gpioIn |= 1u << PEN_PIN;
    played.clear(); mixAt = playNext = 0;
    if (!(playStatus & 1)) playing = false;
    passTime(seconds);
    cpu.stateLoaded();
    interrupts();
    display.draw(fb);
    return true;
}

void Jornada::note(const char* what, uint32_t pa, uint32_t v, bool wrote) {
    if (!log) return;
    const uint32_t k = pa << 1 | wrote;
    if (std::find(noted.begin(), noted.end(), k) != noted.end()) return;
    noted.push_back(k);
    char s[120];
    snprintf(s, sizeof s, "%s: %s %08X %s %08X (at %08X)", what, wrote ? "wrote" : "read", pa, wrote ? "=" : "->", v, cpu.current());
    log(s);
}

// ------------------------------------------------------------ the memory map

uint8_t* Jornada::hostPage(uint32_t pa, bool forWrite) {
    if (pa < ROM_SIZE) return forWrite || rom.empty() ? nullptr : &rom[pa];
    if (pa >= 0xC0000000u && pa < 0xC0000000u + RAM_SIZE) return &ram[pa - 0xC0000000u];
    if (pa >= 0x48200000u && pa < 0x48200000u + S1d13506::VRAM) return &display.vram[pa - 0x48200000u];
    return nullptr;
}

uint32_t Jornada::read(uint32_t pa, int bytes) {
    if (uint8_t* p = hostPage(pa & ~0x3FFu, false)) {
        uint32_t v = 0;
        memcpy(&v, p + (pa & 0x3FF), size_t(bytes));
        return v;
    }
    if (pa >= 0x48000000u && pa < 0x48200000u) return display.read(pa - 0x48000000u, bytes);
    const uint32_t a = pa & ~3u, shift = (pa & 3) * 8;
    if (a >= 0x40000000u && a < 0x40002000u) return readCompanion(a & 0x1FFF) >> shift;
    if (a >= 0x80000000u && a < 0xC0000000u) return readInternal(a) >> shift;
    if (pa >= 0xE0000000u) return 0;      // read to empty the cache
    if (pa >= SLOT && pa < SLOT + 0x10000000u && card.present()) {
        const uint32_t v = card.read(pa < SLOT + 0x8000000 ? CfCard::IO : pa < SLOT + 0xC000000 ? CfCard::ATTRIBUTE : CfCard::COMMON, pa, bytes);
        slotInterrupt();
        return v & (bytes == 4 ? 0xFFFFFFFFu : (1u << (bytes * 8)) - 1);
    }
    if (pa < 0x40000000u && pa >= 0x20000000u) return bytes == 4 ? 0xFFFFFFFFu : (1u << (bytes * 8)) - 1;  // empty card slots
    note("nothing there", pa, 0, false);
    return 0;
}

void Jornada::write(uint32_t pa, uint32_t v, int bytes) {
    if (pa < ROM_SIZE) { note("ROM", pa, v, true); return; }
    if (uint8_t* p = hostPage(pa & ~0x3FFu, true)) { memcpy(p + (pa & 0x3FF), &v, size_t(bytes)); return; }
    if (pa >= 0x48000000u && pa < 0x48200000u) { display.write(pa - 0x48000000u, v, bytes); return; }
    if (pa >= 0xE0000000u) return;                   // written to empty the cache
    if (pa >= 0x20000000u && pa < 0x40000000u) {
        if (pa >= SLOT) { card.write(pa < SLOT + 0x8000000 ? CfCard::IO : pa < SLOT + 0xC000000 ? CfCard::ATTRIBUTE : CfCard::COMMON, pa, v, bytes); slotInterrupt(); }
        return;
    }
    const uint32_t a = pa & ~3u;
    if (bytes < 4) v <<= (pa & 3) * 8;
    if (a >= 0x40000000u && a < 0x40002000u) { writeCompanion(a & 0x1FFF, v); return; }
    if (a >= 0x80000000u && a < 0xC0000000u) { writeInternal(a, v); return; }
    note("nothing there", pa, v, true);
}

// ------------------------------------------------------------ SA-1110: interrupts and pins

void Jornada::interrupts() {
    uint32_t p = pending & ~(0x0FFFu | 1u << IRQ_SSP | 15u << IRQ_TIMER0 | 3u << 30);
    p |= gpioEdge & 0x7FF;
    if (gpioEdge & ~0x7FFu) p |= 1u << 11;
    p |= (timerStatus & timerEnable & 15) << IRQ_TIMER0;
    if ((rtcStatus & 5) == 5) p |= 1u << IRQ_RTC_ALARM;
    if ((rtcStatus & 10) == 10) p |= 1u << IRQ_RTC_TICK;
    if ((sspControl[0] & 0x80) && (((sspControl[1] & 1) && sspIn.size() > 3) || (sspControl[1] & 2))) p |= 1u << IRQ_SSP;
    pending = p;
    cpu.setIrq(p & icmr & ~iclr);
    cpu.setFiq(p & icmr & iclr);
}

void Jornada::gpioChanged(uint32_t before) {
    const uint32_t after = gpioLevels();
    gpioEdge |= (after & ~before & gpioRise) | (~after & before & gpioFall);
    interrupts();
}

void Jornada::setGpio(int pin, bool level) {
    const uint32_t before = gpioLevels();
    if (level) gpioIn |= 1u << pin; else gpioIn &= ~(1u << pin);
    gpioChanged(before);
}

uint32_t Jornada::readInternal(uint32_t pa) {
    const uint32_t r = pa & 0xFFFF;
    switch (pa >> 16) {
        case 0x8000: return udc[r / 4 & 63];
        case 0x8001: case 0x8003: case 0x8005: {
            const auto& u = uart[(pa >> 16 & 7) / 2];
            if (r == 0x14) return 0;
            if (r == 0x1C) return u[7] & 0x38 ? u[7] : 1;       // ready for more to send
            if (r == 0x20) return 4;
            return u[r / 4 & 15];
        }
        case 0x8002: case 0x8004: return r == 0x1C || r == 0x74 ? 1 : r == 0x20 || r == 0x78 ? 4 : 0;
        case 0x8006: return r == 0x18 ? 0xF000 | (mcp[6] & 0xFFF) : mcp[r / 4 & 15];
        case 0x8007:
            switch (r) {
                case 0x60: return sspControl[0];
                case 0x64: return sspControl[1];
                case 0x6C: {
                    if (sspIn.empty()) return 0;
                    const uint16_t v = sspIn.front();
                    sspIn.erase(sspIn.begin());
                    interrupts();
                    return v;
                }
                case 0x74: return 2u | (sspIn.empty() ? 0 : 4) | 0x10 | (sspIn.size() > 3 ? 0x20 : 0) | sspStatus;
            }
            break;
        case 0x9000:
            switch (r) {
                case 0x00: case 0x04: case 0x08: case 0x0C: return match[r / 4];
                case 0x10: return oscr();
                case 0x14: clockRead = true; return timerStatus;
                case 0x18: return 0;
                case 0x1C: return timerEnable;
            }
            break;
        case 0x9001:
            clockRead = true;
            switch (r) { case 0: return rtcAlarm; case 4: return rtc; case 8: return rtcTrim; case 0x10: return rtcStatus; }
            break;
        case 0x9002: return r == 0x1C ? 1 : power[r / 4 & 7];   // the slow crystal is steady
        case 0x9003: return r == 4 ? resetStatus : 0;
        case 0x9004:
            switch (r) {
                case 0x00: return gpioLevels();
                case 0x04: return gpioDir;
                case 0x10: return gpioRise;
                case 0x14: return gpioFall;
                case 0x18: return gpioEdge;
                case 0x1C: return gpioAlt;
            }
            return 0;
        case 0x9005:
            switch (r) {
                case 0x00: return pending & icmr & ~iclr;
                case 0x04: return icmr;
                case 0x08: return iclr;
                case 0x0C: return iccr;
                case 0x10: return pending & icmr & iclr;
                case 0x20: return pending;
            }
            break;
        case 0x9006: return ppc[std::min(r / 4, 4u)];
        case 0xA000: return memory[r / 4 & 31];
        case 0xB000: return dma[(r & 0x1F) == 8 ? (r / 4 & 63) - 1 : r / 4 & 63];
        case 0xB010: return lcd[r / 4 & 15];
    }
    note("SA-1110", pa, 0, false);
    return 0;
}

void Jornada::writeInternal(uint32_t pa, uint32_t v) {
    const uint32_t r = pa & 0xFFFF;
    switch (pa >> 16) {
        case 0x8000: udc[r / 4 & 63] = v; return;
        case 0x8001: case 0x8003: case 0x8005: {
            auto& u = uart[(pa >> 16 & 7) / 2];
            if (r == 0x14) { static std::string line; if (log) { if ((v & 255) == '\n') { log("serial: " + line); line.clear(); } else if ((v & 255) >= 32) line += char(v); } return; }
            if (r != 0x1C) u[r / 4 & 15] = v;
            return;
        }
        case 0x8002: case 0x8004: return;
        case 0x8006: mcp[r / 4 & 15] = v; return;
        case 0x8007:
            if (r == 0x60) sspControl[0] = v;
            else if (r == 0x64) sspControl[1] = v;
            else if (r == 0x6C) { if (sspIn.size() < 8) sspIn.push_back(reversed(mcu(reversed(uint8_t(v >> 8))))); else sspStatus |= 0x40; }
            else if (r == 0x74) sspStatus &= ~(v & 0x40);
            interrupts();
            return;
        case 0x9000:
            if (r < 0x10) match[r / 4] = v;
            else if (r == 0x10) clockBase = v - uint32_t(time());
            else if (r == 0x14) timerStatus &= ~v;
            else if (r == 0x1C) timerEnable = v & 15;
            interrupts();
            cpu.stop();                              // the next match may be sooner now
            return;
        case 0x9001:
            if (r == 0) rtcAlarm = v;
            else if (r == 4) { rtc = v; rtcNext = time() + TICKS; }
            else if (r == 8) rtcTrim = v;
            else if (r == 0x10) rtcStatus = (rtcStatus & ~(v & 3) & 3) | (v & 12);
            interrupts();
            return;
        case 0x9002:
            if (r == 4) power[1] &= ~v; else power[r / 4 & 7] = v;
            if (r == 0 && (v & 1)) goToSleep();
            return;
        case 0x9003:
            if (r == 0 && (v & 1)) { resetStatus = 2; cpu.reset(); memset(power, 0, sizeof power); icmr = 0; interrupts(); }
            else if (r == 4) resetStatus &= ~v;
            return;
        case 0x9004: {
            const uint32_t before = gpioLevels();
            switch (r) {
                case 0x04: gpioDir = v & 0x0FFFFFFF; gpioChanged(before); return;
                case 0x08: gpioOut |= v; gpioChanged(before); break;
                case 0x0C: gpioOut &= ~v; gpioChanged(before); break;
                case 0x10: gpioRise = v; return;
                case 0x14: gpioFall = v; return;
                case 0x18: gpioEdge &= ~v; interrupts(); return;
                case 0x1C: gpioAlt = v; return;
            }
            if ((r == 0x08 || r == 0x0C) && (v & 1u << SETTINGS_PIN)) chipState = 0;     // how the start-up code ends a command
            if ((v & 1u << 25) && r == 0x08) { mcuState = 0; mcuReply.clear(); }     // the end of a conversation
            return;
        }
        case 0x9005:
            if (r == 4) icmr = v; else if (r == 8) iclr = v; else if (r == 0xC) iccr = v;
            interrupts();
            return;
        case 0x9006: ppc[std::min(r / 4, 4u)] = v; return;
        case 0xA000: memory[r / 4 & 31] = v; return;
        case 0xB000: {
            const uint32_t n = r / 4 & 63;
            if ((r & 0x1F) == 4) dma[n] |= v; else if ((r & 0x1F) == 8) dma[n - 1] &= ~v; else dma[n] = v;
            return;
        }
        case 0xB010: lcd[r / 4 & 15] = v; return;
    }
    note("SA-1110", pa, v, true);
}

void Jornada::goToSleep() {
    if (log) log("asleep");
    sleeping = true;
    cpu.stop();
}

void Jornada::wake() {
    // From the reset vector, with the memory kept and a note of why.
    sleeping = false;
    uint32_t kept[8];
    memcpy(kept, power, sizeof kept);
    cpu.reset();
    sliceCycles = cpu.cycles();
    memcpy(power, kept, sizeof kept);
    power[0] = 0;
    power[1] = 0x11;                                 // pins are held, and why it slept
    resetStatus = 8;
    icmr = iclr = 0; timerEnable = 0;
    interrupts();
}

// ------------------------------------------------------------ the keyboard and touch controller

uint8_t Jornada::mcu(uint8_t v) {
    if (mcuState == 0) {
        mcuReply.clear();
        mcuAt = 0;
        switch (v) {
            case 0x90:
                mcuReply.push_back(uint8_t(std::min<size_t>(keyCodes.size(), 8)));
                for (int i = 0; i < 8 && !keyCodes.empty(); i++) { mcuReply.push_back(keyCodes.front()); keyCodes.erase(keyCodes.begin()); }
                break;
            case 0xA0: {
                // The touchscreen's own numbers, from edge to edge. Three samples, as it takes them.
                const int x = std::clamp(70 + penX * 884 / (WIDTH - 1), 0, 1023), y = std::clamp(70 + penY * 884 / (HEIGHT - 1), 0, 1023);
                for (int i = 0; i < 3; i++) mcuReply.push_back(uint8_t(x));
                for (int i = 0; i < 3; i++) mcuReply.push_back(uint8_t(y));
                mcuReply.push_back(uint8_t((x >> 8) * 0x15)); mcuReply.push_back(uint8_t((y >> 8) * 0x15));
                break;
            }
            case 0xC0: mcuReply = {0xFF, 0xFF, 0x0F}; break;  // both batteries full
            case 0xD0: mcuReply = {contrast}; break;
            case 0xD2: mcuReply = {brightness}; break;
            case 0xD1: case 0xD3: mcuState = v; return DUMMY;
            case 0xD8: case 0xD9: case 0xDF: case DUMMY: return DUMMY;
            default: { char s[50]; snprintf(s, sizeof s, "controller: command %02X", v); if (log) log(s); return DUMMY; }
        }
        if (!mcuReply.empty()) mcuState = 1;
        return DUMMY;
    }
    if (mcuState == 0xD1 || mcuState == 0xD3) { (mcuState == 0xD1 ? contrast : brightness) = v; mcuState = 0; return DUMMY; }
    const uint8_t r = mcuReply[mcuAt++];
    if (mcuAt >= mcuReply.size()) mcuState = 0;
    return r;
}

void Jornada::key(int code, bool down) { if (keyQueue.size() < 200) keyQueue.push_back({code & 0x7F, down}); }

void Jornada::type(char c) { if (typing.size() < 4000) typing += c; }

namespace {
// The key for a character, and whether it needs Shift (0x100) or Fn (0x200); 0 if there isn't one.
int keyFor(char c) {
    static const struct { int first; const char* plain; const char* shifted; } ROWS[] = {
        {0x11, "1234567890-=", "!@#$%^&*()_+"}, {0x21, "qwertyuiop\\", "QWERTYUIOP|"},
        {0x31, "asdfghjkl;", "ASDFGHJKL:"}, {0x4B, "'", "\""}, {0x41, "zxcvbnm,.", "ZXCVBNM<>"}, {0x78, "/", "?"}, {0x74, " ", ""},
    };
    if (!c) return 0;
    for (const auto& r : ROWS) {
        if (const char* f = strchr(r.plain, c)) return r.first + int(f - r.plain);
        if (const char* f = strchr(r.shifted, c)) return (r.first + int(f - r.shifted)) | 0x100;
    }
    switch (c) {
        case '\n': case '\r': return 0x4C;
        case '\t': return 0x51;
        case '~': return 0x211;
        case '`': return 0x212;
        case '{': return 0x22A;
        case '}': return 0x22B;
        case '[': return 0x23A;
        case ']': return 0x24B;
    }
    return 0;
}
}

void Jornada::pen(int x, int y, bool down) {
    penX = std::clamp(x, 0, WIDTH - 1);
    penY = std::clamp(y, 0, HEIGHT - 1);
    penWant = down;
    if (down) penDown = true;
}

// ------------------------------------------------------------ SA-1111

void Jornada::companionUpdate() { setGpio(COMPANION_PIN, (intStatus[0] & intEnable[0]) || (intStatus[1] & intEnable[1])); }
void Jornada::companionInterrupt(int n) { intStatus[n / 32] |= 1u << (n % 32); companionUpdate(); }

uint32_t Jornada::readCompanion(uint32_t a) {
    switch (a) {
        case 0x008: return 0x690CC200;
        case 0x400: return 0x10;                     // USB: a version, and no devices
        case 0x408: return companion[a / 4] & ~1u;
        case 0x60C: return 1 | 8 | 1u << 16 | 1u << 17;       // room to send, and the codec has answered
        case 0x610: return 1 | 8;
        case 0x634: return playStatus;
        case 0x638: return playStart[0]; case 0x63C: return playing && !(playStatus & 0x80) ? playLeft : playCount[0];
        case 0x640: return playStart[1]; case 0x644: return playing && (playStatus & 0x80) ? playLeft : playCount[1];
        case 0x810: return 4u | (chipIn.empty() ? 0 : 8) | 0x20;
        case 0x840: { if (chipIn.empty()) return 0; const uint8_t v = chipIn.front(); chipIn.erase(chipIn.begin()); return v; }
        case 0x1608: return intEnable[0]; case 0x160C: return intEnable[1];
        case 0x1610: return intPolarity[0]; case 0x1614: return intPolarity[1];
        case 0x161C: return intStatus[0]; case 0x1620: return intStatus[1];
        case 0x1808: {                               // a slot's bits are high when there's nothing in it
            uint32_t v = 0x3CFF;
            if (card.present()) { v &= ~(1u << 3 | 1u << 6); if (card.interrupting()) v &= ~2u; }     // a 3.3 volt card
            return v;
        }
    }
    return companion[a / 4];
}

void Jornada::writeCompanion(uint32_t a, uint32_t v) {
    companion[a / 4] = v;
    switch (a) {
        case 0x620: {                                // to the sound chip, by its control wires
            if ((companion[0x61C / 4] & 0xFC) != 0x14) return;
            if ((companion[0x61C / 4] & 3) == 0) {
                if (v >> 6 == 0) codecVolume = v & 63;
                else if (v >> 6 == 2) codecMute = v & 4;
            }
            return;
        }
        case 0x634:
            playStatus = (playStatus & 0xA8 & ~(v & 0x28)) | (v & 0x53);
            if (!(v & 1)) { playing = false; playStatus &= ~0x80u; }
            else if (!playing) startPlaying();
            return;
        case 0x638: playStart[0] = v; return;
        case 0x63C: playCount[0] = v & 0xFFFF; return;
        case 0x640: playStart[1] = v; return;
        case 0x644: playCount[1] = v & 0xFFFF; return;
        case 0x840: if (chipIn.size() < 8) chipIn.push_back(settingsChip(uint8_t(v))); return;
        case 0x1014: chipState = 0; return;          // and how Windows does
        case 0x1608: intEnable[0] = v; companionUpdate(); return;
        case 0x160C: intEnable[1] = v; companionUpdate(); return;
        case 0x1610: intPolarity[0] = v; return;
        case 0x1614: intPolarity[1] = v; return;
        case 0x161C: intStatus[0] &= ~v; companionUpdate(); return;
        case 0x1620: intStatus[1] &= ~v; companionUpdate(); return;
        case 0x1800: if (v & 2) { card.reset(); slotInterrupt(); } return;
        case 0x1624: intStatus[0] |= v; companionUpdate(); return;
        case 0x1628: intStatus[1] |= v; companionUpdate(); return;
    }
}

bool Jornada::insertCard(std::vector<uint8_t> image, uint64_t id) {
    CfCard c;
    if (!c.insert(std::move(image), id)) return false;
    if (stateCard == id && !card.present()) {        // it's the one that was in when this was saved
        stateCard = 0;
        card.image = std::move(c.image);
        card.id = id;
        return true;
    }
    if (card.present()) removeCard();
    cardWaiting = std::move(c.image);
    cardWaitingId = id;
    if (!slotWait) slotWait = 1;
    return true;
}

void Jornada::removeCard() {
    cardWaiting.clear();
    stateCard = 0;
    if (!card.present()) return;
    card.remove();
    slotChanged();
    slotWait = FPS * 2;
}

void Jornada::slotChanged() { slotWas = false; companionInterrupt(SLOT_DETECT); }

void Jornada::slotInterrupt() {
    const bool on = card.interrupting();
    if (on && !slotWas) companionInterrupt(SLOT_READY);
    slotWas = on;
}

uint8_t Jornada::settingsChip(uint8_t v) {
    if (companion[0x1014 / 4] & 1) return 0xFF;      // not selected
    switch (chipState) {
        case 0:
            chipCommand = v;
            if (v == 6) chipWritable = true;
            else if (v == 4) chipWritable = false;
            chipState = v == 3 || v == 2 ? 1 : 3;
            return 0xFF;
        case 1: chipAddress = v; chipState = 2; return 0xFF;
        case 2:
            if (chipCommand == 3) return settings[chipAddress++];
            if (chipWritable) settings[chipAddress++] = v;
            return 0xFF;
    }
    return chipCommand == 5 ? uint8_t(chipWritable ? 2 : 0) : 0xFF;
}

void Jornada::startPlaying() {
    const int b = playStatus & 0x80 ? 1 : 0;
    if (!(playStatus & (b ? 0x40 : 0x10))) {
        if (!(playStatus & (b ? 0x10 : 0x40))) return;
        playStatus ^= 0x80;
        startPlaying();
        return;
    }
    playAt = playStart[b];
    playLeft = playCount[b];
    if (!playing) playNext = 0;
    playing = playLeft >= 4;
    cpu.stop();
}

void Jornada::play(uint64_t ticks) {
    if (!playing) return;
    playNext += double(ticks) * playRate() / TICKS;
    while (playNext >= 1 && playing) {
        playNext -= 1;
        const uint32_t v = read(playAt & ~3u, 4);
        const int both = (int16_t(v) + int16_t(v >> 16)) / 2;
        playLast = int16_t(codecMute || codecVolume >= 62 ? 0 : both * (63 - std::max<int>(codecVolume, 1)) / 62);
        if (played.size() < RATE) played.push_back(playLast);
        playAt += 4;
        playLeft -= 4;
        if (playLeft >= 4) continue;
        const bool b = playStatus & 0x80;
        playStatus &= ~(b ? 0x40u : 0x10u);
        playStatus |= b ? 0x20 : 0x08;
        playStatus ^= 0x80;
        companionInterrupt(b ? AUDIO_B : AUDIO_A);
        playing = false;
        const double due = playNext;
        startPlaying();
        playNext = due;
    }
}

// ------------------------------------------------------------ running

uint64_t Jornada::untilNext() const {
    uint64_t t = TICKS / FPS;
    const uint32_t c = uint32_t(now) + clockBase;
    for (int i = 0; i < 4; i++) if (timerEnable >> i & 1) { const uint32_t d = match[i] - c; if (d && d < t) t = d; }
    if (rtcNext > now) t = std::min(t, rtcNext - now);
    if (playing) t = std::min<uint64_t>(t, uint64_t(playLeft / 4 * double(TICKS) / playRate()) + 1);
    return std::max<uint64_t>(t, 1);
}

void Jornada::advance(uint64_t ticks) {
    const uint32_t c = uint32_t(now) + clockBase;
    for (int i = 0; i < 4; i++) { const uint32_t d = match[i] - c; if (d && d <= ticks) timerStatus |= 1u << i; }
    now += ticks;
    play(ticks);
    while (now >= rtcNext) {
        rtcNext += TICKS;
        rtc++;
        if (rtcStatus & 8) rtcStatus |= 2;
        if (rtc == rtcAlarm && (rtcStatus & 4)) rtcStatus |= 1;
    }
    interrupts();
}

void Jornada::runFrame(std::vector<int16_t>& audio) {
    if (stateCard) { stateCard = 0; if (!card.present()) { card.remove(); slotChanged(); slotWait = FPS * 2; } }   // its card has gone
    if (slotWait) slotWait--;
    else if (!cardWaiting.empty()) { card.insert(std::move(cardWaiting), cardWaitingId); cardWaiting.clear(); slotChanged(); }
    if (!typing.empty() && keyQueue.empty() && !sleeping && --typeWait <= 0) {
        const int k = keyFor(typing[0]), with = k & 0x100 ? 0x53 : 0x66;
        typing.erase(0, 1);
        typeWait = 2;
        if (k) {
            if (k > 0xFF) key(with, true);
            key(k, true); key(k, false);
            if (k > 0xFF) key(with, false);
        }
    }
    // One thing from the keyboard at a time, once the last has been taken.
    if (!keyQueue.empty() && keyCodes.empty()) {
        const auto [code, down] = keyQueue.front();
        keyQueue.erase(keyQueue.begin());
        if (sleeping) { if (down && code == 0x7F) wake(); }
        else {
            keyCodes.push_back(uint8_t(code | (down ? 0 : 0x80)));
            setGpio(KEYBOARD_PIN, false);
            setGpio(KEYBOARD_PIN, true);
        }
    }
    // The pen's pin is low while it's down, with a pulse for each new sample.
    if (!penWant && penWas && penFrames >= 2) penDown = false;   // the quickest taps are held long enough to notice
    if (penDown != penWas) { penWas = penDown; penFrames = 0; setGpio(PEN_PIN, !penDown); }
    else if (penDown) { penFrames++; setGpio(PEN_PIN, true); setGpio(PEN_PIN, false); }

    cyclesPerTick = 206438400.0 / TICKS * pace / 100;
    const uint64_t end = now + TICKS / FPS;
    uint64_t rested = 0;
    if (rom.empty() || sleeping) advance(end - now);
    while (now < end && !sleeping) {
        const uint64_t want = std::min(untilNext(), end - now);
        sliceCycles = cpu.cycles();
        const bool wasHalted = cpu.halted();
        cpu.run(std::max<uint64_t>(1, uint64_t(double(want) * cyclesPerTick)));
        const uint64_t took = std::max<uint64_t>(1, uint64_t(double(cpu.cycles() - sliceCycles) / cyclesPerTick));
        if (wasHalted && cpu.halted()) rested += took;
        sliceCycles = cpu.cycles();
        advance(took);
    }
    idleShare = int(rested * 100 / (TICKS / FPS));

    // Sound, from whatever rate it's playing at to ours.
    const double step = playRate() / RATE;
    for (int i = 0; i < RATE / FPS; i++) {
        const size_t at = size_t(mixAt);
        audio.push_back(at < played.size() ? played[at] : int16_t(0));
        if (at < played.size()) mixAt += step;
    }
    const size_t used = std::min(size_t(mixAt), played.size());
    played.erase(played.begin(), played.begin() + long(used));
    mixAt -= double(used);
    if (!playing && played.empty()) mixAt = 0;
    if (sleeping) std::fill(fb, fb + WIDTH * HEIGHT, 0xFF101210u); else display.draw(fb);
}
