// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pictures: what a .png or a .jpg looks like in greys, made smaller as it's read so that a big one needn't fit in memory.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace picture {
struct Grey { int w = 0, h = 0; std::vector<uint8_t> dots; };                   // 0 is black
// How big it is itself. False if it isn't one of those.
bool size(const std::string& file, int& w, int& h);
// No bigger than w by h, though it may come out smaller than that.
bool read(const std::string& file, int w, int h, Grey& out);
// In exactly w by h dots of the screen's four greys, four to a byte with the first lowest, in rows of (w + 3) / 4.
std::vector<uint8_t> shown(const Grey& g, int w, int h);
// A .png of dots like those.
std::string png(const uint8_t* dots, int w, int h, int row);
extern void (*breathe)();
}
