// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes the card for a Series 5mx: makecard FREEDOS.img POCKET.EXE POCKET.LDD MEGABYTES[+MEGABYTES] CARD.img [FILES... or FOLDER=FILE...]
#include "../core/drives.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

using Bytes = std::vector<uint8_t>;
static Bytes slurp(const std::string& f) { std::ifstream i(f, std::ios::binary); return Bytes(std::istreambuf_iterator<char>(i), {}); }

int main(int argc, char** argv) {
    if (argc < 6) { puts("makecard FREEDOS.img POCKET.EXE POCKET.LDD MEGABYTES CARD.img [FILES...]"); return 1; }
    std::vector<pcdisk::File> files = {{"POCKET.EXE", slurp(argv[2])}, {"POCKET.LDD", slurp(argv[3])}};
    for (int i = 6; i < argc; i++) { std::string n = argv[i], in; if (const size_t e = n.find('='); e != n.npos) { in = n.substr(0, e) + "/"; n.erase(0, e + 1); } files.push_back({in + n.substr(n.find_last_of('/') + 1), slurp(n)}); }
    for (auto& f : files) if (f.data.empty()) { printf("%s is missing\n", f.path.c_str()); return 1; }
    std::string err;
    const char* plus = strchr(argv[4], '+');
    const Bytes d = drives::pocket(slurp(argv[1]), files, atoi(argv[4]), err, plus ? atoi(plus + 1) : 0);
    if (d.empty()) { puts(err.c_str()); return 1; }
    std::ofstream(argv[5], std::ios::binary).write(reinterpret_cast<const char*>(d.data()), long(d.size()));
}
