// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "linked.h"
#include "fat.h"
#include "ui.h"
#include <cstdlib>

namespace {
constexpr const char* KEPT = "POCKET.LNK";
std::string hex(const std::string& s) { std::string o; for (char c : s) { o += "0123456789ABCDEF"[uint8_t(c) >> 4]; o += "0123456789ABCDEF"[c & 15]; } return o; }
std::string unhex(const std::string& s) { std::string o; for (size_t i = 0; i + 1 < s.size(); i += 2) o += char(strtoul(s.substr(i, 2).c_str(), nullptr, 16)); return o; }
}

Fat* Linked::own = nullptr;

void Linked::load() {
    std::string s, l[5];
    *this = {};
    if (!own || !own->read("", KEPT, s, 2000)) return;
    int n = 0;
    for (char c : s) if (c == '\n') n++; else if (n < 5) l[n] += c;
    if (n < 5) return;
    wifi = l[0] == "wifi"; address = l[1]; pass = {unhex(l[2]), unhex(l[3])}; computer = l[4];
    if (pass.id.size() != 8 || pass.key.size() != 32) pass = {};
}
void Linked::keep() const {
    if (own) own->write("", KEPT, std::string(wifi ? "wifi" : "cable") + "\n" + address + "\n" + hex(pass.id) + "\n" + hex(pass.key) + "\n" + computer + "\n", ui::now().dos);
}
