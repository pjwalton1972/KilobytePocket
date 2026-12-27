// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes the 200LX's drives: the internal one, with FreeDOS on it, and cards from files.
#pragma once
#include "pcdisk.h"

namespace drives {
// The internal drive as new. freedos: the FreeDOS floppy (assets/freedos.img).
// For the bare 5mx (pocket5mx): a CompactFlash card that DOS starts from, with these on it as well. filesMB: and a second part for files, as pocket5mx/disks.cpp makes.
std::vector<uint8_t> pocket(const std::vector<uint8_t>& freedos, std::vector<pcdisk::File> more, int sizeMB, std::string& err, int filesMB = 0);
std::vector<uint8_t> internal(const std::vector<uint8_t>& freedos, std::string& err);
// The smallest usual card the files fit: a floppy's 1.44 MB, or a disk of 10 MB or more.
std::vector<uint8_t> card(const std::vector<pcdisk::File>& files, std::string& err);
// A CompactFlash card for Windows CE, with long names and at least spareMB to spare.
std::vector<uint8_t> compactFlash(const std::vector<pcdisk::File>& files, int spareMB, std::string& err);
}
