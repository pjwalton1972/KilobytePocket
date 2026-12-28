// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "bring.h"
#include "disks.h"
#include <algorithm>
#include <cstdio>
#include <iterator>

namespace {
FILE* f;
// Level 9's that were only words, before there were pictures for them. It's their size that says so. The last of them was a mended one, and the pictures after it had gaps.
const struct { const char* name; uint32_t size; } OLD[] = {
    {"INGRID1.DAT", 48893}, {"INGRID2.DAT", 48474}, {"INGRID3.DAT", 48974}, {"LANCELT1.DAT", 46284}, {"LANCELT2.DAT", 46892}, {"LANCELT3.DAT", 46853}, {"SCAPEGH1.DAT", 46614}, {"SCAPEGH2.DAT", 38851},
    {"SCAPEGH3.DAT", 46609}, {"TIMEMAG1.DAT", 45974}, {"TIMEMAG2.DAT", 42203}, {"TIMEMAG3.DAT", 47288}, {"GNOME1.DAT", 44356}, {"GNOME2.DAT", 42808}, {"GNOME3.DAT", 43459}, {"GNOME3.DAT", 43588},
    {"GNOME.PIC", 118817}, {"KNIGHT.PIC", 109911}, {"TIMEMAG.PIC", 215044}};
bool sector(uint32_t n, uint8_t* p, bool write) { return !fseeko(f, off_t(n) * 512, SEEK_SET) && (write ? fwrite(p, 1, 512, f) : fread(p, 1, 512, f)) == 512; }
}

bool bringFolder(const std::string& card, const std::string& folder, const std::vector<std::pair<std::string, std::string>>& files) {
    f = fopen(card.c_str(), "r+b");
    if (!f) return false;
    Fat own, part;
    disks::find(own, part, sector);
    std::vector<Fat::Entry> l;
    bool good = part.ready() && part.list("", l);
    if (good) {
        constexpr uint32_t WHEN = uint32_t(2026 - 1980) << 25 | 12 << 21 | 28 << 16;
        if (std::none_of(l.begin(), l.end(), [&](const Fat::Entry& e) { return e.folder && e.name == folder; })) good = part.makeFolder(folder, WHEN);
        l.clear();
        good = good && part.list(folder, l);
        for (auto& x : files) good = good && (std::any_of(l.begin(), l.end(), [&](const Fat::Entry& e) { return e.name == x.first && std::none_of(std::begin(OLD), std::end(OLD), [&](auto& o) { return e.name == o.name && e.size == o.size; }); }) || part.write(folder, x.first, x.second, WHEN));
    }
    return fclose(f) == 0 && good;
}
