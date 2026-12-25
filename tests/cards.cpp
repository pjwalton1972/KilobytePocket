// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes a CompactFlash card, reads it through its ports as a computer would, and checks what's on it.
#include "../core/cfcard.h"
#include "../core/drives.h"
#include <algorithm>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    std::vector<pcdisk::File> files, back;
    for (int i = 0; i < 60; i++) files.push_back({"A long folder name/File number " + std::to_string(i) + " \xC2\xA3.txt", std::vector<uint8_t>(size_t(i * 700), uint8_t(i))});
    files.push_back({"SHORT.TXT", {1, 2, 3}});
    std::string err;
    auto disk = drives::compactFlash(files, 8, err);
    CHECK(!disk.empty());
    CfCard c;
    CHECK(c.insert(disk, 1));
    CHECK((c.read(CfCard::ATTRIBUTE, 0, 1) & 0xFF) == 1);
    c.write(CfCard::ATTRIBUTE, 0x200, 0x41, 1);      // sixteen ports
    c.write(CfCard::IO, 7, 0xEC, 1);
    CHECK(c.interrupting());
    uint16_t id[256];
    for (auto& w : id) w = uint16_t(c.read(CfCard::IO, 0, 2));
    CHECK(id[0] == 0x848A);
    const uint32_t n = id[60] | uint32_t(id[61]) << 16;
    CHECK(n == disk.size() / 512);
    // All of it, a few sectors at a time, by cylinder, head and sector as well as by number.
    std::vector<uint8_t> got;
    for (uint32_t s = 0; s < n; s += 63) {
        c.write(CfCard::IO, 2, 63, 1);
        if (s / 63 & 1) { c.write(CfCard::IO, 3, s & 255, 1); c.write(CfCard::IO, 4, s >> 8 & 255, 1); c.write(CfCard::IO, 5, s >> 16 & 255, 1); c.write(CfCard::IO, 6, 0xE0, 1); }
        else { const uint32_t cy = s / 1008; c.write(CfCard::IO, 3, 1, 1); c.write(CfCard::IO, 4, cy & 255, 1); c.write(CfCard::IO, 5, cy >> 8, 1); c.write(CfCard::IO, 6, 0xA0 | (s / 63 % 16), 1); }
        c.write(CfCard::IO, 7, 0x20, 1);
        while (c.read(CfCard::IO, 7, 1) & 8) { const uint32_t v = c.read(CfCard::IO, 0, 2); got.push_back(uint8_t(v)); got.push_back(uint8_t(v >> 8)); }
        CHECK(!(c.read(CfCard::IO, 7, 1) & 1));
    }
    CHECK(got == disk);
    // Past the end is an error; a write lands where it should.
    c.write(CfCard::IO, 2, 1, 1); c.write(CfCard::IO, 3, 0xFF, 1); c.write(CfCard::IO, 4, 0xFF, 1); c.write(CfCard::IO, 5, 0xFF, 1); c.write(CfCard::IO, 6, 0xEF, 1);
    c.write(CfCard::IO, 7, 0x20, 1);
    CHECK(c.read(CfCard::IO, 7, 1) & 1);
    c.write(CfCard::IO, 3, 5, 1); c.write(CfCard::IO, 4, 0, 1); c.write(CfCard::IO, 5, 0, 1); c.write(CfCard::IO, 6, 0xE0, 1);
    c.write(CfCard::IO, 7, 0x30, 1);
    for (int i = 0; i < 256; i++) c.write(CfCard::IO, 0, 0x55AA, 2);
    CHECK(c.dirty && c.image[5 * 512] == 0xAA && c.image[6 * 512 - 1] == 0x55 && c.image[6 * 512] == disk[6 * 512]);
    CHECK(pcdisk::listFiles(c.image, back, true, true));
    CHECK(back.size() == files.size());
    for (auto& f : files) CHECK(std::any_of(back.begin(), back.end(), [&](auto& b) { return b.path == f.path && b.data == f.data; }));
    puts("OK");
}
