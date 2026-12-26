// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Telnet: what's asked for between the text, and who does the echoing. It isn't encrypted.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

class Telnet {
public:
    std::string out;                                 // to be sent
    void begin(int columns, int rows, bool speakFirst);      // speakFirst: at the usual port, so it's telnet for sure
    std::string feed(std::string_view s);            // what there is of it to show
    // Something typed, as a terminal has it. What comes back is to be shown here, if the other end won't.
    std::string type(std::string_view s);
    void resize(int columns, int rows);
    bool lineByLine() const { return !echoes && !goesAhead; }
private:
    enum { WILL = 251, WONT, DO, DONT, IAC, SB = 250, SE = 240, ECHO = 1, AHEAD = 3, TYPE = 24, SIZE = 31 };
    int cols = 80, lines = 24, step = 0;
    uint8_t verb = 0;
    bool echoes = false, goesAhead = false, spoken = false, sizes = false, wasReturn = false;
    bool theirs[256] = {}, ours[256] = {}, offered[256] = {}, wanted[256] = {};        // what's agreed, and what we said first
    std::string asked, typed;
    void say(uint8_t v, uint8_t what) { out += char(IAC); out += char(v); out += char(what); }
    void agree(uint8_t what);
    void size();
    void send(std::string_view s) { for (char c : s) { out += c; if (uint8_t(c) == IAC) out += c; } }
};
