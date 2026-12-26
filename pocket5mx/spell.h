// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Whether words are spelt right, the British way, and what they might have been meant to be.
#pragma once
#include <string>
#include <string_view>
#include <vector>
class Fat;

namespace spell {
bool right(std::string_view word);                   // UTF-8, with nothing round it
std::vector<std::string> ideas(std::string_view word);          // the likeliest first, eight at most
void ignore(const std::string& word);                // until it's switched off or forgotten
void forget();
// Words of your own, one to a line in a file on the card.
void load(Fat& card);
bool add(Fat& card, const std::string& word);

struct Bit { size_t from, to; };
// The next word that ought to be in a dictionary, from i on. False if there aren't any more. Addresses and things with numbers in aren't.
bool next(std::string_view text, size_t& i, Bit& word);
}
