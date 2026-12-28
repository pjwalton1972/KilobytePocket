// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Adventures: somewhere to play adventure games that are all words, from files on the card.
#pragma once
class Fat;
int tales(Fat& card, const char* story = nullptr);   // story: one to go straight to. Returns where to go next
