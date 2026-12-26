// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "telnet.h"
#include <cstring>

void Telnet::begin(int c, int r, bool speakFirst) {
    *this = Telnet();
    cols = c; lines = r;
    if (!speakFirst) return;
    say(DO, AHEAD); wanted[AHEAD] = true;
    say(WILL, TYPE); offered[TYPE] = true;
    say(WILL, SIZE); offered[SIZE] = true;
}

void Telnet::size() {
    out += char(IAC); out += char(SB); out += char(SIZE);
    const char s[4] = {char(cols >> 8), char(cols), char(lines >> 8), char(lines)};
    send({s, 4});
    out += char(IAC); out += char(SE);
}
void Telnet::resize(int c, int r) { cols = c; lines = r; if (sizes) size(); }

// Each thing is only answered when that changes something, or two ends could go on for ever.
void Telnet::agree(uint8_t what) {
    const bool can = verb == WILL ? what == ECHO || what == AHEAD || what == 0 : what == AHEAD || what == TYPE || what == SIZE || what == 0;
    if (verb == WILL) { if (!theirs[what] && can) { theirs[what] = true; if (!wanted[what]) say(DO, what); } else if (!can) say(DONT, what); wanted[what] = false; }
    else if (verb == WONT) { if (theirs[what]) say(DONT, what); theirs[what] = wanted[what] = false; }
    else if (verb == DO) {
        if (!can) { say(WONT, what); return; }
        if (ours[what]) return;
        ours[what] = true;
        if (!offered[what]) say(WILL, what);
        offered[what] = false;
        if (what == SIZE) { sizes = true; size(); }
    } else { if (ours[what]) say(WONT, what); ours[what] = offered[what] = false; if (what == SIZE) sizes = false; }
    echoes = theirs[ECHO]; goesAhead = theirs[AHEAD];
    if (!lineByLine() && !typed.empty()) { send(typed); typed.clear(); }
}

std::string Telnet::feed(std::string_view s) {
    std::string show;
    for (char ch : s) {
        const uint8_t c = uint8_t(ch);
        switch (step) {
            case 0:
                if (c == IAC) { step = 1; spoken = true; }
                else if (c || !wasReturn) show += ch;                    // a return on its own has a nought after it
                if (c != IAC) wasReturn = c == '\r';
                break;
            case 1:
                if (c == IAC) { show += ch; step = 0; }
                else if (c >= WILL && c <= DONT) { verb = c; step = 2; }
                else { step = c == SB ? 3 : 0; asked.clear(); }
                break;
            case 2: step = 0; agree(c); break;
            case 3: if (c == IAC) step = 4; else if (asked.size() < 40) asked += ch; break;
            case 4:
                if (c == IAC) { if (asked.size() < 40) asked += ch; step = 3; break; }
                step = 0;
                if (asked.size() > 1 && uint8_t(asked[0]) == TYPE && asked[1] == 1) { out += char(IAC); out += char(SB); out += char(TYPE); out += '\0'; out += "xterm-256color"; out += char(IAC); out += char(SE); }
                break;
        }
    }
    return show;
}

std::string Telnet::type(std::string_view s) {
    std::string show;
    // One key, as a rule. With nobody at the other end echoing, a line is put together here, and sent when it's finished.
    if (!lineByLine()) {
        for (char c : s) { if (c == '\r') { out += '\r'; out += ours[0] ? "" : std::string(1, '\0'); } else send({&c, 1}); }
        if (!echoes) for (char c : s) { if (c == '\r') show += "\r\n"; else if (uint8_t(c) >= 32 && c != 127) show += c; else if (c == 127) show += "\b \b"; if (c == 27) break; }
        return show;
    }
    if (!s.empty() && s[0] == 27 && s.size() > 1 && s.substr(0, 6) != "\x1b[200~") return show;                  // there's nothing for arrows to do
    for (char c : s) {
        if (c == '\r') { send(typed); typed.clear(); out += "\r\n"; show += "\r\n"; }
        else if (c == 127 || c == '\b') {
            if (typed.empty()) continue;
            while (typed.size() > 1 && (typed.back() & 0xC0) == 0x80) typed.pop_back();
            typed.pop_back(); show += "\b \b";
        } else if (uint8_t(c) < 32 && c != '\t') { send(typed); typed.clear(); send({&c, 1}); }
        else if (typed.size() < 1000) { typed += c; show += c; }
    }
    return show;
}
