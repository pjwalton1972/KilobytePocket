// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sheet's letters: plain, bold, sloping and both, in the four sizes of the magnifying glasses.
#pragma once
#include "outlines.h"
constexpr int STYLED_LINE[4] = {16, 20, 26, 32}, STYLED_SIZE[4] = {14, 17, 22, 28};             // a line's height, and its letters'
inline const Font& styled(int style, int size) { return letters::font(0, style, STYLED_SIZE[size]); }           // 1 bold + 2 sloping
// Where the top of the letters goes, from the top of the line.
inline int styledUp(int size) { return (STYLED_LINE[size] - styled(0, size).line) / 2; }
