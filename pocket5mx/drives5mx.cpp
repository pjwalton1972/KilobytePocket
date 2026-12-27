// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "drives5mx.h"
#include "forms.h"
#include "hardware.h"
#include <algorithm>
using namespace ui;

namespace {
Fat::Whole making;
bool put(uint32_t n, const uint8_t* p) { const uint32_t at = making.at(n); poll(); return at && hw::cardSector(at, const_cast<uint8_t*>(p), true); }

std::vector<std::string> images(Fat& files, bool floppies) {
    std::vector<Fat::Entry> l;
    std::vector<std::string> o;
    files.list(DISKS, l);
    for (const Fat::Entry& f : l) {
        std::string end = f.name.size() > 4 ? f.name.substr(f.name.size() - 4) : "";
        for (char& c : end) c = c >= 'a' && c <= 'z' ? char(c - 32) : c;
        bool image = false;
        for (const char* e : {".IMG", ".IMA", ".VFD", ".FLP", ".DSK", ".HDD"}) image |= end == e;
        if (!image || f.folder) continue;
        if (floppies ? floppySize(f.size) : f.size > 2949120) o.push_back(f.name);
    }
    std::sort(o.begin(), o.end());
    return o;
}
constexpr int MB[] = {30, 100, 250, 500};

bool fresh(Fat& files, Drives& d) {
    std::string name = "MYDOS";
    if (!askWords("A new hard disk", "Its name", name) || name.empty()) return false;
    std::vector<FormRow> rows = {{"How big", 0, 0, 0, 1, nullptr, {"30 MB, for any DOS", "100 MB, DOS 4 or later", "250 MB, DOS 4 or later", "500 MB, DOS 4 or later"}}};
    if (!form("A new hard disk", rows)) return false;
    const uint32_t mb = uint32_t(MB[rows[0].value]);
    name += ".IMG";
    Fat::Whole w;
    if (files.open(DISKS, name, w)) { ask("There's one called that", "Choose another name for it.", "OK"); return false; }
    if (files.freeKB() < (mb + 1) * 1024) { ask("There isn't room", "The card needs " + std::to_string(mb) + " MB free for that.", "OK"); return false; }
    fill(0, 0, W, H, 0);
    ui::text((W - width("Making the disk\u2026", BOLD)) / 2, 106, "Making the disk\u2026", BOLD);
    files.makeFolder(DISKS, now().dos);
    if (!files.create(DISKS, name, mb << 20, now().dos, making) || !disks::blank(put, mb << 11)) { files.remove(DISKS, name); ask("That didn't work", "The disk couldn't be made. The card may be full, or it needs another name.", "OK"); return true; }
    d.hard = name;
    d.fromFloppy = !d.floppy.empty();
    ask("The disk's ready", d.floppy.empty() ? "Now put your DOS's first floppy in A:, from the same menu, and start from it." : "It'll start from the floppy in A:, so that you can put your DOS on it.", "OK");
    return true;
}
}

bool floppySize(uint32_t n) { for (uint32_t s : {160, 180, 320, 360, 720, 1200, 1440, 2880}) if (n == s * 1024) return true; return false; }

void Drives::load(Fat& own) {
    std::string s, *to[2] = {&hard, &floppy};
    hard.clear(); floppy.clear(); fromFloppy = false;
    if (!own.read("", "POCKET.DOS", s, 1024)) return;
    int n = 0;
    for (char c : s) if (c == '\n') n++; else if (n < 2) *to[n] += c; else if (n == 2) fromFloppy = c == 'A';
}
bool Drives::keep(Fat& own) const { return own.write("", "POCKET.DOS", hard + "\n" + floppy + "\n" + (fromFloppy ? "A" : "C") + "\n", now().dos); }

After drivesMenu(Fat& files, Drives& d) {
    enum { SWAP = 1, WHICH, NEW, AGAIN, HOME };
    static const Item I[] = {{"Change the floppy\u2026", SWAP}, {"Which DOS\u2026", WHICH}, {"New hard disk\u2026", NEW}, {"Start DOS again", AGAIN}, {"Back to Pocket", HOME}};
    const int k = menu(I, 5).key;
    const char* const how = "Put disk images (.img) in the DISKS folder on the card, with a computer or with Web.";
    switch (k) {
        case SWAP: {
            std::vector<std::string> f = images(files, true);
            if (f.empty()) { ask("There are no floppies", how, "OK"); return After::NOTHING; }
            f.insert(f.begin(), "Nothing");
            const int n = pick("In drive A:", f, int(std::max<long>(0, std::find(f.begin(), f.end(), d.floppy) - f.begin()) % long(f.size())));
            if (n < 0) return After::NOTHING;
            d.floppy = n ? f[size_t(n)] : "";
            return After::FLOPPY;
        }
        case WHICH: {
            std::vector<std::string> h = images(files, false), f = images(files, true);
            h.insert(h.begin(), "FreeDOS, and the card");
            f.insert(f.begin(), "Nothing");
            auto which = [](const std::vector<std::string>& v, const std::string& s) { const auto i = std::find(v.begin(), v.end(), s); return i == v.end() ? 0 : int(i - v.begin()); };
            std::vector<FormRow> rows = {{"Drive C:", which(h, d.hard), 0, 0, 1, nullptr, h}, {"In drive A:", which(f, d.floppy), 0, 0, 1, nullptr, f}, {"Start from", d.fromFloppy, 0, 0, 1, nullptr, {"C:", "The floppy in A:"}}};
            if (!form("Which DOS", rows)) return After::NOTHING;
            d.hard = rows[0].value ? h[size_t(rows[0].value)] : "";
            d.floppy = rows[1].value ? f[size_t(rows[1].value)] : "";
            d.fromFloppy = rows[2].value && !d.floppy.empty();
            return After::RESTART;
        }
        case NEW: return fresh(files, d) ? After::RESTART : After::NOTHING;
        case AGAIN: return After::RESTART;
        case HOME: case GO_HOME: return After::LEAVE;
        default: return After::NOTHING;
    }
}
