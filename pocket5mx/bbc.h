// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// BBC BASIC: Acorn's own BASIC V, in basic/acorn, and what it needs of RISC OS.
#pragma once
class Fat;
int bbc(Fat& card, const char* run = nullptr);       // run: a program to run straight away.                                 // returns where to go next
