// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ppp.h"

namespace {
uint16_t check(uint16_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1);
    return c;
}
enum { REQUEST = 1, AGREE, SUGGEST, REJECT, GOODBYE, GOODBYE_TOO, BAD_CODE, BAD_PROTOCOL, ECHO, ECHOED };
}

void Ppp::take(uint8_t b) {
    if (b == 0x7E) { frame(); in.clear(); escaped = false; return; }
    if (b == 0x7D) { escaped = true; return; }
    if (escaped) { b ^= 0x20; escaped = false; }
    if (in.size() < 1700) in.push_back(b);
}

void Ppp::send(int protocol, const std::vector<uint8_t>& body) {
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

void Ppp::control(int protocol, int code, int number, const std::vector<uint8_t>& body) {
    const size_t n = body.size() + 4;
    std::vector<uint8_t> b{uint8_t(code), uint8_t(number), uint8_t(n >> 8), uint8_t(n)};
    b.insert(b.end(), body.begin(), body.end());
    send(protocol, b);
}

void Ppp::ask(int protocol) {
    asked = now;
    asks++;
    if (protocol == LCP) control(LCP, REQUEST, id, {2, 6, 0, 0, 0, 0, 7, 2, 8, 2});      // nothing needs hiding, and it can use the short forms
    else { const uint32_t a = Internet::GATEWAY; control(IPCP, REQUEST, id, {3, 6, uint8_t(a >> 24), uint8_t(a >> 16), uint8_t(a >> 8), uint8_t(a)}); }
}

void Ppp::negotiate(int protocol, const uint8_t* p, size_t n) {
    if (n < 4) return;
    const int code = p[0], number = p[1];
    const size_t size = size_t(p[2] << 8 | p[3]);
    if (size < 4 || size > n) return;
    const std::vector<uint8_t> body(p + 4, p + size);
    bool& mine = protocol == LCP ? lcpMine : ipMine;
    bool& its = protocol == LCP ? lcpIts : ipIts;
    switch (code) {
        case REQUEST: {
            if (its && mine) {                       // it has started again
                mine = its = ipOpen = false;
                if (protocol == LCP) { ipMine = ipIts = false; map = ~0u; shortAddress = shortProtocol = false; }
                asks = 0; id++;
                ask(protocol);
            }
            std::vector<uint8_t> no, rather;
            for (size_t i = 0; i < body.size();) {
                const size_t k = i + 1 < body.size() ? body[i + 1] : 0;
                if (k < 2 || i + k > body.size()) return;
                const auto option = body.begin() + long(i);
                bool good = false;
                if (protocol == LCP) {
                    switch (body[i]) {
                        case 1: case 5: good = true; break;                      // its largest packet, which ours always fit, and its magic number
                        case 2: good = k == 6; if (good) mapSoon = uint32_t(body[i + 2]) << 24 | uint32_t(body[i + 3]) << 16 | uint32_t(body[i + 4]) << 8 | body[i + 5]; break;
                        case 7: good = shortProtocolSoon = true; break;
                        case 8: good = shortAddressSoon = true; break;
                    }
                } else if ((body[i] == 3 || body[i] == 129 || body[i] == 131) && k == 6) {
                    good = true;
                    if (!(body[i + 2] | body[i + 3] | body[i + 4] | body[i + 5])) {      // it's asking what they are
                        const uint32_t a = body[i] == 3 ? Internet::GUEST : Internet::NAMES;
                        for (uint8_t b : {body[i], uint8_t(6), uint8_t(a >> 24), uint8_t(a >> 16), uint8_t(a >> 8), uint8_t(a)}) rather.push_back(b);
                    }
                }
                if (!good) no.insert(no.end(), option, option + long(k));
                i += k;
            }
            if (!no.empty()) { control(protocol, REJECT, number, no); return; }
            if (!rather.empty()) { control(protocol, SUGGEST, number, rather); return; }
            control(protocol, AGREE, number, body);
            its = true;
            break;
        }
        case AGREE: if (number == id) mine = true; break;
        case SUGGEST: case REJECT:                   // we can do without all of them
            if (number != id) return;
            id++;
            asked = now; asks++;
            control(protocol, REQUEST, id, {});
            return;
        case GOODBYE:
            control(protocol, GOODBYE_TOO, number, {});
            if (protocol == LCP) over = true; else ipOpen = ipMine = ipIts = false;
            return;
        case BAD_PROTOCOL: case BAD_CODE: case GOODBYE_TOO: case ECHOED: case 11: return;
        case ECHO: if (protocol == LCP) { std::vector<uint8_t> b(body); for (size_t i = 0; i < 4 && i < b.size(); i++) b[i] = 0; control(LCP, ECHOED, number, b); } return;
        default: control(protocol, BAD_CODE, id, std::vector<uint8_t>(p, p + size)); return;
    }
    if (!mine || !its) return;
    if (protocol == LCP) {
        map = mapSoon; shortProtocol = shortProtocolSoon; shortAddress = shortAddressSoon;
        asks = 0; id++;
        ask(IPCP);
    } else ipOpen = true;
}

void Ppp::frame() {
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
    if (protocol == LCP) { if (!asks && !lcpMine) ask(LCP); negotiate(LCP, p, n); }
    else if (!lcpMine || !lcpIts) return;
    else if (protocol == IPCP) negotiate(IPCP, p, n);
    else if (protocol == IP) { if (ipOpen) net.send(p, n); }
    else if (protocol == PAP) { if (n >= 4 && p[0] == 1) control(PAP, 2, p[1], {0}); }        // any name and password will do
    else {
        std::vector<uint8_t> b{uint8_t(protocol >> 8), uint8_t(protocol)};
        b.insert(b.end(), p, p + n);
        control(LCP, BAD_PROTOCOL, id, b);
    }
}

void Ppp::poll(uint64_t ms) {
    now = ms;
    if (asks && now - asked > 3000) {
        if (asks > 10) { over = true; return; }
        if (!lcpMine) ask(LCP); else if (lcpIts && !ipMine) ask(IPCP);
    }
    net.poll(ms);
    std::vector<uint8_t> p;
    while (out.size() < 3000 && net.receive(p)) if (ipOpen) send(IP, p);
}
