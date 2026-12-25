// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <string>
#include <string_view>

// Works out a sum as it's written: + - * / ^ ( ) and %, sqrt, sin, cos, tan (in degrees), ln, log, pi and ans.
// "200+10%" is 220. False if it can't, with why.
bool work(std::string_view sum, double ans, double& result, const char*& why);
std::string showNumber(double v);
int sums();                                          // the calculator: returns when it's left, with where to go next (a ui::Key)
