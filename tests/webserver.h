// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Stands in for the 5mx's serial port, with a WiFi modem and the web server at the other end of it. What the server
// sends is in a file from tests/make-pages.py. It can spoil one byte in "noise".
#pragma once
#include "../pocket5mx/tunnel.h"
#include <arpa/inet.h>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace pretend {
inline std::vector<std::string> pages;               // each is what's in the message that answers
inline std::deque<uint8_t> toPsion;
inline std::string line, piece, knocked, welcome;
inline Tunnel tunnel;
inline Pass knows = pairing("ABCDEFGHJKM2");         // who it lets in
inline bool held = false;
inline std::vector<std::string> pieces;
inline uint32_t now = 0;
inline long came = 0;                                // how much it has said
inline int real = -1;                               // or it's a real SSH server of our own, here, at port SSHD
inline bool live = false, online = false;
inline int noise = 0, asked = 0, request = -1;
inline uint32_t speed = 115200;                      // what the modem's set to
inline bool inCall = false, ignores = false;         // it's still in a call, and won't have its speed changed
inline uint32_t chance() { static uint32_t s = 77; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }

inline void load(const char* file) {
    std::ifstream f(file, std::ios::binary);
    const std::string s{std::istreambuf_iterator<char>(f), {}};
    for (size_t at = 0; at + 4 <= s.size();) { uint32_t n = 0; for (size_t i = 0; i < 4; i++) n |= uint32_t(uint8_t(s[at + i])) << i * 8; pages.push_back(s.substr(at + 4, n)); at += 4 + n; }
}
inline void put(uint8_t b) { if (noise && chance() % uint32_t(noise) == 0) { if (chance() & 1) return; b ^= uint8_t(1 << chance() % 8); } toPsion.push_back(b); }
inline uint16_t crc(const std::string& b) { uint16_t c = 0xFFFF; for (char x : b) { c ^= uint8_t(x); for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1); } return c; }
inline void frame(char kind, uint16_t index, const std::string& d) {
    std::string b{kind, char(request), char(index & 255), char(index >> 8)};
    b += d;
    if (kind != 'n') b = "C" + tunnel.seal(b);
    const uint16_t c = uint16_t(~crc(b));
    b += char(c & 255); b += char(c >> 8);
    put(0x7E);
    for (char x : b) { const uint8_t v = uint8_t(x); if (v == 0x7E || v == 0x7D || v == 0xFF || v == 0x11 || v == 0x13) { put(0x7D); put(v ^ 0x20); } else put(v); }
    put(0x7E);
}
inline void add(char kind, const std::string& d) {
    size_t at = 0;
    do { const bool more = d.size() - at > 512; pieces.push_back(std::string{char(uint8_t(kind) | (more ? 0x80 : 0))} + d.substr(at, 512)); at += 512; } while (at < d.size());
}
inline void sendFrom(size_t n) { for (; n < pieces.size(); n++) frame(pieces[n][0], uint16_t(n), pieces[n].substr(1)); }
inline void heard(const std::string& raw) {
    std::string b;
    for (size_t i = 0; i < raw.size(); i++) b += raw[i] == 0x7D && i + 1 < raw.size() ? char(raw[++i] ^ 0x20) : raw[i];
    if (b.size() < 6 || crc(b) != 0xF0B8) return;
    if (b[0] == 'N') {
        const std::string s = b.substr(4, b.size() - 6);
        if (s != knocked) {
            uint8_t fresh[32]; for (uint8_t& x : fresh) x = uint8_t(chance());
            if (tunnel.ready()) return;
            welcome = s.compare(0, 8, knows.id) ? "" : tunnel.answer(s, knows.key, fresh);
            if (welcome.empty()) { online = false; for (char x : std::string("\r\nNO CARRIER\r\n")) toPsion.push_back(uint8_t(x)); return; }
            knocked = s;
            if (knows.id[0] == 'p') knows = tunnel.own();
        }
        frame('n', 0, welcome);
        return;
    }
    if (std::string o; b[0] == 'C' && tunnel.open(b.substr(1, b.size() - 3), o)) b = o + ".."; else return;
    if (b[0] == 'X') { online = false; return; }
    if (b[0] == 'R') { sendFrom(size_t(uint8_t(b[2]) | uint8_t(b[3]) << 8)); frame('H', 0, ""); return; }
    if (b[0] != 'Q') return;
    if (uint8_t(b[1]) == request) { sendFrom(0); return; }
    request = uint8_t(b[1]);
    pieces.clear();
    add('S', "Reading it");
    // A message is a letter and what it holds, one after another.
    const std::string& p = pages[size_t(asked++) % pages.size()];
    for (size_t at = 0; at + 5 <= p.size();) { uint32_t n = 0; for (size_t i = 0; i < 4; i++) n |= uint32_t(uint8_t(p[at + 1 + i])) << i * 8; add(p[at], p.substr(at + 5, n)); at += 5 + n; }
    sendFrom(0);
}
}

namespace hw {
void serialOff() { if (pretend::real >= 0) { close(pretend::real); pretend::real = -1; } pretend::live = false; pretend::toPsion.clear(); if (pretend::online) { pretend::online = false; } pretend::toPsion.clear(); }
void serialOn(uint32_t baud) { serialOff(); pretend::live = true; pretend::now = baud; pretend::line.clear(); pretend::request = -1; }
bool serialLive() { return pretend::live; }
uint32_t serialWaiting() {
    using namespace pretend;
    if (uint8_t b[2048]; real >= 0 && toPsion.empty()) {
        const ssize_t n = recv(real, b, sizeof b, MSG_DONTWAIT);
        for (ssize_t i = 0; i < n; i++) put(b[i]);
        if (n > 0) came += n;
        if (!n) { close(real); real = -1; online = false; for (char x : std::string("\r\nNO CARRIER\r\n")) toPsion.push_back(uint8_t(x)); }
    }
    return uint32_t(toPsion.size());
}
int serialRead() { using namespace pretend; serialWaiting(); if (toPsion.empty()) return -1; const int b = toPsion.front(); toPsion.pop_front(); return b; }
void serialWrite(const uint8_t* p, uint32_t n) {
    using namespace pretend;
    while (n--) {
        const char c = char(*p++);
        if (now != speed) continue;
        if (inCall) { line += c; if (line.size() > 2 && line.compare(line.size() - 3, 3, "+++") == 0) { inCall = false; line.clear(); for (char x : std::string("\r\nOK\r\n")) toPsion.push_back(uint8_t(x)); held = true; } continue; }
        if (real >= 0) { send(real, &c, 1, MSG_NOSIGNAL); continue; }
        if (online) { if (c == 0x7E) { if (!piece.empty()) heard(piece); piece.clear(); } else piece += c; continue; }
        if (c != '\r') { line += c; continue; }
        std::string say;
        if (line == "AT$SB=115200" && !ignores) { speed = 115200; line.clear(); continue; }
        if (line == "ATH") held = false;
        if (line.compare(0, 3, "ATD") == 0 && held) say = "\r\nERROR\r\n";
        else if (line.compare(0, 3, "ATD") == 0) { say = pages.empty() ? "\r\nNO CARRIER\r\n" : "\r\nCONNECT 115200\r\n"; online = !pages.empty(); piece.clear(); tunnel.forget(); knocked.clear();
            if (const char* at = getenv("SSHD"); at && line.size() > 3 && line.compare(line.size() - 3, 3, ":22") == 0) {
                sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(uint16_t(atoi(at))); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                came = 0; real = socket(AF_INET, SOCK_STREAM, 0);
                if (connect(real, reinterpret_cast<sockaddr*>(&a), sizeof a)) { close(real); real = -1; }
            }
        }
        else if (line.compare(0, 2, "AT") == 0) say = "\r\nOK\r\n";
        for (char x : say) toPsion.push_back(uint8_t(x));
        line.clear();
    }
}
}
