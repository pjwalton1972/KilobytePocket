// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Written from the CompactFlash and ATA specifications.
#include "cfcard.h"
#include <algorithm>
#include <cstring>

namespace {
enum { BUSY = 0x80, READY = 0x40, SEEKED = 0x10, WANTS_DATA = 0x08, FAILED = 0x01 };

const uint8_t CIS[] = {
    0x01, 3, 0xD9, 0x01, 0xFF,                       // the card's memory: I/O-like, 250 ns, 2 KB
    0x1C, 4, 0x02, 0xD9, 0x01, 0xFF,                 // the same at 3.3 volts
    0x18, 2, 0xDF, 0x01,                             // CompactFlash
    0x20, 4, 0x4B, 0x42, 0x01, 0x00,                 // maker and model
    0x15, 25, 4, 1, 'K', 'i', 'l', 'o', 'b', 'y', 't', 'e', 0, 'M', 'e', 'm', 'o', 'r', 'y', ' ', 'C', 'a', 'r', 'd', 0, 0, 0xFF,
    0x21, 2, 0x04, 0x01,                             // a fixed disk
    0x22, 2, 0x01, 0x01,                             // with an ATA interface
    0x22, 3, 0x02, 0x04, 0x07,                       // a silicon one, that can sleep
    0x1A, 5, 0x01, 0x03, 0x00, 0x02, 0x0F,           // configuration registers at 0x200, up to configuration 3
    0x1B, 8, 0xC0, 0x40, 0xA1, 0x01, 0x55, 0x08, 0x00, 0x20,                       // 0: memory
    0x1B, 10, 0xC1, 0x41, 0x99, 0x01, 0x55, 0x64, 0xF0, 0xFF, 0xFF, 0x20,          // 1: any 16 ports
    0x1B, 15, 0xC2, 0x41, 0x99, 0x01, 0x55, 0xEA, 0x61, 0xF0, 0x01, 0x07, 0xF6, 0x03, 0x01, 0xEE, 0x20,   // 2: 1F0 and 3F6
    0x1B, 15, 0xC3, 0x41, 0x99, 0x01, 0x55, 0xEA, 0x61, 0x70, 0x01, 0x07, 0x76, 0x03, 0x01, 0xEE, 0x20,   // 3: 170 and 376
    0x14, 0, 0xFF};
}

bool CfCard::insert(std::vector<uint8_t> disk, uint64_t which) {
    if (disk.size() < 1 << 20 || disk.size() % 512 || uint64_t(disk.size()) > uint64_t(8) << 30) return false;
    image = std::move(disk);
    id = which;
    dirty = false;
    reset();
    return true;
}

void CfCard::reset() {
    option = config = copyReg = 0;
    error = 1; feature = 0; count = lba0 = 1; lba1 = lba2 = head = 0; control = 0;
    status = READY | SEEKED;
    irq = writing = false;
    at = left = 0;
    multiple = 0; heads = 16; spt = 63; second = 0;
}

uint8_t CfCard::attribute(uint32_t a) const {
    if (a & 1) return 0;
    if (a < sizeof CIS * 2) return CIS[a / 2];
    switch (a) {
        case 0x200: return option;
        case 0x202: return uint8_t((config & ~2) | (interrupting() ? 2 : 0));
        case 0x204: return 0x0E;                     // ready, good battery, not write protected
        case 0x206: return copyReg;
    }
    return 0xFF;
}

int CfCard::port(Space s, uint32_t a) const {
    if (s == COMMON) return a & 0x400 ? 8 : int(a & 15);
    switch (option & 0x3F) {
        case 0: return -1;
        case 2: a &= 0x3FF; if (a >= 0x1F0 && a <= 0x1F7) return int(a & 7); return a == 0x3F6 ? 14 : a == 0x3F7 ? 15 : -1;
        case 3: a &= 0x3FF; if (a >= 0x170 && a <= 0x177) return int(a & 7); return a == 0x376 ? 14 : a == 0x377 ? 15 : -1;
        default: return int(a & 15);
    }
}

uint32_t CfCard::read(Space s, uint32_t a, int bytes) {
    if (!present()) return ~0u;
    if (s == ATTRIBUTE) {
        uint32_t v = 0;
        for (int i = 0; i < bytes; i++) v |= uint32_t(attribute((a & 0x7FF) + uint32_t(i))) << (i * 8);
        return v;
    }
    const int p = port(s, a);
    if (p < 0) return ~0u;
    if (p == 0 || p == 8 || p == 9) {
        if (bytes < 4) return readData(bytes);
        const uint32_t v = readData(2);
        return v | uint32_t(readData(2)) << 16;
    }
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= uint32_t(readPort((p + i) & 15)) << (i * 8);
    return v;
}

void CfCard::write(Space s, uint32_t a, uint32_t v, int bytes) {
    if (!present()) return;
    if (s == ATTRIBUTE) {
        switch (a & 0x7FF) {
            case 0x200: if (v & 0x80) reset(); else option = uint8_t(v); break;
            case 0x202: config = uint8_t(v); break;
            case 0x206: copyReg = uint8_t(v); break;
        }
        return;
    }
    const int p = port(s, a);
    if (p < 0) return;
    if (p == 0 || p == 8 || p == 9) {
        writeData(uint16_t(v), std::min(bytes, 2));
        if (bytes == 4) writeData(uint16_t(v >> 16), 2);
        return;
    }
    for (int i = 0; i < bytes; i++) writePort((p + i) & 15, uint8_t(v >> (i * 8)));
}

uint8_t CfCard::readPort(int p) {
    switch (p) {
        case 1: case 13: return error;
        case 2: return count;
        case 3: return lba0;
        case 4: return lba1;
        case 5: return lba2;
        case 6: return head | 0xA0;
        case 7: irq = false; return head & 0x10 ? 0 : status;
        case 14: return head & 0x10 ? 0 : status;
        case 15: return uint8_t(0x40 | (~head & 15) << 2 | (head & 0x10 ? 1 : 2));
    }
    return 0xFF;
}

void CfCard::writePort(int p, uint8_t v) {
    switch (p) {
        case 1: case 13: feature = v; break;
        case 2: count = v; break;
        case 3: lba0 = v; break;
        case 4: lba1 = v; break;
        case 5: lba2 = v; break;
        case 6: head = v; break;
        case 7: if (!(head & 0x10) || v == 0x90) command(v); break;
        case 14:
            if ((control & 4) && !(v & 4)) {         // the end of a reset
                const uint8_t o = option, c = config, r = copyReg;
                reset();
                option = o; config = c; copyReg = r;
            }
            control = v;
            break;
    }
}

bool CfCard::where(uint32_t& s) const {
    if (head & 0x40) s = uint32_t(head & 15) << 24 | uint32_t(lba2) << 16 | uint32_t(lba1) << 8 | lba0;
    else {
        if (!lba0 || lba0 > spt || (head & 15) >= heads) return false;
        s = ((uint32_t(lba2) << 8 | lba1) * heads + (head & 15)) * spt + lba0 - 1;
    }
    return s < sectors();
}

void CfCard::moved() {
    if (head & 0x40) { lba0 = uint8_t(sector); lba1 = uint8_t(sector >> 8); lba2 = uint8_t(sector >> 16); head = uint8_t((head & 0xF0) | (sector >> 24 & 15)); }
    else {
        const uint32_t c = sector / (uint32_t(heads) * spt);
        lba0 = uint8_t(sector % spt + 1); lba1 = uint8_t(c); lba2 = uint8_t(c >> 8);
        head = uint8_t((head & 0xF0) | (sector / spt % heads & 15));
    }
}

void CfCard::done(uint8_t err) {
    error = err;
    status = READY | SEEKED | (err ? FAILED : 0);
    left = at = 0;
    irq = true;
}

void CfCard::fetch() {
    if (sector >= sectors()) { done(0x10); return; }
    memcpy(buffer, &image[size_t(sector) * 512], 512);
    at = 0;
    moved();
    status = READY | SEEKED | WANTS_DATA;
}

uint16_t CfCard::readData(int bytes) {
    if (!(status & WANTS_DATA) || writing) return 0xFFFF;
    uint16_t v = buffer[at++];
    if (bytes > 1) v |= uint16_t(buffer[at++ & 511] << 8);
    if (at < 512) return v;
    at = 0;
    count = uint8_t(left ? left - 1 : 0);
    if (left <= 1) { left = 0; status = READY | SEEKED; return v; }
    left--;
    sector++;
    fetch();
    // An interrupt for each sector, or each group of them.
    if (!second || (total - left) % second == 0) irq = true;
    return v;
}

void CfCard::writeData(uint16_t v, int bytes) {
    if (!(status & WANTS_DATA) || !writing) return;
    buffer[at++] = uint8_t(v);
    if (bytes > 1) buffer[at++ & 511] = uint8_t(v >> 8);
    if (at < 512) return;
    at = 0;
    if (sector >= sectors()) { done(0x10); return; }
    memcpy(&image[size_t(sector) * 512], buffer, 512);
    dirty = true;
    moved();
    count = uint8_t(--left);
    if (!left) { done(); return; }
    sector++;
    if (!second || (total - left) % second == 0) irq = true;
}

void CfCard::identify() {
    uint16_t w[256] = {};
    const uint32_t n = sectors(), cylinders = std::min<uint32_t>(n / (16 * 63), 16383);
    auto text = [&](int from, int words, const char* s) {
        for (int i = 0; i < words * 2; i++) { const char c = *s ? *s++ : ' '; w[from + i / 2] |= uint16_t(uint8_t(c) << (i & 1 ? 0 : 8)); }
    };
    w[0] = 0x848A;                                   // CompactFlash
    w[1] = uint16_t(cylinders); w[3] = 16; w[4] = 63 * 512; w[5] = 512; w[6] = 63;
    w[7] = uint16_t(n >> 16); w[8] = uint16_t(n);
    text(10, 10, "KP0001");
    w[20] = 2; w[21] = 2; w[22] = 4;
    text(23, 4, "1.0");
    text(27, 20, "Kilobyte Memory Card");
    w[47] = 0x8010; w[49] = 0x0200; w[51] = 0x0200; w[53] = 3;
    w[54] = uint16_t(n / (uint32_t(heads) * spt)); w[55] = heads; w[56] = spt;
    const uint32_t now = uint32_t(w[54]) * heads * spt;
    w[57] = uint16_t(now); w[58] = uint16_t(now >> 16);
    w[59] = multiple ? 0x100 | multiple : 0;
    w[60] = uint16_t(n); w[61] = uint16_t(n >> 16);
    w[64] = 3; w[67] = w[68] = 120;
    for (int i = 0; i < 256; i++) { buffer[i * 2] = uint8_t(w[i]); buffer[i * 2 + 1] = uint8_t(w[i] >> 8); }
}

void CfCard::command(uint8_t c) {
    irq = false;
    writing = false;
    at = left = 0;
    error = 0;
    status = READY | SEEKED;
    uint32_t s = 0;
    const uint32_t n = count ? count : 256;
    switch (c) {
        case 0x20: case 0x21: case 0xC4:             // read, and in groups
        case 0x30: case 0x31: case 0x38: case 0x3C: case 0xC5: case 0xCD:     // write
        case 0x40: case 0x41: {                      // check
            const bool groups = c == 0xC4 || c == 0xC5 || c == 0xCD;
            if (groups && !multiple) return done(4);
            if (!where(s)) return done(0x10);
            sector = s;
            if (c == 0x40 || c == 0x41) return done(s + n > sectors() ? 0x10 : 0);
            left = total = n;
            second = groups ? multiple : 0;
            if (c == 0x20 || c == 0x21 || c == 0xC4) { fetch(); irq = true; }
            else { writing = true; moved(); status = READY | SEEKED | WANTS_DATA; }
            return;
        }
        case 0xEC: identify(); left = 1; second = 0; status = READY | SEEKED | WANTS_DATA; irq = true; return;
        case 0xEF: return done(feature == 0x01 || feature == 0x81 || feature == 0x03 || feature == 0x02 || feature == 0x82 || feature == 0x66 || feature == 0xCC ||
                               feature == 0x55 || feature == 0xAA || feature == 0x69 || feature == 0x96 || feature == 0x97 || feature == 0x9A || feature == 0xBB ? 0 : 4);
        case 0xC6: if (count > 16 || (count & (count - 1))) return done(4); multiple = count; return done();
        case 0x90: done(); error = 1; status = READY | SEEKED; head = 0; return;
        case 0x91: if (!count) return done(4); spt = count; heads = uint8_t((head & 15) + 1); return done();
        case 0x03: done(); error = 0; return;        // nothing to report
        case 0xE5: case 0x98: count = 0xFF; return done();
        case 0xC0: case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE6: case 0xE7: case 0xEA:
        case 0x94: case 0x95: case 0x96: case 0x97: case 0x99: return done();
        default: if ((c & 0xF0) == 0x10 || (c & 0xF0) == 0x70) return done(); return done(4);
    }
}
