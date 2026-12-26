// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "netcard.h"
#include <cstring>

namespace {
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void put32(std::vector<uint8_t>& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s)); }
void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }
}

void NetCard::enter(int s) { state = decltype(state)(s); at = now; heard.clear(); }
void NetCard::say(const char* s) { if (cable) while (*s) cable->take(uint8_t(*s++)); }
void NetCard::flush() { if (cable) while (PppLine::ready()) cable->take(give()); }

void NetCard::hangUp() {
    if (state >= LINK && state != RESTING && cable) { control(LCP, GOODBYE, id++, {}); flush(); }
    if (state != OFF && cable) cable->setLines(false, false);
    state = OFF;
    frames.clear(); in.clear(); out.clear();
    lcpMine = lcpIts = ipMine = false; address = other = names[0] = names[1] = 0;
    map = ~0u; shortProtocol = shortAddress = escaped = false; askNames = true;
}

void NetCard::use(bool yes) {
    wanted = yes;
    idle = now;
    if (!yes || (state != OFF && state != RESTING) || !cable) return;
    hangUp();
    cable->setBaud(115200);
    cable->setLines(true, true);
    tries = 0;
    enter(WAKING);
}

void NetCard::ask() {
    at = now;
    if (!lcpMine) { control(LCP, REQUEST, id, {2, 6, 0, 0, 0, 0, 7, 2, 8, 2}); }
    else {
        std::vector<uint8_t> b{3, 6};
        put32(b, address);
        if (askNames) for (int i = 0; i < 2; i++) { b.push_back(uint8_t(129 + i * 2)); b.push_back(6); put32(b, names[i]); }
        control(IPCP, REQUEST, id, b);
    }
    flush();
}

void NetCard::poll(int64_t t) {
    if (t < now) at = idle = t;
    now = t;
    if (state == OFF || !cable) return;
    for (int i = 0; i < 400 && cable->ready(); i++) {
        const uint8_t b = cable->give();
        // What the modem says, before the line's made and if it's lost.
        if (b == '\n' || (b >= 32 && b < 127)) { heard += char(b); if (heard.size() > 200) heard.erase(0, 100); }
        if (state >= LINK && state != RESTING) { if (b == 0x7E) heard.clear(); take(b); }
    }
    auto has = [&](const char* s) { return heard.find(s) != std::string::npos; };
    const int64_t gone = now - at;
    switch (state) {
        case WAKING: if (gone > 200) { say("\rAT\r"); enter(HELLO); } break;
        case HELLO:
            if (has("OK") && tries == 1) { tries = 2; say("ATH\r"); enter(HELLO); }        // it was in a call
            else if (has("OK")) { say("ATDT777\r"); enter(DIALLING); }
            else if (gone > 1300) { if (++tries > 4) enter(RESTING); else { say(tries == 1 ? "+++" : "\rAT\r"); enter(HELLO); } }
            break;
        case DIALLING:
            if (const size_t c = heard.find("CONNECT"); c != std::string::npos && heard.find('\n', c) != std::string::npos) { in.clear(); enter(LINK); tries = 0; ask(); }
            else if (has("NO CARRIER") || has("ERROR") || gone > 30000) enter(RESTING);
            break;
        case LINK:
            if (gone > 2000) { if (++tries > 8) enter(RESTING); else if (!lcpMine || lcpIts) ask(); }
            break;
        case UP:
            if (has("NO CARRIER")) { hangUp(); if (wanted) use(true); return; }
            break;
        default: if (gone > 15000 && wanted) { state = OFF; use(true); return; }            // and it tries again
    }
    flush();
    // A minute with no one using it, so that one program after another needn't dial again.
    if (wanted) idle = now; else if (now - idle > 60000) hangUp();
}

void NetCard::packet(int protocol, const uint8_t* p, size_t n) {
    if (protocol == IP) { if (state == UP && n >= 20 && frames.size() < 20) deliver(0x800, std::vector<uint8_t>(p, p + n)); return; }
    if (n < 4) return;
    const int code = p[0], number = p[1];
    const size_t size = size_t(p[2] << 8 | p[3]);
    if (size < 4 || size > n) return;
    if (protocol != LCP && protocol != IPCP) {
        if (protocol == PAP) return;
        std::vector<uint8_t> b{uint8_t(protocol >> 8), uint8_t(protocol)};
        b.insert(b.end(), p, p + n);
        control(LCP, BAD_PROTOCOL, id, b);
        return;
    }
    const std::vector<uint8_t> body(p + 4, p + size);
    auto each = [&](auto f) { for (size_t i = 0; i + 1 < body.size() && body[i + 1] >= 2 && i + body[i + 1] <= body.size(); i += body[i + 1]) f(&body[i], size_t(body[i + 1])); };
    switch (code) {
        case REQUEST: {
            std::vector<uint8_t> no;
            uint32_t m = ~0u; bool sp = false, sa = false, pap = false;
            each([&](const uint8_t* o, size_t k) {
                bool good = false;
                if (protocol == IPCP) { if (o[0] == 3 && k == 6) { good = true; other = get32(o + 2); } }
                else switch (o[0]) {
                    case 1: case 5: good = true; break;
                    case 2: if (k == 6) { good = true; m = get32(o + 2); } break;
                    case 3: if (k == 4 && o[2] == 0xC0 && o[3] == 0x23) good = pap = true; break;         // a password, any will do
                    case 7: good = sp = true; break;
                    case 8: good = sa = true; break;
                }
                if (!good) no.insert(no.end(), o, o + k);
            });
            control(protocol, no.empty() ? AGREE : REJECT, number, no.empty() ? body : no);
            if (!no.empty()) break;
            if (protocol == LCP) {
                if (state == UP) { state = LINK; lcpMine = ipMine = false; id++; tries = 0; ask(); }
                map = m; shortProtocol = sp; shortAddress = sa;
                const bool was = lcpIts;
                lcpIts = true;
                if (pap) { std::vector<uint8_t> b{6, 'p', 'o', 'c', 'k', 'e', 't', 6, 'p', 'o', 'c', 'k', 'e', 't'}; control(PAP, REQUEST, 1, b); }
                if (lcpMine && !was) ask();
            }
            break;
        }
        case AGREE:
            if (number != id) break;
            id++;
            if (protocol == LCP) { if (!lcpMine) { lcpMine = true; tries = 0; if (lcpIts) ask(); } }
            else { ipMine = true; if (address) enter(UP); }
            break;
        case SUGGEST: case REJECT:
            if (number != id) break;
            id++;
            if (protocol == LCP) { at = now; control(LCP, REQUEST, id, {}); break; }
            if (code == REJECT) { bool all = false; each([&](const uint8_t* o, size_t) { if (o[0] == 3) all = true; }); if (all) break; askNames = false; }
            else each([&](const uint8_t* o, size_t k) { if (k == 6) { if (o[0] == 3) address = get32(o + 2); else if (o[0] == 129) names[0] = get32(o + 2); else if (o[0] == 131) names[1] = get32(o + 2); } });
            ask();
            break;
        case GOODBYE: control(protocol, GOODBYE_TOO, number, {}); if (protocol == LCP) { flush(); enter(RESTING); } break;
        case ECHO: if (protocol == LCP) { std::vector<uint8_t> b(body); for (size_t i = 0; i < 4 && i < b.size(); i++) b[i] = 0; control(LCP, ECHOED, number, b); } break;
        default: break;
    }
}

// ------------------------------------------------------------ Ethernet

void NetCard::deliver(int type, const std::vector<uint8_t>& body, bool everyone) {
    std::vector<uint8_t> f;
    f.reserve(14 + body.size());
    for (uint8_t b : ME) f.push_back(everyone ? 0xFF : b);
    f.insert(f.end(), OTHER, OTHER + 6);
    put16(f, uint32_t(type));
    f.insert(f.end(), body.begin(), body.end());
    if (f.size() < 60) f.resize(60);
    frames.push_back(std::move(f));
}

void NetCard::sendFrame(const uint8_t* p, size_t n) {
    if (n < 34) return;
    const int type = p[12] << 8 | p[13];
    p += 14; n -= 14;
    if (type == 0x806) {                             // who has this address? Everyone but us is at the other end
        if (n < 28 || p[7] != 1 || get32(p + 24) == get32(p + 14) || !get32(p + 14)) return;
        std::vector<uint8_t> r(p, p + 8);
        r[7] = 2;
        r.insert(r.end(), OTHER, OTHER + 6); r.insert(r.end(), p + 24, p + 28);
        r.insert(r.end(), p + 8, p + 18);
        deliver(0x806, r);
        return;
    }
    if (type != 0x800) return;
    const size_t head = size_t(p[0] & 15) * 4, all = size_t(p[2] << 8 | p[3]);
    if (head < 20 || all < head || all > n) return;
    if (p[9] == 17 && all >= head + 8 && p[head + 2] == 0 && p[head + 3] == 67) { if (state == UP) dhcp(p + head + 8, all - head - 8); return; }
    if (state != UP || (get32(p + 16) == ~0u)) return;
    send(IP, std::vector<uint8_t>(p, p + all));
    flush();
}

// The addresses that PPP gave us, for a program that asks for them the usual way.
void NetCard::dhcp(const uint8_t* p, size_t n) {
    if (n < 240 || p[0] != 1 || get32(p + 236) != 0x63825363) return;
    int kind = 0;
    for (size_t i = 240; i + 1 < n && p[i] != 255; i += p[i] ? 2u + p[i + 1] : 1) if (p[i] == 53 && i + 2 < n) kind = p[i + 2];
    if (kind != 1 && kind != 3) return;
    const uint32_t from = other ? other : 0x0A000001;
    std::vector<uint8_t> d{2, 1, 6, 0};
    d.insert(d.end(), p + 4, p + 8);
    put32(d, 0); put32(d, 0); put32(d, address); put32(d, from); put32(d, 0);
    d.insert(d.end(), p + 28, p + 44);
    d.resize(236);
    put32(d, 0x63825363);
    auto option = [&](int o, uint32_t v) { d.push_back(uint8_t(o)); d.push_back(4); put32(d, v); };
    d.push_back(53); d.push_back(1); d.push_back(kind == 1 ? 2 : 5);
    option(54, from); option(51, 86400); option(1, 0xFFFFFF00); option(3, from);
    option(6, names[0] ? names[0] : names[1] ? names[1] : 0x01010101);
    d.push_back(255);
    if (d.size() < 300) d.resize(300);
    std::vector<uint8_t> b{0x45, 0};
    put16(b, uint32_t(28 + d.size())); put32(b, 0); b.push_back(64); b.push_back(17); put16(b, 0); put32(b, from); put32(b, ~0u);
    uint32_t s = 0;
    for (size_t i = 0; i < 20; i += 2) s += uint32_t(b[i] << 8 | b[i + 1]);
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    b[10] = uint8_t(~s >> 8); b[11] = uint8_t(~s);
    put16(b, 67); put16(b, 68); put16(b, uint32_t(8 + d.size())); put16(b, 0);
    b.insert(b.end(), d.begin(), d.end());
    deliver(0x800, b, true);
}
