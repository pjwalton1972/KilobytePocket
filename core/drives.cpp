// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "drives.h"
#include <algorithm>

namespace drives {

static std::vector<uint8_t> text(const std::string& s) { return {s.begin(), s.end()}; }

std::vector<uint8_t> internal(const std::vector<uint8_t>& freedos, std::string& err) {
    std::vector<pcdisk::File> from, files;
    if (!pcdisk::listFiles(freedos, from, true)) { err = "The FreeDOS disk is damaged"; return {}; }
    for (auto& f : from) if (f.path == "KERNEL.SYS" || f.path == "COMMAND.COM") files.push_back(f);
    files.push_back({"CONFIG.SYS", text("SWITCHES=/F\r\nVERSION=5.0\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\nFILES=30\r\nBUFFERS=20\r\nLASTDRIVE=J\r\n")});
    files.push_back({"AUTOEXEC.BAT", text("@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\;A:\\\r\nECHO Kilobyte Pocket: HP 200LX with FreeDOS\r\nECHO C: is the internal drive. Cards you open are A: (or D: if they're large).\r\nECHO.\r\n")});
    return pcdisk::makeHardDisk(10, files, "INTERNAL", err);
}

std::vector<uint8_t> card(const std::vector<pcdisk::File>& files, std::string& err) {
    std::vector<uint8_t> d = pcdisk::makeFloppy(1474560, files, "CARD", err);
    if (!d.empty()) return d;
    size_t total = 0;
    for (auto& f : files) total += f.data.size() + 8192;
    const size_t mb = std::max<size_t>(10, total * 5 / 4 / 1048576 + 4);
    if (mb > 500) { err = "That's too big for a card"; return {}; }
    err.clear();
    return pcdisk::makeHardDisk(int(mb), files, "CARD", err);
}

}
