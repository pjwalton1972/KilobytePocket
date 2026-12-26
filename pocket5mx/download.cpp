// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "download.h"
#include "fat.h"
#include "files.h"
#include "link.h"
#include "ui.h"
#include "zip.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
bool fine(const std::string& s, bool folder) {       // it's a name for DOS, and nothing else
    const size_t dot = s.find('.'), a = std::min(dot, s.size());
    if (!a || a > 8 || (dot != std::string::npos && (folder || s.size() - dot > 4 || s.size() - dot < 2))) return false;
    for (size_t i = 0; i < s.size(); i++) if (i != dot && !strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-~", s[i])) return false;
    return true;
}
// The name with a number in it, if there's one like it already.
std::string unused(const std::string& name, const std::vector<Fat::Entry>& there) {
    const size_t dot = std::min(name.find('.'), name.size());
    std::string s = name;
    for (int n = 1; std::any_of(there.begin(), there.end(), [&](const Fat::Entry& f) { return f.name == s; }); n++) {
        const std::string k = "~" + std::to_string(n);
        s = name.substr(0, std::min(dot, 8 - k.size())) + k + name.substr(dot);
    }
    return s;
}
}

bool Download::begin(const std::string& m, bool (*makeRoom)(void*), void* of) {
    auto word = [&](size_t i, size_t n) { uint32_t v = 0; while (n--) v = v << 8 | uint8_t(m[i + n]); return v; };
    const size_t a = m.size() > 14 ? m.find('\0', 12) : std::string::npos, b = a == std::string::npos ? a : m.find('\0', a + 1);
    if (b == std::string::npos) return failed("That file came damaged");
    const std::string plain = m.substr(12, a - 12), into = m.substr(a + 1, b - a - 1), was = on ? folder : "";
    std::string full;                                // its own name, if the server says
    if (const size_t e = m.find('\0', b + 1); e != std::string::npos) full = m.substr(b + 1, e - b - 1);
    data = std::string(); got = 0;
    size = word(0, 4); check = word(4, 4); number = int(word(8, 2)); count = int(word(10, 2));
    if (!fine(plain, false) || (!into.empty() && !fine(into, true)) || size > Fat::BIGGEST) return failed("That file can't go on the card");
    if (card.freeKB() < size / 1024 + 64) return failed("There isn't room on the card for " + plain);
    for (;;) {                                       // and room in memory
        if (void* p = malloc(size + 100000)) { free(p); break; }
        if (!makeRoom || !makeRoom(of)) return failed("There isn't enough memory for " + plain);
    }
    const ui::Now t = ui::now();
    std::vector<Fat::Entry> there;
    if (into.empty()) { folder = "DOWNLOAD"; card.makeFolder(folder, t.dos); }                      // if there isn't one
    else if (number) folder = was;
    else { card.list("", there); folder = unused(into, there); there.clear(); if (!card.makeFolder(folder, t.dos)) return failed("The folder couldn't be made on the card"); }
    if (!card.list(folder, there)) return failed("The card can't be written to");
    name = unused(plain, there);
    if (const size_t dot = full.rfind('.'); dot != std::string::npos && dot && full.size() - dot < 7) { there.clear(); name = freshName(card, folder, full.substr(0, dot), full.substr(dot)); }
    data.reserve(size);
    on = true;
    return size ? true : finish();
}

std::string Download::progress() const { return (count > 1 ? std::to_string(number + 1) + " of " + std::to_string(count) + ": " : "") + name + "    " + std::to_string((got + 1023) / 1024) + " of " + std::to_string((size + 1023) / 1024) + " KB"; }

bool Download::more(const std::string& m) {
    std::string s;
    if (!on) return true;
    if (!unpack(m, 0, 16384, s) || s.size() > size - data.size()) return failed(name + " came damaged");
    data += s;
    got = uint32_t(data.size());
    return data.size() < size || finish();
}
bool Download::finish() {
    if (crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size()) != check) return failed(name + " came damaged");
    if (!card.write(folder, name, data, ui::now().dos)) return failed(name + " couldn't be saved: is the card full, or locked?");
    data = std::string();
    return true;
}
