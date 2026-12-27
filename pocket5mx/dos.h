// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
class Fat;
// Starts the PC; returns when Menu and Esc are pressed, and then the card's to be looked at again. own: Pocket's part of the card, or
// the same as files if there's only one. run: a program to start, like "GAMES/TETRIS.EXE", always in FreeDOS.
void dos(Fat& own, Fat& files, const char* run = nullptr);
