// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "story.h"

namespace story {
std::unique_ptr<Teller> open(std::string file, Stage& s, std::string& why) {
    why.clear();
    // One with its pictures and sounds has the story itself somewhere inside.
    auto four = [&](size_t a) { return uint32_t(uint8_t(file[a])) << 24 | uint32_t(uint8_t(file[a + 1])) << 16 | uint32_t(uint8_t(file[a + 2])) << 8 | uint8_t(file[a + 3]); };
    if (file.size() > 20 && !file.compare(0, 4, "FORM") && !file.compare(8, 4, "IFRS")) {
        bool found = false;
        for (size_t i = 12; i + 8 <= file.size();) {
            const uint32_t n = four(i + 4);
            if (n > file.size() - i - 8) break;
            if (!file.compare(i, 4, "ZCOD")) { file.erase(i + 8 + n); file.erase(0, i + 8); found = true; break; }
            i += 8 + n + (n & 1);
        }
        if (!found) { why = "There's nothing in it that can be played yet."; return nullptr; }
    }
    if (!file.compare(0, 4, "MaSc")) { auto t = openMagnetic(std::move(file), s); if (!t) why = "It's damaged."; return t; }
    if (auto t = openScott(file, s, why); t || !why.empty()) return t;
    if (auto t = openLevel9(file, s, false)) return t;
    std::string first;
    if (auto t = openZ(file, s, first)) return t;
    if (auto t = openLevel9(std::move(file), s, true)) return t;
    why = first;
    return nullptr;
}
}
