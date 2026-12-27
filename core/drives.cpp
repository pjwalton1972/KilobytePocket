// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "drives.h"
#include "extras.h"
#include <algorithm>

namespace drives {

static std::vector<uint8_t> text(const std::string& s) { return {s.begin(), s.end()}; }

std::vector<uint8_t> internal(const std::vector<uint8_t>& freedos, std::string& err) {
    std::vector<pcdisk::File> from, files;
    if (!pcdisk::listFiles(freedos, from, true)) { err = "The FreeDOS disk is damaged"; return {}; }
    for (auto& f : from) if (f.path == "KERNEL.SYS" || f.path == "COMMAND.COM") files.push_back(f);
    files.push_back({"CONFIG.SYS", text("SWITCHES=/F\r\nVERSION=5.0\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\nFILES=30\r\nBUFFERS=20\r\nLASTDRIVE=J\r\n")});
    files.push_back({"TERM.COM", {TERM_COM, TERM_COM + sizeof TERM_COM}});
    files.push_back({"NET.BAT", text(NET_BAT)});
    files.push_back({"MTCP.CFG", text(MTCP_CFG)});
    files.push_back({"AUTOEXEC.BAT", text("@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\;A:\\\r\nECHO Kilobyte Pocket: HP 200LX with FreeDOS\r\nECHO C: is the internal drive. Cards you open are A: (or D: if they're large).\r\nECHO.\r\n")});
    return pcdisk::makeHardDisk(10, files, "INTERNAL", err);
}

std::vector<uint8_t> pocket(const std::vector<uint8_t>& freedos, std::vector<pcdisk::File> files, int sizeMB, std::string& err, int filesMB) {
    std::vector<pcdisk::File> from, start;
    if (!pcdisk::listFiles(freedos, from, true)) { err = "The FreeDOS disk is damaged"; return {}; }
    for (auto& f : from) if (f.path == "KERNEL.SYS" || f.path == "COMMAND.COM") files.push_back(f);
    files.push_back({"CONFIG.SYS", text("SWITCHES=/F\r\nVERSION=5.0\r\nLASTDRIVE=Z\r\nFILES=40\r\nBUFFERS=20\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n")});
    files.push_back({"AUTOEXEC.BAT", text("@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\\r\nECHO DOS on a Psion Series 5mx, from Kilobyte Pocket\r\nECHO Menu and a number: F1 to F10. Menu and Enter: disks. Menu and Esc: home.\r\nECHO.\r\n")});
    std::vector<uint8_t> d = pcdisk::makeHardDisk(sizeMB, files, "POCKET", err);
    if (d.empty() || !filesMB) return d;
    for (auto& f : files) if (f.path == "COMMAND.COM" || f.path == "CONFIG.SYS" || f.path == "AUTOEXEC.BAT") start.push_back(f);
    if (!pcdisk::addPart(d, filesMB, start, "FILES", err)) return {};
    return d;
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

std::vector<uint8_t> compactFlash(const std::vector<pcdisk::File>& files, int spareMB, std::string& err) {
    size_t total = 0;
    for (auto& f : files) total += f.data.size() + 8192;
    size_t mb = 16;                                  // the sizes they were sold in
    while (mb < total * 21 / 20 / 1048576 + size_t(spareMB)) mb *= 2;
    if (mb > 256) { err = "That's too big for a card"; return {}; }
    return pcdisk::makeHardDisk(int(mb), files, "CARD", err, true);
}

}
