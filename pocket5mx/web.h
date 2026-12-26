// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <string>
class Fat;
int web(Fat& card, bool server = false);                                  // returns where to go next
extern std::string webAddress;                       // what Web's to start by opening, if it's opened for that
