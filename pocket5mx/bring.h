// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Puts a new folder, and what's in it, on a card that's a file here. For the app, whose card may be from before there was such a folder.
#pragma once
#include <string>
#include <utility>
#include <vector>

// Does nothing, and it's still true, if the card has a folder with that name.
bool bringFolder(const std::string& card, const std::string& folder, const std::vector<std::pair<std::string, std::string>>& files);
