// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tries the bare 5mx's files on an image of a card, against a list of what should be there: fat CARD.img OUT.img
#include "../pocket5mx/fat.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

static std::vector<uint8_t> disk;
static int left = -1;                                // sectors that can still be written before the power goes
static bool sector(uint32_t n, uint8_t* p, bool write) {
    if ((uint64_t(n) + 1) * 512 > disk.size()) return false;
    if (write) { if (left == 0) return false; if (left > 0) left--; memcpy(&disk[n * 512], p, 512); } else memcpy(p, &disk[n * 512], 512);
    return true;
}
static uint32_t seed = 7;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::string some(uint32_t n) { std::string s(n, 0); for (char& c : s) c = char(rnd()); return s; }

int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    disk.assign(std::istreambuf_iterator<char>(f), {});
    Fat fat;
    if (!fat.mount(sector)) { puts("can't read it"); return 1; }
    const uint32_t before = fat.freeKB();
    fat.makeFolder("NOTES", 0x5D990000);
    std::map<std::string, std::string> want;
    for (int i = 0; i < 6000; i++) {
        const int which = int(rnd() % 150);
        // Some have long names, which other computers have to be able to read as well.
        const std::string n = which % 3 ? "N" + std::to_string(which) + ".TXT" : "Letter to Zo\u00eb, number " + std::to_string(which) + (which % 2 ? ".docx" : " \U0001F600.odt");
        if (!(rnd() % 6) && !want.empty()) {         // another name, that something else may have
            auto a = want.begin(); std::advance(a, rnd() % want.size());
            const std::string from = a->first, d = a->second;
            if (!fat.move("NOTES", from, "NOTES", n)) { printf("couldn't call %s %s\n", from.c_str(), n.c_str()); return 1; }
            want.erase(from); want[n] = d;
            std::string s; if (!fat.read("NOTES", n, s) || s != d) { printf("%s isn't what %s was\n", n.c_str(), from.c_str()); return 1; }
        } else if (rnd() % 4) {
            const std::string d = some(rnd() % 8 ? rnd() % 3000 : rnd() % 60000);
            const bool cut = !(rnd() % 20);
            if (cut) left = int(rnd() % 12);
            const bool ok = fat.write("NOTES", n, d, 0x5D990000 + uint32_t(i));
            left = -1;
            if (cut && !ok) {                        // the power went: it has to be the old one or the new
                fat.mount(sector);
                std::string now; const bool there = fat.read("NOTES", n, now);
                if (there && now == d) want[n] = d;
                else if (there != (want.count(n) > 0) || (there && now != want[n])) { printf("%s was lost with the power\n", n.c_str()); return 1; }
                continue;
            }
            if (!ok) { printf("couldn't write %s (%d)\n", n.c_str(), i); return 1; }
            want[n] = d;
        } else if (fat.remove("NOTES", n) != (want.erase(n) > 0)) { printf("couldn't remove %s\n", n.c_str()); return 1; }
        if (i % 500 == 0) {
            std::vector<Fat::Entry> l; fat.list("NOTES", l);
            if (l.size() != want.size()) { printf("%zu files, not %zu\n", l.size(), want.size()); return 1; }
            for (auto& x : l) if (!want.count(x.name)) { printf("what's %s?\n", x.name.c_str()); return 1; }
            for (auto& [k, v] : want) { std::string d; if (!fat.read("NOTES", k, d) || d != v) { printf("%s is wrong\n", k.c_str()); return 1; } }
        }
    }
    std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<char*>(disk.data()), long(disk.size()));
    printf("%zu files are right; %u KB free of %u\n", want.size(), fat.freeKB(), before);
}
