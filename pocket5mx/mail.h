// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <string>
class Fat;
int mail(Fat& card);                                 // where to go next
std::string mailSummary(Fat& card);                  // for the home screen
extern std::string writeTo;                          // who Email's to start by writing to, if it's opened for that
