// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The BBC's picture on the Psion's screen: 640 dots by 240, in four shades. Only what's been written to is drawn again.
#pragma once
#include "machine.h"

namespace beeb {
class Painter {
public:
    static constexpr int LINE = 160, TALL = 240;
    bool light = false;                              // whether black's the paper's colour
    void show(Machine& m, uint8_t* out, bool everything = false);
private:
    struct Table { Look look; uint32_t used = 0; bool ready = false; uint32_t words[2][256]; } tables[4];      // what each byte looks like on even lines and odd ones. used: when
    uint32_t uses = 0;
    uint8_t tone[2][8] = {};                         // four dots across of each colour, on even lines and odd
    uint8_t colours = 0;                             // which there are
    uint32_t shape = 0, was[Field::ROWS] = {};       // what's on the screen now
    uint16_t cursorWas[Field::ROWS] = {};
    bool lower[Field::ROWS] = {}, flashes[Field::ROWS] = {}, lightWas = false, flashWas = false;
    uint8_t teletextTones[8][8][4] = {};

    Table& table(const Look& l);
    void shades(uint8_t which);
    bool teletext(Machine& m, const Field::Row& r, int n, int y, int skip, uint8_t* out, bool on);
};
}
