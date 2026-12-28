// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Puts a folder on copies of some cards: bring CARD.img...
#include "../pocket5mx/bring.h"
#include "../pocket5mx/disks.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstring>

static std::string disk;
static bool sector(uint32_t n, uint8_t* p, bool) { if ((size_t(n) + 1) * 512 > disk.size()) return false; memcpy(p, &disk[size_t(n) * 512], 512); return true; }

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        std::filesystem::copy_file(argv[i], "bring.img", std::filesystem::copy_options::overwrite_existing);
        const std::string big(200000, 'z');
        // The second time there's only one that's new, and what's there already is left alone.
        if (!bringFolder("bring.img", "STORIES", {{"ONE.Z3", big}, {"TWO.TXT", "two"}, {"GNOME1.DAT", std::string(44356, 'w')}}) || !bringFolder("bring.img", "STORIES", {{"TWO.TXT", "another"}, {"THREE.TXT", "three"}, {"GNOME1.DAT", "newer"}})) { puts("it couldn't"); return 1; }
        std::ifstream f("bring.img", std::ios::binary);
        disk.assign(std::istreambuf_iterator<char>(f), {});
        Fat own, files;
        disks::find(own, files, sector);
        std::string a, b;
        if (!files.read("STORIES", "ONE.Z3", a) || a != big || !files.read("STORIES", "TWO.TXT", b) || b != "two" || !files.read("STORIES", "THREE.TXT", b) || b != "three" || !files.read("STORIES", "GNOME1.DAT", b) || b != "newer") { puts("it isn't there"); return 1; }
    }
    if (bringFolder("nothing.img", "A", {})) { puts("there's no such card"); return 1; }
    puts("right");
}
