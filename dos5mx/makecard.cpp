// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes the card for a Series 5mx: makecard FREEDOS.img DOS5MX.EXE DOS5MX.LDD MEGABYTES CARD.img [FILES...]
#include "../core/pcdisk.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using Bytes = std::vector<uint8_t>;
static Bytes slurp(const std::string& f) { std::ifstream i(f, std::ios::binary); return Bytes(std::istreambuf_iterator<char>(i), {}); }
static Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }

int main(int argc, char** argv) {
    if (argc < 6) { puts("makecard FREEDOS.img DOS5MX.EXE DOS5MX.LDD MEGABYTES CARD.img [FILES...]"); return 1; }
    std::vector<pcdisk::File> on, files;
    if (!pcdisk::listFiles(slurp(argv[1]), on, true)) { puts("can't read FreeDOS"); return 1; }
    files.push_back({"DOS5MX.EXE", slurp(argv[2])});
    files.push_back({"DOS5MX.LDD", slurp(argv[3])});
    for (auto& f : on) if (f.path == "KERNEL.SYS" || f.path == "COMMAND.COM") files.push_back(f);
    files.push_back({"CONFIG.SYS", text("SWITCHES=/F\r\nVERSION=5.0\r\nLASTDRIVE=Z\r\nFILES=40\r\nBUFFERS=20\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n")});
    files.push_back({"AUTOEXEC.BAT", text("@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\\r\nECHO DOS on a Psion Series 5mx, from Kilobyte Pocket\r\nECHO Menu and a number: F1 to F10. Fn and Esc: off. The reset button: back to EPOC.\r\nECHO.\r\n")});
    for (int i = 6; i < argc; i++) { std::string n = argv[i]; files.push_back({n.substr(n.find_last_of('/') + 1), slurp(n)}); }
    for (auto& f : files) if (f.data.empty()) { printf("%s is missing\n", f.path.c_str()); return 1; }
    std::string err;
    const Bytes d = pcdisk::makeHardDisk(atoi(argv[4]), files, "DOS5MX", err);
    if (d.empty()) { puts(err.c_str()); return 1; }
    std::ofstream(argv[5], std::ios::binary).write(reinterpret_cast<const char*>(d.data()), long(d.size()));
}
