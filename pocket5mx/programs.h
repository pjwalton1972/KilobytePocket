// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// My programs: shortcuts to programs for DOS, BASIC and Pascal, discs for the BBC Micro and adventures, wherever they are on the card.
#pragma once
#include "fat.h"

struct Shortcut {
    std::string name, path;                          // path: "GAMES/TETRIS.EXE"
    enum Kind { DOS, BASIC, PASCAL, MICRO, STORY } kind = DOS;
};
std::vector<Shortcut> shortcuts(Fat& own);
// Which one to run, or where else to go: 0 for home.
bool chooseProgram(Fat& own, Fat& files, Shortcut& s, int& go);
