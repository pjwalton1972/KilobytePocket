// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The letters that documents are shown in, drawn from their shapes in whatever size they're wanted, as they're wanted.
#pragma once
#include "ui.h"

struct Outline { const uint8_t* bits; const uint16_t *at, *wide; int16_t x, cap, up, down; };        // in 1024ths of the size, but the widths in 2048ths
extern const Outline OUTLINES[4][4];                 // like Calibri, Arial, Times New Roman and Courier New; [1 bold + 2 sloping]

namespace letters {
constexpr int LEAST = 6, MOST = 120;
// It's there until forget(), and its letters are drawn when they're first used.
const Font& font(int face, int style, int pixels);
void forget();
// Which of the four a font's name is most like.
int faceOf(const char* name);
}
