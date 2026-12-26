// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "modem.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <sys/socket.h>
#include <unistd.h>

WifiModem::~WifiModem() { hangUp(); }

void WifiModem::hangUp() {
    if (fd >= 0) close(fd);
    if (dialling >= 0) close(dialling);
    fd = dialling = -1;
    ppp.reset(); lookup.reset();
    toSend.clear();
    online = telnet = false; telnetStep = 0; pluses = 0;
}

void WifiModem::say(const std::string& s) { out.insert(out.end(), s.begin(), s.end()); }

void WifiModem::reply(Reply r) {
    if (quiet) return;
    if (!words) { say(std::to_string(int(r)) + "\r"); return; }
    say(std::string("\r\n") + (r == OK ? "OK" : r == CONNECT ? "CONNECT 115200" : r == NO_CARRIER ? "NO CARRIER" : r == NO_ANSWER ? "NO ANSWER" : "ERROR") + "\r\n");
}

void WifiModem::setLines(bool d, bool r) {
    if (dtr && !d && (carrier() || lookup || dialling >= 0)) hangUp();
    dtr = d; rts = r;
}

uint8_t WifiModem::give() {
    if (out.empty()) return ppp->give();
    const uint8_t b = out.front();
    out.pop_front();
    return b;
}

void WifiModem::toLine(uint8_t b) {
    if (ppp) { ppp->take(b); return; }
    toSend.push_back(b);
    if (telnet && b == 255) toSend.push_back(b);
}

void WifiModem::take(uint8_t b) {
    if (online) {
        // A second's quiet, three pluses and another second's quiet: back to commands.
        if (b == escape && (pluses ? now - plusAt < 1000 && pluses < 3 : now - spoke >= 1000)) pluses++; else pluses = 0;
        plusAt = spoke = now;
        toLine(b);
        return;
    }
    if (lookup || dialling >= 0) { if (b != '\n') { hangUp(); reply(NO_CARRIER); } return; }    // any key stops it dialling
    // A computer that thinks this is a cable to the internet: the start of PPP, or what Windows says first.
    recent = recent << 8 | b;
    if (recent == 0x7EFF7D23) {
        line.clear();
        ppp = std::make_unique<Ppp>(); online = true; spoke = now;
        for (int s = 24; s >= 0; s -= 8) ppp->take(uint8_t(recent >> s));
        return;
    }
    // Nothing is said, or echoed, until there's an AT: it may not be a modem that it wants. EPOC's own link to
    // a PC, which starts switched on, would never rest if it heard itself.
    if (line.empty() || (line.size() == 1 && (line[0] | 32) == 'a')) {
        if (line.empty()) { if ((b | 32) == 'a') line = char(b); else client = b == "CLIENT"[client] ? client + 1 : b == 'C'; }
        else if ((b | 32) == 't') { line += char(b); if (echo) say(line); }
        else if (b == '/') { line.clear(); if (echo) say("A/"); command(last); }
        else if ((b | 32) != 'a') line.clear();
        if (client == 6) { client = 0; say("CLIENTSERVER"); }
        return;
    }
    if (echo && b != '\n') out.push_back(b);
    if (b == 8 || b == 127) { if (line.size() > 2) line.pop_back(); return; }
    if (b != '\r') { if (line.size() < 300 && b >= 32) line += char(b); return; }
    std::string s;
    std::swap(s, line);
    last = s.substr(2);
    command(last);
}

void WifiModem::command(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        char c = char(s[i++] & 0x7F);
        if (c == ' ') continue;
        if (c >= 'a') c = char(c - 32);
        if (c == '+') {                              // only what it can do about faxes, which is nothing
            const std::string rest = s.substr(i);
            if (rest == "FCLASS=?" || rest == "FCLASS?") { say("\r\n0\r\n"); break; }
            if (rest == "FCLASS=0") break;
            reply(ERROR);
            return;
        }
        // Its WiFi and its speed are the phone's own business, but it's as polite about them as a real one.
        if (c == '$') { reply(OK); return; }
        if (c == 'N' && i + 1 < s.size() && (s[i] | 32) == 'e' && (s[i + 1] | 32) == 't') { i += 2; plain = i < s.size() && s[i] == '0'; if (i < s.size()) i++; continue; }
        bool more = false;
        if (c == '&' || c == '%' || c == '\\' || c == '*') { if (i < s.size()) i++; more = true; }
        const char* p = s.c_str() + i;
        char* e;
        const long v = strtol(p, &e, 10);
        if (c != 'D') i += size_t(e - p);
        if (more) continue;
        switch (c) {
            case 'D': dial(s.substr(i)); return;
            case 'E': echo = v; break;
            case 'V': words = v; break;
            case 'Q': quiet = v; break;
            case 'H': hangUp(); break;
            case 'O': if (carrier()) { online = true; spoke = now; pluses = 0; reply(CONNECT); return; } reply(NO_CARRIER); return;
            case 'A': reply(NO_CARRIER); return;
            case 'I': say("\r\nKilobyte Pocket WiFi modem\r\n"); break;
            case 'Z': hangUp(); echo = words = true; quiet = false; escape = 43; plain = false; break;
            case 'S':
                if (i < s.size() && s[i] == '=') { const long x = strtol(s.c_str() + i + 1, &e, 10); if (v == 2) escape = int(x); i = size_t(e - s.c_str()); }
                else if (i < s.size() && s[i] == '?') { i++; say("\r\n" + std::string(v == 2 ? "043" : "000") + "\r\n"); }
                break;
            case 'B': case 'C': case 'L': case 'M': case 'N': case 'P': case 'T': case 'W': case 'X': case 'Y': case ',': case ';': break;
            default: reply(ERROR); return;
        }
    }
    reply(OK);
}

void WifiModem::dial(std::string to) {
    hangUp();
    to.erase(std::remove_if(to.begin(), to.end(), [](char c) { return c == ' ' || c == '"' || c == ';'; }), to.end());
    if (to.empty()) { reply(ERROR); return; }
    // Digits, and what goes with them: waiting for a tone, tones or pulses, pauses.
    if (to.find_first_not_of("0123456789#*,+-()wWtTpP@!") == std::string::npos && to.find_first_of("0123456789") != std::string::npos) {
        reply(CONNECT);
        ppp = std::make_unique<Ppp>(); online = true; spoke = now;
        return;
    }
    // T for tones comes before a name too, usually: ATDTexample.com. A name that starts with one needs two.
    if ((to[0] | 32) == 't' || (to[0] | 32) == 'p') to.erase(0, 1);
    port = 23;
    if (const size_t colon = to.rfind(':'); colon != std::string::npos) {
        const int n = atoi(to.c_str() + colon + 1);
        if (n < 1 || n > 65535) { reply(ERROR); return; }
        port = uint16_t(n);
        to.erase(colon);
    }
    dialled = now;
    lookup = std::make_unique<Lookup>(to);
}

void WifiModem::frame(uint64_t ms) {
    if (ms < now) spoke = plusAt = dialled = ms;     // it's gone back to an earlier time
    now = ms;
    if (online && pluses == 3 && now - plusAt >= 1000) { online = false; pluses = 0; reply(OK); }
    if (lookup && lookup->done()) {
        const uint32_t a = lookup->address();
        lookup.reset();
        dialling = a ? startConnecting(a, port) : -1;
        if (dialling < 0) reply(NO_CARRIER);
    }
    if (dialling >= 0) {
        const Connecting c = connected(dialling);
        if (c == Connecting::YES) { fd = dialling; dialling = -1; online = true; telnet = port == 23 && !plain; spoke = now; reply(CONNECT); }
        else if (c == Connecting::NO || now - dialled > 60000) { hangUp(); reply(c == Connecting::NO ? NO_CARRIER : NO_ANSWER); }
    }
    if (ppp) {
        ppp->poll(ms);
        if (ppp->finished()) { hangUp(); reply(NO_CARRIER); }
        return;
    }
    if (fd < 0) return;
    uint8_t b[2048];
    bool gone = false;
    while (!toSend.empty()) {
        const size_t n = std::min(sizeof b, toSend.size());
        std::copy_n(toSend.begin(), n, b);
        const ssize_t k = ::send(fd, b, n, MSG_NOSIGNAL);
        if (k <= 0) { gone = errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR; break; }
        toSend.erase(toSend.begin(), toSend.begin() + k);
    }
    while (!gone && online && out.size() < 4096) {
        const ssize_t k = recv(fd, b, sizeof b, 0);
        if (k < 0) { gone = errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR; break; }
        if (!k) { gone = true; break; }
        for (ssize_t i = 0; i < k; i++) {
            const uint8_t c = b[i];
            if (!telnet) { out.push_back(c); continue; }
            switch (telnetStep) {                    // what telnet asks for, between the text
                case 0: if (c == 255) telnetStep = 1; else out.push_back(c); break;
                case 1:
                    if (c == 255) { out.push_back(c); telnetStep = 0; }
                    else if (c >= 251 && c <= 254) { telnetVerb = c; telnetStep = 2; }
                    else telnetStep = c == 250 ? 3 : 0;
                    break;
                case 2: {
                    const bool fine = c == 0 || c == 1 || c == 3;        // eight bits, it echoes, and no "go ahead"
                    if (telnetVerb == 251) for (uint8_t x : {uint8_t(255), uint8_t(fine ? 253 : 254), c}) toSend.push_back(x);
                    if (telnetVerb == 253) for (uint8_t x : {uint8_t(255), uint8_t(fine && c != 1 ? 251 : 252), c}) toSend.push_back(x);
                    telnetStep = 0;
                    break;
                }
                case 3: if (c == 255) telnetStep = 4; break;
                case 4: telnetStep = c == 240 ? 0 : 3; break;
            }
        }
    }
    if (gone) { hangUp(); reply(NO_CARRIER); }
}
