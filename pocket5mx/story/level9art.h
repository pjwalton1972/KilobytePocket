// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Level 9's pictures: the earlier games' are drawn with lines and fills, and the later ones' painted.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace story {
struct Greys { int w = 0, h = 0; std::vector<uint8_t> dots; };

// Where the drawings are in a file, if there are any.
bool findDrawings(const std::string& file, uint32_t& at, uint32_t& size);
// Number n of them. early: from before their size was put back by hand.
Greys drawing(const uint8_t* data, uint32_t size, uint32_t n, bool early, int w = 256, int h = 96);
// One that's painted, as it is in a .squ or a .pic for the PC.
Greys painting(const std::string& file);
}
