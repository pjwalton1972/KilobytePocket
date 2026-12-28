// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "bring.h"
#include "disks.h"
#include <algorithm>
#include <cstdio>

namespace {
FILE* f;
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
        for (auto& x : files) good = good && (std::any_of(l.begin(), l.end(), [&](const Fat::Entry& e) { return e.name == x.first; }) || part.write(folder, x.first, x.second, WHEN));
    }
    return fclose(f) == 0 && good;
}
