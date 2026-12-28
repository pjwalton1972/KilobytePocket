// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Puts files in a folder on a card that's a file here. For the app, whose card may be from before there were such things.
#pragma once
#include <string>
#include <utility>
#include <vector>

// Those it has already are left alone, but for games that there's since been a better file of.
bool bringFolder(const std::string& card, const std::string& folder, const std::vector<std::pair<std::string, std::string>>& files);
