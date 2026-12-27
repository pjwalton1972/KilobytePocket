// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The work behind bios/bios.asm: the PC BIOS's services, written from the
// documented interface. The registers are the caller's; the flags it gets back
// are on the stack, waiting for the IRET.
#include "lx200.h"
#include "bios_image.inc"
#include <algorithm>
#include <cstring>
#include <ctime>

namespace {
const uint8_t MODES[8] = {0x2C, 0x28, 0x2D, 0x29, 0x2A, 0x2E, 0x1E, 0x29};     // the CGA's mode register
constexpr int VIDEO = 0xF0A4;
constexpr uint32_t STACK_FLAGS = 4;
uint8_t bcd(int v) { return uint8_t(v / 10 << 4 | v % 10); }
}

void Lx200::callerFlag(uint16_t f, bool on) {
    const uint32_t a = cpu.linear(I8088::SS, uint16_t(cpu.r[I8088::SP] + STACK_FLAGS + (f >= 0x100 ? 1 : 0)));
    const uint8_t bit = uint8_t(f >= 0x100 ? f >> 8 : f);
    write(a, on ? read(a) | bit : read(a) & uint8_t(~bit));
}

void Lx200::service(int n) {
    switch (n) {
        case 0: start(); break;
        case 1: video(); break;
        case 2: cpu.r[I8088::AX] = word(0x410); break;
        case 3: cpu.r[I8088::AX] = word(0x413); break;
        case 4: diskService(); break;
        case 5: serialService(); break;
        case 6: keyService(); break;
        case 7: setAh(0x01); break;                  // INT 17h: nor a printer
        case 8: clockService(); break;
        case 9:
            if (ah() == 0x86) {                      // wait CX:DX microseconds
                if (waitUntil < 0) waitUntil = now + int64_t(uint32_t(cpu.r[I8088::CX]) << 16 | cpu.r[I8088::DX]) * CLOCK / 1000000;
                if (now < waitUntil) { cpu.ip++; cpu.flags |= I8088::IF; break; }
                waitUntil = -1;
                callerFlag(I8088::CF, false);
            } else if (cpu.r[I8088::AX] == 0x4DD4) { // "is this an HP palmtop?"
                cpu.r[I8088::BX] = 0x4850; cpu.r[I8088::CX] = 0x0102; cpu.r[I8088::DX] = 0x0201;
                callerFlag(I8088::CF, false);
            } else if (ah() == 0x47 || ah() == 0x62) { setAl(8); callerFlag(I8088::CF, false); }       // contrast
            else if (ah() >= 0x45 && ah() <= 0x4E && ah() != 0x4D) callerFlag(I8088::CF, false);      // power, volume, serial
            else if (ah() == 0x88) { cpu.r[I8088::AX] = 0; callerFlag(I8088::CF, false); }
            else { if (ah() != 0x4F) setAh(0x86); callerFlag(I8088::CF, true); }
            break;
        case 10: {
            uint32_t t = word(0x46C) | uint32_t(word(0x46E)) << 16;
            if (++t >= 0x1800B0) { t = 0; ram[0x470]++; }
            setWord(0x46C, t & 0xFFFF); setWord(0x46E, t >> 16);
            break;
        }
        case 11: keyInterrupt(); break;
        case 14: graphics(); break;
        case 15: packetService(); break;
        case 12: if (boot()) return; break;
        case 13:
            for (const char* s = nothing(); *s; s++) teletype(uint8_t(*s), 0, 7, false);
            waited = true;
            break;
    }
}

// INT 14h. A byte that hasn't come is a timeout at once: programs that use this ask first.
void Lx200::serialService() {
    if (cpu.r[I8088::DX]) { setAh(0x80); return; }
    auto status = [&] { return uint8_t(com.in(5)); };
    switch (ah()) {
        case 0: {
            static const uint16_t DIVISORS[8] = {1047, 768, 384, 192, 96, 48, 24, 12};
            const uint16_t d = DIVISORS[al() >> 5];
            com.out(3, 0x80); com.out(0, uint8_t(d)); com.out(1, uint8_t(d >> 8));
            com.out(3, al() & 0x1F); com.out(1, 0); com.out(4, 3);
            break;
        }
        case 1: com.out(4, com.in(4) | 3); com.out(0, al()); ports(now); setAh(status()); return;
        case 2: com.out(4, com.in(4) | 1); ports(now); if (status() & 1) { setAl(com.in(0)); setAh(0); } else setAh(0x80); return;
        case 3: ports(now); break;
        default: setAh(0x80); return;
    }
    ports(now);
    setAh(status()); setAl(com.in(6));
}

// Which program the packet that's waiting is for. If it isn't for any, it's gone.
bool Lx200::netWaiting() {
    while (const auto* f = net.waiting()) {
        for (packetFor = 0; packetFor < 6; packetFor++) { const Handle& h = handles[packetFor]; if (h.used && !memcmp(h.type, f->data() + 12, size_t(h.size))) return true; }
        net.taken();
    }
    packetFor = -1;
    return false;
}

// INT 60h: the packet driver specification's calls, and two that are the BIOS's own.
void Lx200::packetService() {
    auto& r = cpu.r;
    using C = I8088;
    auto fail = [&](int e) { cpu.setR8(6, uint8_t(e)); callerFlag(C::CF, true); };       // DH
    auto at = [&](int seg, uint16_t o) { return cpu.linear(seg, o); };
    if (r[C::AX] == 0x5A01) {
        r[C::DX] = 0;
        if (!netWaiting()) { irq(3, false); return; }
        const Handle& h = handles[packetFor];
        r[C::DX] = h.seg; r[C::BP] = h.at; r[C::BX] = uint16_t(packetFor + 1);
        r[C::CX] = uint16_t(net.waiting()->size());
        return;
    }
    if (r[C::AX] == 0x5A02) {
        const auto* f = net.waiting();
        if (!f || !(cpu.sr[C::ES] | r[C::DI])) r[C::DX] = 0;
        else {
            for (size_t i = 0; i < f->size(); i++) write(at(C::ES, uint16_t(r[C::DI] + i)), (*f)[i]);
            cpu.sr[C::DS] = cpu.sr[C::ES]; r[C::SI] = r[C::DI];
        }
        if (f) net.taken();
        return;
    }
    callerFlag(C::CF, false);
    const int n = r[C::BX] - 1;
    const bool good = n >= 0 && n < 6 && handles[n].used;
    switch (ah()) {
        case 1: {                                    // what it is: Ethernet, from the BIOS's own memory
            static const char NAME[] = "Pocket";
            memcpy(rom + 0xFF00, NAME, sizeof NAME);
            r[C::BX] = 11; r[C::CX] = 0x0100; r[C::DX] = 1; cpu.sr[C::DS] = 0xF000; r[C::SI] = 0xFF00; setAl(1);
            return;
        }
        case 2: {
            const int size = r[C::CX];
            if (al() != 1) { fail(2); return; }
            if (r[C::BX] != 0xFFFF && r[C::BX] != 1) { fail(3); return; }
            if (size > 8) { fail(5); return; }
            Handle h{};
            for (int i = 0; i < size; i++) h.type[i] = read(at(C::DS, uint16_t(r[C::SI] + i)));
            h.size = size; h.seg = cpu.sr[C::ES]; h.at = r[C::DI]; h.used = true;
            int room = -1;
            for (int i = 0; i < 6; i++) if (!handles[i].used) { if (room < 0) room = i; } else if (handles[i].size == size && !memcmp(handles[i].type, h.type, size_t(size))) { fail(10); return; }
            if (room < 0) { fail(9); return; }
            if (com.inUse()) com.out(4, 0);          // whatever had the port has left it open
            handles[room] = h;
            pic.imr &= uint8_t(~8); noticed();
            net.use(true);
            r[C::AX] = uint16_t(room + 1);
            return;
        }
        case 3: {
            if (!good) { fail(1); return; }
            handles[n].used = false;
            bool any = false;
            for (const Handle& h : handles) any |= h.used;
            if (!any) net.use(false);
            return;
        }
        case 4: {
            const int size = r[C::CX];
            if (size > 1514) { fail(12); return; }
            std::vector<uint8_t> f(size_t(size) + 0);
            for (int i = 0; i < size; i++) f[size_t(i)] = read(at(C::DS, uint16_t(r[C::SI] + i)));
            net.sendFrame(f.data(), f.size());
            ports(now);
            return;
        }
        case 5: fail(7); return;                     // it can't be taken out of memory
        case 6:
            if (!good) { fail(1); return; }
            if (r[C::CX] < 6) { fail(9); return; }
            for (int i = 0; i < 6; i++) write(at(C::ES, uint16_t(r[C::DI] + i)), NetCard::ME[i]);
            r[C::CX] = 6;
            return;
        case 7: if (!good) fail(1); return;
        case 20: if (r[C::CX] != 3 && r[C::CX] != 2) fail(8); return;
        case 21: r[C::AX] = 3; return;
        default: fail(11); return;
    }
}

void Lx200::start() {
    const uint8_t* t = rom + BIOS_TABLE;
    auto handler = [&](int i) { return unsigned(t[i * 2] | t[i * 2 + 1] << 8); };
    enum { I10, I11, I12, I13, I14, I15, I16, I17, I18, I19, I1A, I8, I9, IRQN, NONE, I5F, PKT, PKTIRQ };
    for (int i = 0; i < 256; i++) { setWord(uint32_t(i * 4), handler(NONE)); setWord(uint32_t(i * 4 + 2), 0xF000); }
    auto vec = [&](int n, unsigned at) { setWord(uint32_t(n * 4), at); };
    for (int i = 0x0A; i <= 0x0F; i++) vec(i, handler(IRQN));
    vec(0x0B, handler(PKTIRQ));
    vec(8, handler(I8)); vec(9, handler(I9));
    for (int i = 0; i <= 10; i++) vec(0x10 + i, handler(I10 + i));
    vec(0x5F, handler(I5F));
    vec(0x1D, VIDEO); vec(0x1E, 0xEFC7); vec(0x1F, 0xE000);
    for (int i = 0x60; i < 0x68; i++) { vec(i, 0); setWord(uint32_t(i * 4 + 2), 0); }   // for programs to claim
    vec(0x60, handler(PKT)); setWord(0x60 * 4 + 2, 0xF000);

    setWord(0x400, 0x3F8);
    setWord(0x410, 0x0221);                          // one floppy drive, 80 column CGA, a serial port
    setWord(0x413, 640);
    setWord(0x41A, 0x1E); setWord(0x41C, 0x1E); setWord(0x480, 0x1E); setWord(0x482, 0x3E);
    ram[0x475] = uint8_t(disks[INTERNAL].there() + (disks[INTERNAL].there() && disks[BIGCARD].there()));
    const std::time_t clock = std::time(nullptr);
    std::tm tm{};
    localtime_r(&clock, &tm);
    const uint32_t ticks = uint32_t((tm.tm_hour * 3600 + tm.tm_min * 60 + std::min(tm.tm_sec, 59)) * double(PIT_CLOCK) / 65536);
    setWord(0x46C, ticks & 0xFFFF); setWord(0x46E, ticks >> 16);

    pitWrite(3, 0x36); pitWrite(0, 0); pitWrite(0, 0);
    pitWrite(3, 0xB6); pitWrite(2, 0x33); pitWrite(2, 0x05);
    out(0x20, 0x13); out(0x21, 0x08); out(0x21, 0x09);
    pic.imr = 0xBC;                                  // the timer, the keyboard and the disk
    noticed();
    portB = 0x48;
    setMode(3);
}

// ------------------------------------------------------------ INT 10h: the screen

void Lx200::setMode(int mode) {
    const bool keep = mode & 0x80;
    mode &= 0x7F;
    if (mode > 6) mode = 3;
    const int set = mode < 2 ? 0 : mode < 4 ? 1 : 2;
    memcpy(crtc, rom + VIDEO + set * 16, 16);
    cgaMode = MODES[mode];
    cgaColour = mode == 6 ? 0x3F : 0x30;
    if (!keep) for (int i = 0; i < 0x4000; i += 2) { vram[i] = mode < 4 ? ' ' : 0; vram[i + 1] = mode < 4 ? 7 : 0; }
    bda[0x49] = uint8_t(mode);
    setWord(0x44A, mode < 2 || mode == 4 || mode == 5 ? 40 : 80);
    setWord(0x44C, mode < 2 ? 0x800 : mode < 4 ? 0x1000 : 0x4000);
    setWord(0x44E, 0);
    memset(bda + 0x50, 0, 16);
    setWord(0x460, 0x0607);
    bda[0x62] = 0;
    setWord(0x463, 0x3D4);
    bda[0x65] = cgaMode; bda[0x66] = cgaColour;
    bda[0x84] = 24;
    bda[0x9F] = uint8_t(mode & 1 ? 3 : 2);
    graphicsReset();
}

void Lx200::showCursor() {
    const int page = bda[0x62];
    const unsigned at = word(0x44E) / 2u + bda[0x51 + page * 2] * word(0x44A) + bda[0x50 + page * 2];
    crtc[14] = uint8_t(at >> 8); crtc[15] = uint8_t(at);
}

void Lx200::moveCursor(int page, int row, int col) {
    page &= 7;
    bda[0x50 + page * 2] = uint8_t(col); bda[0x51 + page * 2] = uint8_t(row);
    if (page == bda[0x62]) showCursor();
}

void Lx200::plot(int x, int y, int colour) {
    if (x < 0 || y < 0 || y >= 200) return;
    const bool fine = bda[0x49] == 6;
    if (x >= (fine ? 640 : 320)) return;
    uint8_t& b = vram[(y & 1) * 0x2000 + y / 2 * 80 + x / (fine ? 8 : 4)];
    const int shift = fine ? 7 - (x & 7) : 6 - (x & 3) * 2, mask = fine ? 1 : 3;
    if (colour & 0x80) b ^= uint8_t((colour & mask) << shift);
    else b = uint8_t((b & ~(mask << shift)) | (colour & mask) << shift);
}

int Lx200::pixel(int x, int y) const {
    const bool fine = bda[0x49] == 6;
    if (y >= 200 || x >= (fine ? 640 : 320)) return 0;
    const uint8_t b = vram[(y & 1) * 0x2000 + y / 2 * 80 + x / (fine ? 8 : 4)];
    return fine ? b >> (7 - (x & 7)) & 1 : b >> (6 - (x & 3) * 2) & 3;
}

void Lx200::drawChar(int row, int col, uint8_t c, int colour) {
    uint32_t at = 0xFFA6E + c * 8u;                  // characters from 128 are wherever INT 1Fh says
    if (c >= 128) at = ((uint32_t(word(0x7E)) << 4) + word(0x7C) + (c - 128) * 8u) & 0xFFFFF;
    for (int y = 0; y < 8; y++) {
        const uint8_t bits = read(at + uint32_t(y));
        for (int x = 0; x < 8; x++) {
            const int on = bits >> (7 - x) & 1;
            if (colour & 0x80) { if (on) plot(col * 8 + x, row * 8 + y, colour); }
            else plot(col * 8 + x, row * 8 + y, on ? colour : 0);
        }
    }
}

void Lx200::put(int page, int row, int col, uint8_t c, int attr, bool keepAttr) {
    if (bda[0x49] >= 4) { drawChar(row, col, c, attr); return; }
    const unsigned at = unsigned(page & 7) * word(0x44C) + unsigned(row * word(0x44A) + col) * 2;
    vram[at & 0x3FFF] = c;
    if (!keepAttr) vram[(at + 1) & 0x3FFF] = uint8_t(attr);
}

void Lx200::scroll(int lines, uint8_t attr, int top, int left, int bottom, int right) {
    const int columns = word(0x44A);
    bottom = std::min(bottom, 24); right = std::min(right, columns - 1);
    if (top > bottom || left > right) return;
    const int height = bottom - top + 1;
    int n = std::abs(lines);
    if (!n || n > height) n = height;
    const bool up = lines >= 0, graphics = bda[0x49] >= 4;
    const int bytes = graphics && bda[0x49] != 6 ? 2 : 1;
    for (int i = 0; i < height; i++) {
        const int to = up ? top + i : bottom - i, from = up ? to + n : to - n;
        const bool blank = i >= height - n;
        if (graphics) {
            for (int y = 0; y < 8; y++) {
                auto line = [&](int r) { const int l = r * 8 + y; return vram + (l & 1) * 0x2000 + l / 2 * 80 + left * bytes; };
                if (blank) memset(line(to), attr, size_t((right - left + 1) * bytes));
                else memcpy(line(to), line(from), size_t((right - left + 1) * bytes));
            }
        } else for (int c = left; c <= right; c++) {
            const unsigned page = word(0x44E);
            const unsigned d = page + unsigned(to * columns + c) * 2, s = page + unsigned(from * columns + c) * 2;
            vram[d & 0x3FFF] = blank ? ' ' : vram[s & 0x3FFF];
            vram[(d + 1) & 0x3FFF] = blank ? attr : vram[(s + 1) & 0x3FFF];
        }
    }
}

void Lx200::teletype(uint8_t c, int page, int colour, bool useColour) {
    page &= 7;
    int col = bda[0x50 + page * 2], row = bda[0x51 + page * 2];
    const int columns = word(0x44A);
    if (c == 7) return;                              // the bell: quiet, for now
    if (c == 8) { if (col) col--; }
    else if (c == 13) col = 0;
    else if (c == 10) row++;
    else {
        put(page, row, col, c, colour, !useColour && bda[0x49] < 4);
        if (++col >= columns) { col = 0; row++; }
    }
    if (row > 24) {
        const unsigned at = unsigned(page) * word(0x44C) + unsigned(24 * columns) * 2 + 1;
        scroll(1, bda[0x49] < 4 ? vram[at & 0x3FFF] : 0, 0, 0, 24, columns - 1);
        row = 24;
    }
    moveCursor(page, row, col);
}

void Lx200::video() {
    const int page = cpu.r8(7) & 7;                  // BH
    const uint8_t bl = cpu.r8(3), dh = cpu.r8(6), dl = cpu.r8(2), ch = cpu.r8(5), cl = cpu.r8(1);
    uint16_t* r = cpu.r;
    switch (ah()) {
        case 0x00: setMode(al()); break;
        case 0x01: crtc[10] = ch; crtc[11] = cl; setWord(0x460, unsigned(ch << 8 | cl)); break;
        case 0x02: moveCursor(page, dh, dl); break;
        case 0x03: r[I8088::DX] = word(uint32_t(0x450 + page * 2)); r[I8088::CX] = word(0x460); break;
        case 0x04: setAh(0); break;                  // no light pen
        case 0x05: {
            const int p = al() & 7;
            bda[0x62] = uint8_t(p);
            const unsigned at = unsigned(p) * word(0x44C);
            setWord(0x44E, at);
            crtc[12] = uint8_t(at >> 9); crtc[13] = uint8_t(at >> 1);
            showCursor();
            break;
        }
        case 0x06: case 0x07: {
            const int n = al();
            scroll(ah() == 6 ? n : n ? -n : 25, cpu.r8(7), ch, cl, dh, dl);
            break;
        }
        case 0x08: {
            const int col = bda[0x50 + page * 2], row = bda[0x51 + page * 2];
            if (bda[0x49] < 4) {
                const unsigned at = unsigned(page) * word(0x44C) + unsigned(row * word(0x44A) + col) * 2;
                r[I8088::AX] = uint16_t(vram[at & 0x3FFF] | vram[(at + 1) & 0x3FFF] << 8);
                break;
            }
            setAl(0);
            for (int c = 0; c < 128; c++) {
                bool same = true;
                for (int y = 0; y < 8 && same; y++) {
                    uint8_t b = 0;
                    for (int x = 0; x < 8; x++) b = uint8_t(b << 1 | (pixel(col * 8 + x, row * 8 + y) != 0));
                    same = b == rom[0xFA6E + c * 8 + y];
                }
                if (same) { setAl(uint8_t(c)); break; }
            }
            break;
        }
        case 0x09: case 0x0A: {
            int col = bda[0x50 + page * 2], row = bda[0x51 + page * 2];
            const int columns = word(0x44A);
            for (int n = r[I8088::CX]; n > 0 && row < 25; n--) {
                put(page, row, col, al(), bl, ah() == 0x0A);
                if (++col >= columns) { col = 0; row++; }
            }
            break;
        }
        case 0x0B:
            if (cpu.r8(7) == 0) cgaColour = uint8_t((cgaColour & 0xE0) | (bl & 0x1F));
            else cgaColour = uint8_t((cgaColour & 0xDF) | (bl & 1) << 5);
            bda[0x66] = cgaColour;
            break;
        case 0x0C: plot(r[I8088::CX], r[I8088::DX], al()); break;
        case 0x0D: setAl(uint8_t(pixel(r[I8088::CX], r[I8088::DX]))); break;
        case 0x0E: teletype(al(), bda[0x62], bl, false); break;
        case 0x0F: r[I8088::AX] = uint16_t(bda[0x49] | word(0x44A) << 8); cpu.setR8(7, bda[0x62]); break;
        case 0x13: {
            const int col = bda[0x50 + page * 2], row = bda[0x51 + page * 2];
            const uint8_t how = al();
            uint16_t at = r[I8088::BP];
            moveCursor(page, dh, dl);
            for (int n = r[I8088::CX]; n > 0; n--) {
                const uint8_t c = read(cpu.linear(I8088::ES, at++));
                const uint8_t a = how & 2 ? read(cpu.linear(I8088::ES, at++)) : bl;
                teletype(c, page, a, true);
            }
            if (!(how & 1)) moveCursor(page, row, col);
            break;
        }
        default: break;                              // EGA and VGA calls: no answer means there isn't one
    }
}

// ------------------------------------------------------------ INT 13h: the drives

bool Lx200::isHardDisk(const std::vector<uint8_t>& d) {
    if (d.size() <= 2949120 || d[510] != 0x55 || d[511] != 0xAA) return false;
    for (int i = 0; i < 4; i++) if (d[size_t(0x1BE + i * 16 + 4)]) return true;
    return false;
}

bool Lx200::setDisk(int n, std::vector<uint8_t> image) {
    Disk d;
    d.data = std::move(image);
    const size_t size = d.data.size();
    if (n == CARD) {
        if (size % 512 || !floppy(d, uint32_t(size / 512))) return false;
        cardChanged = true;
    } else {
        if (!isHardDisk(d.data)) return false;
        disks[n] = Disk();
        if (!geometry(n, d.data.data(), uint32_t(size / 512))) return false;
        d.cyls = disks[n].cyls; d.heads = disks[n].heads; d.spt = disks[n].spt;
    }
    disks[n] = std::move(d);
    return true;
}

bool Lx200::floppy(Disk& d, uint32_t sectors) {
    static const struct { uint32_t size; int c, h, s; } SIZES[] = {
        {320, 40, 1, 8}, {360, 40, 1, 9}, {640, 40, 2, 8}, {720, 40, 2, 9}, {1440, 80, 2, 9}, {2400, 80, 2, 15}, {2880, 80, 2, 18}, {5760, 80, 2, 36}};
    for (auto& s : SIZES) if (s.size == sectors) { d.cyls = s.c; d.heads = s.h; d.spt = s.s; return true; }
    return false;
}

// The shape that a hard disk's partitions were made for.
bool Lx200::geometry(int n, const uint8_t* mbr, uint32_t sectors) {
    Disk& d = disks[n];
    d.spt = 0;
    for (int i = 0; i < 4 && !d.spt; i++) {
        const uint8_t* e = mbr + 0x1BE + i * 16;
        if (e[4] && (e[6] & 63)) { d.heads = e[5] + 1; d.spt = e[6] & 63; }
    }
    if (!d.spt) return false;
    d.cyls = int(std::min<uint32_t>(1024, sectors / uint32_t(d.heads * d.spt)));
    return true;
}

void Lx200::diskService() {
    const uint8_t dl = cpu.r8(2), fn = ah();
    const int n = dl == 0 ? CARD : dl == 0x80 ? INTERNAL : dl == 0x81 ? BIGCARD : -1;
    auto done = [&](int status) {
        diskStatus = uint8_t(status);
        ram[dl & 0x80 ? 0x474 : 0x441] = diskStatus;
        setAh(diskStatus);
        callerFlag(I8088::CF, status != 0);
    };
    if (fn == 0x01) { const uint8_t s = diskStatus; setAh(s); callerFlag(I8088::CF, s != 0); return; }
    if (n < 0) { done(fn == 0x08 || fn == 0x15 ? 0x01 : 0x80); if (fn == 0x15) setAh(0); return; }
    Disk& d = disks[n];
    const bool there = d.there();
    uint16_t* r = cpu.r;
    switch (fn) {
        case 0x00: case 0x0D: done(0); return;
        case 0x02: case 0x03: case 0x04: {
            if (!there) { setAl(0); done(n == CARD ? 0x80 : 0x01); return; }
            if (n == CARD && cardChanged) { cardChanged = false; setAl(0); done(0x06); return; }
            const int cyl = cpu.r8(5) | (cpu.r8(1) & 0xC0) << 2, sector = cpu.r8(1) & 63, head = cpu.r8(6), count = al();
            if (!sector || sector > d.spt || head >= d.heads || cyl >= d.cyls) { setAl(0); done(0x04); return; }
            uint32_t at = uint32_t((cyl * d.heads + head) * d.spt + sector - 1);
            int k = 0;
            if (d.outside) {
                for (; k < count && at < d.outside; k++, at++) {
                    uint8_t b[512];
                    if (fn == 3) for (int i = 0; i < 512; i++) b[i] = read(cpu.linear(I8088::ES, uint16_t(r[I8088::BX] + k * 512 + i)));
                    if (fn != 4 && !driveSector(n, at, b, fn == 3)) break;
                    if (fn == 2) for (int i = 0; i < 512; i++) write(cpu.linear(I8088::ES, uint16_t(r[I8088::BX] + k * 512 + i)), b[i]);
                }
            } else for (; k < count && at < d.sectors(); k++, at++) for (int i = 0; i < 512; i++) {
                const uint32_t a = cpu.linear(I8088::ES, uint16_t(r[I8088::BX] + k * 512 + i));
                if (fn == 2) write(a, d.data[size_t(at) * 512 + size_t(i)]);
                else if (fn == 3) d.data[size_t(at) * 512 + size_t(i)] = read(a);
            }
            if (fn == 3 && k) d.dirty = true;
            setAl(uint8_t(k));
            done(k == count ? 0 : fn == 3 && d.outside ? 0x03 : 0x04);       // (3: it's protected)
            return;
        }
        case 0x05: {                                 // format a track: the sectors are always there, so blank them
            if (!there) { done(0x80); return; }
            if (d.outside && !d.plain) { done(0x01); return; }
            const int cyl = cpu.r8(5) | (cpu.r8(1) & 0xC0) << 2, head = cpu.r8(6);
            if (head >= d.heads || cyl >= d.cyls) { done(0x04); return; }
            if (d.outside) {
                uint8_t b[512];
                memset(b, 0xF6, 512);
                for (int i = 0; i < d.spt; i++) if (!driveSector(n, uint32_t((cyl * d.heads + head) * d.spt + i), b, true)) { done(0x04); return; }
                done(0);
                return;
            }
            memset(&d.data[size_t((cyl * d.heads + head) * d.spt) * 512], 0xF6, size_t(d.spt) * 512);
            d.dirty = true;
            done(0);
            return;
        }
        case 0x08: {
            if (!there && n != CARD) { done(0x07); return; }
            const int c = there ? d.cyls - 1 : 79, h = there ? d.heads - 1 : 1, s = there ? d.spt : 18;
            r[I8088::CX] = uint16_t((c & 0xFF) << 8 | (c >> 2 & 0xC0) | s);
            r[I8088::DX] = uint16_t(h << 8 | (n == CARD ? 1 : ram[0x475]));
            if (n == CARD) {
                cpu.setR8(3, uint8_t(s <= 9 ? (c > 41 ? 3 : 1) : s == 15 ? 2 : s == 18 ? 4 : 5));
                cpu.sr[I8088::ES] = 0xF000; r[I8088::DI] = 0xEFC7;
            }
            done(0);
            return;
        }
        case 0x15:
            if (n == CARD) { done(0); setAh(2); return; }
            if (!there) { done(0); setAh(0); return; }
            { const uint32_t total = uint32_t(d.cyls * d.heads * d.spt); r[I8088::CX] = uint16_t(total >> 16); r[I8088::DX] = uint16_t(total); }
            done(0);
            setAh(3);
            return;
        case 0x16:                                   // has the card been changed?
            if (n != CARD) { done(0x01); return; }
            if (!there) { done(0x80); return; }
            done(cardChanged ? 0x06 : 0);
            cardChanged = false;
            return;
        case 0x09: case 0x0C: case 0x10: case 0x11: case 0x14: case 0x17: case 0x18: done(there ? 0 : 0x80); return;
        default: done(0x01);
    }
}

bool Lx200::boot() {
    return bootFrom(disks[INTERNAL].there() ? INTERNAL : CARD);
}

bool Lx200::bootFrom(int n) {
    const uint8_t dl = n == CARD ? 0 : 0x80;
    uint8_t d[512];
    if (disks[n].outside) { if (!driveSector(n, 0, d, false)) return false; }
    else { if (disks[n].data.size() < 512) return false; memcpy(d, disks[n].data.data(), 512); }
    if (d[510] != 0x55 || d[511] != 0xAA) return false;
    cardChanged = false;
    memcpy(ram + 0x7C00, d, 512);
    for (int i = 0; i < 4; i++) cpu.sr[i] = 0;
    cpu.r[I8088::SP] = 0x7C00;
    cpu.r[I8088::DX] = dl;
    cpu.ip = 0x7C00;
    cpu.flags |= I8088::IF;
    return true;
}

// ------------------------------------------------------------ INT 9 and INT 16h: keys

namespace {
const char PLAIN[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
const char SHIFTED[] = "\0\033!@#$%^&*()_+\b\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
const char PAD[] = "789-456+1230.";
}

void Lx200::keyInterrupt() {
    const uint8_t code = kbLatch, key = code & 0x7F;
    const bool down = !(code & 0x80);
    kbFull = false;                                  // as the pulse on port 61h does
    irq(1, false);
    out(0x20, 0x20);
    uint8_t& flags = bda[0x17];
    uint8_t& held = bda[0x18];
    auto hold = [&](uint8_t bit) { if (down) flags |= bit; else flags &= uint8_t(~bit); };
    auto lock = [&](uint8_t bit) { if (down && !(held & bit)) flags ^= bit; if (down) held |= bit; else held &= uint8_t(~bit); };
    switch (key) {
        case 0x2A: hold(2); return;
        case 0x36: hold(1); return;
        case 0x1D: hold(4); return;
        case 0x38:
            hold(8);
            if (!down && bda[0x19]) {                // a character typed by its number
                const unsigned c = bda[0x19];
                bda[0x19] = 0;
                const unsigned tail = word(0x41C), next = tail + 2 >= word(0x482) ? word(0x480) : tail + 2;
                if (next != word(0x41A)) { setWord(0x400 + tail, c); setWord(0x41C, next); }
            }
            return;
        case 0x3A: lock(0x40); return;
        case 0x45: lock(0x20); return;
        case 0x46:
            if (down && (flags & 4)) { bda[0x71] = 0x80; setWord(0x41A, word(0x480)); setWord(0x41C, word(0x480)); cpu.ip += 1; return; }
            lock(0x10);
            return;
    }
    if (!down) return;
    const bool shift = flags & 3, ctrl = flags & 4, alt = flags & 8;
    if (ctrl && alt && key == 0x53) { cpu.sr[I8088::CS] = 0xF000; cpu.ip = 0; booting = true; waited = false; memset(ram + 0x400, 0, 0x100); return; }
    int c = -1;                                      // scan code and character, as INT 16h gives them
    if (key == 0x37 && shift) { cpu.ip += 4; return; }
    if (key >= 0x47 && key <= 0x53) {
        const char p = PAD[key - 0x47];
        if (alt) { if (p >= '0' && p <= '9') bda[0x19] = uint8_t(bda[0x19] * 10 + p - '0'); return; }
        const bool digits = shift != bool(flags & 0x20);
        if (p == '-' || p == '+') c = key << 8 | p;
        else if (ctrl) {
            static const uint8_t WITH[] = {0x77, 0, 0x84, 0, 0x73, 0, 0x74, 0, 0x75, 0, 0x76, 0, 0};
            if (WITH[key - 0x47]) c = WITH[key - 0x47] << 8;
        } else if (digits) c = key << 8 | p;
        else if (key != 0x4C) c = key << 8;
        if (key == 0x52 && !digits && !ctrl) flags ^= 0x80;
    } else if (key >= 0x3B && key <= 0x44) {
        c = (key + (alt ? 0x68 - 0x3B : ctrl ? 0x5E - 0x3B : shift ? 0x54 - 0x3B : 0)) << 8;
    } else if (key < 0x3A) {
        const char p = PLAIN[key];
        const bool letter = p >= 'a' && p <= 'z';
        if (alt) {
            if (key >= 2 && key <= 13) c = (key + 0x76) << 8;
            else if (letter) c = key << 8;
            else if (p == ' ') c = 0x3920;
        } else if (ctrl) {
            if (letter) c = key << 8 | (p - 'a' + 1);
            else switch (p) {
                case '[': c = 0x1A1B; break; case '\\': c = 0x2B1C; break; case ']': c = 0x1B1D; break;
                case '6': c = 0x071E; break; case '-': c = 0x0C1F; break; case '2': c = 0x0300; break;
                case '\b': c = 0x0E7F; break; case '\r': c = 0x1C0A; break; case 27: c = 0x011B; break; case ' ': c = 0x3920; break;
                default: if (key == 0x37) c = 0x7200;
            }
        } else {
            const bool upper = letter ? shift != bool(flags & 0x40) : shift;
            const char q = upper ? SHIFTED[key] : p;
            if (q || key == 0x0F) c = key << 8 | uint8_t(q);
        }
    }
    if (c < 0) return;
    const unsigned tail = word(0x41C), next = tail + 2 >= word(0x482) ? word(0x480) : tail + 2;
    if (next == word(0x41A)) return;                 // full
    setWord(0x400 + tail, unsigned(c));
    setWord(0x41C, next);
}

void Lx200::keyService() {
    const unsigned head = word(0x41A), tail = word(0x41C);
    switch (ah()) {
        case 0x00: case 0x10:
            waited = true;
            if (head == tail) { cpu.ip++; cpu.flags |= I8088::IF; return; }      // wait: HLT, then ask again
            cpu.r[I8088::AX] = word(0x400 + head);
            setWord(0x41A, head + 2 >= word(0x482) ? word(0x480) : head + 2);
            return;
        case 0x01: case 0x11:
            if (head != tail) cpu.r[I8088::AX] = word(0x400 + head);
            else asked = true;
            callerFlag(I8088::ZF, head == tail);
            callerFlag(I8088::IF, true);
            return;
        case 0x14: {                                 // HP's own: wait for a key, a change of the shift keys (BL) or CX ticks
            waited = true;
            const uint8_t shifts = bda[0x17];
            if (head != tail) {
                cpu.r[I8088::AX] = word(0x400 + head);
                setWord(0x41A, head + 2 >= word(0x482) ? word(0x480) : head + 2);
                callerFlag(I8088::ZF, false);
            } else if (shifts != cpu.r8(3)) { cpu.r[I8088::AX] = 0; callerFlag(I8088::ZF, false); }
            else {
                if (waitUntil < 0) waitUntil = now + int64_t(cpu.r[I8088::CX]) * 65536 * CLOCK / PIT_CLOCK;
                if (now < waitUntil) { cpu.ip++; cpu.flags |= I8088::IF; return; }
                callerFlag(I8088::ZF, true);
            }
            waitUntil = -1;
            return;
        }
        case 0x02: case 0x12: setAl(bda[0x17]); if (ah() == 0x12) setAh(bda[0x18]); return;
        case 0x05: {
            const unsigned next = tail + 2 >= word(0x482) ? word(0x480) : tail + 2;
            if (next == head) { setAl(1); return; }
            setWord(0x400 + tail, cpu.r[I8088::CX]);
            setWord(0x41C, next);
            setAl(0);
            return;
        }
    }
}

// ------------------------------------------------------------ INT 1Ah: the clock

void Lx200::clockService() {
    const std::time_t clock = std::time(nullptr);
    std::tm t{};
    localtime_r(&clock, &t);
    uint16_t* r = cpu.r;
    bool ok = true;
    switch (ah()) {
        case 0: r[I8088::DX] = word(0x46C); r[I8088::CX] = word(0x46E); setAl(ram[0x470]); ram[0x470] = 0; return;
        case 1: setWord(0x46C, r[I8088::DX]); setWord(0x46E, r[I8088::CX]); ram[0x470] = 0; return;
        case 2: r[I8088::CX] = uint16_t(bcd(t.tm_hour) << 8 | bcd(t.tm_min)); r[I8088::DX] = uint16_t(bcd(std::min(t.tm_sec, 59)) << 8); break;
        case 4: r[I8088::CX] = uint16_t(bcd((t.tm_year + 1900) / 100) << 8 | bcd(t.tm_year % 100)); r[I8088::DX] = uint16_t(bcd(t.tm_mon + 1) << 8 | bcd(t.tm_mday)); break;
        case 3: case 5: break;                       // the time is the device's own
        default: ok = false;
    }
    callerFlag(I8088::CF, !ok);
}
