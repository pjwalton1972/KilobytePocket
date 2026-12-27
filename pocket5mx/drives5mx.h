// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What DOS on the 5mx has for its drives. As it comes that's FreeDOS, with the card's files as C:. Or any DOS, on a disk of its own
// that's really a file in the card's DISKS folder, and then the card is D:. Floppies are files there too.
#pragma once
#include "disks.h"

struct Drives {
    std::string hard, floppy;                        // names in DISKS: none for FreeDOS, and for nothing in A:
    bool fromFloppy = false;
    void load(Fat& own);
    bool keep(Fat& own) const;
};

constexpr const char* DISKS = "DISKS";
bool floppySize(uint32_t bytes);

enum class After { NOTHING, FLOPPY, RESTART, LEAVE };   // what's to be done after the menu
After drivesMenu(Fat& files, Drives& d);
