// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A card for Psiren, as the app makes it: bring FREEDOS.img CARD.img FILES..., which go in STORIES. Twice, as the second changes nothing.
#include "../core/drives.h"
#include "../psiren/bring.h"
#include <cstdio>
#include <fstream>
#include <iterator>

static std::string slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

int main(int argc, char** argv) {
    if (argc < 4) { puts("bring FREEDOS.img CARD.img FILES..."); return 2; }
    const std::string dos = slurp(argv[1]);
    std::string err;
    const std::vector<uint8_t> d = drives::psiren({dos.begin(), dos.end()}, {{"PSIREN.EXE", {1}}}, 10, err, 54);
    if (d.empty()) { puts(err.c_str()); return 1; }
    { std::ofstream f(argv[2], std::ios::binary); f.write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size())); }
    std::vector<std::pair<std::string, std::string>> l;
    for (int i = 3; i < argc; i++) { const std::string p = argv[i]; l.emplace_back(p.substr(p.rfind('/') + 1), slurp(p)); }
    if (!bringFolder(argv[2], "STORIES", l)) { puts("They didn't go on"); return 1; }
    const std::string once = slurp(argv[2]);
    if (!bringFolder(argv[2], "STORIES", l) || slurp(argv[2]) != once) { puts("The second time wasn't the same"); return 1; }
    puts("right");
}
