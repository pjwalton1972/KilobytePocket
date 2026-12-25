// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The bare 5mx's calculator.
#include "../pocket5mx/sums.h"
#include <cstdio>

int main() {
    static const char* const SUMS[][2] = {{"200+10%", "220"}, {"200-10%", "180"}, {"50*10%", "5"}, {"12.50 * 3 + 20%", "45"}, {"0.1+0.2", "0.3"}, {"3(4+5)", "27"}, {"2pi", "6.28318530718"},
        {"sin 30", "0.5"}, {"sqrt 2", "1.41421356237"}, {"2^3^2", "512"}, {"-2^2", "-4"}, {"1,000.50*2", "2001"}, {"(1+2", "3"}, {"ans*2", "14"}, {"9\xC3\x97" "3\xC3\xB7" "2", "13.5"},
        {"5/0", ""}, {"2+", ""}, {"foo", ""}, {"1+2)", ""}, {"2 3", ""}, {"10^400", ""}, {"", ""}};
    int wrong = 0;
    for (auto& s : SUMS) {
        double v; const char* why;
        const std::string got = work(s[0], 7, v, why) ? showNumber(v) : "";
        if (got != s[1]) { wrong++; printf("%s = %s, not %s\n", s[0], got.c_str(), s[1]); }
    }
    if (!wrong) puts("the sums are right");
    return wrong != 0;
}
