// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pppline.h"

namespace {
uint16_t check(uint16_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1);
    return c;
}
}

void PppLine::take(uint8_t b) {
    if (b == 0x7E) { frame(); in.clear(); escaped = false; return; }
    if (b == 0x7D) { escaped = true; return; }
    if (escaped) { b ^= 0x20; escaped = false; }
    if (in.size() < 1700) in.push_back(b);
}

void PppLine::send(int protocol, const std::vector<uint8_t>& body) {
    const uint32_t hide = protocol == LCP ? ~0u : map;
    uint16_t c = 0xFFFF;
    auto raw = [&](uint8_t b) { if (b == 0x7E || b == 0x7D || (b < 32 && hide >> b & 1)) { out.push_back(0x7D); b ^= 0x20; } out.push_back(b); };
    auto put = [&](uint8_t b) { c = check(c, b); raw(b); };
    out.push_back(0x7E);
    if (protocol == LCP || !shortAddress) { put(0xFF); put(0x03); }
    if (protocol > 0xFF || !shortProtocol) put(uint8_t(protocol >> 8));
    put(uint8_t(protocol));
    for (uint8_t b : body) put(b);
    c = uint16_t(~c);
    raw(uint8_t(c)); raw(uint8_t(c >> 8));
    out.push_back(0x7E);
}

void PppLine::control(int protocol, int code, int number, const std::vector<uint8_t>& body) {
    const size_t n = body.size() + 4;
    std::vector<uint8_t> b{uint8_t(code), uint8_t(number), uint8_t(n >> 8), uint8_t(n)};
    b.insert(b.end(), body.begin(), body.end());
    send(protocol, b);
}

void PppLine::frame() {
    if (in.size() < 4) return;
    uint16_t c = 0xFFFF;
    for (uint8_t b : in) c = check(c, b);
    if (c != 0xF0B8) return;
    in.resize(in.size() - 2);
    size_t at = 0;
    if (in.size() >= 2 && in[0] == 0xFF && in[1] == 0x03) at = 2;
    if (at >= in.size()) return;
    int protocol = in[at++];
    if (!(protocol & 1)) { if (at >= in.size()) return; protocol = protocol << 8 | in[at++]; }
    const uint8_t* p = in.data() + at;
    const size_t n = in.size() - at;
    packet(protocol, p, n);
}
