// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// How a card is laid out. Psiren has a small part of its own at the start, which DOS never sees, and everything else is
// in the part after it: FAT16, or FAT32 if it's bigger than that can be. Also blank disks for DOS.
#pragma once
#include "fat.h"

namespace disks {
struct Shape { int heads = 16, spt = 63; };          // as a PC thinks of it
Shape shape(uint32_t sectors);                       // 1024 cylinders have to be enough
constexpr uint32_t MOST = 1024u * 255 * 63, SIXTEEN = 65500u * 64;       // sectors that DOS can get to, and that FAT16 can have

using Put = bool (*)(uint32_t n, const uint8_t* p);
bool format(Put put, uint32_t start, uint32_t count, Shape s, const char* label);
// Entry n of a table of the parts that a disk's in.
void entry(uint8_t* table, int n, uint32_t start, uint32_t count, Shape s, bool active);
// A new hard disk with one empty part, for a DOS to be put on.
bool blank(Put put, uint32_t sectors);

// The free space at the end of the card, or none if there isn't enough to be worth having.
Fat::Part spare(Fat::Sector io, uint32_t sectors);
// Makes a part of it (biggest: or only that much), moves everything but Psiren itself to there from own, and says so in the table last of all.
bool divide(Fat& own, Fat& files, Fat::Sector io, uint32_t sectors, uint32_t biggest, uint32_t when);
// Finds both, or just the one. True if there are two.
bool find(Fat& own, Fat& files, Fat::Sector io);
}
