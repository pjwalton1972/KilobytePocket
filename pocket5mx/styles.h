// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The letters of Words and Sheet: plain, bold, sloping and both, in the four sizes of the magnifying glasses.
#pragma once
#include "ui.h"
extern const Font* const STYLED[4][4];               // [1 bold + 2 sloping][size]
constexpr int STYLED_LINE[4] = {16, 20, 26, 32}, STYLED_UP[4] = {-2, -2, -1, -3};         // a line's height, and where its top is from there
