// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// PPP: how a computer sends internet packets down a serial line. This is the internet provider's end.
#pragma once
#include "internet.h"

class Ppp {
public:
    void take(uint8_t b);                            // from the computer
    void poll(uint64_t milliseconds);
    bool ready() const { return !out.empty(); }
    uint8_t give() { const uint8_t b = out.front(); out.pop_front(); return b; }
    bool finished() const { return over && out.empty(); }    // it has said goodbye
    bool open() const { return ipOpen; }

private:
    enum { LCP = 0xC021, IPCP = 0x8021, PAP = 0xC023, IP = 0x0021 };
    std::vector<uint8_t> in;
    std::deque<uint8_t> out;
    bool escaped = false, over = false, ipOpen = false;
    bool lcpMine = false, lcpIts = false, ipMine = false, ipIts = false;
    uint32_t map = ~0u, mapSoon = ~0u;               // which control characters it needs hidden
    bool shortProtocol = false, shortAddress = false, shortProtocolSoon = false, shortAddressSoon = false;
    uint8_t id = 1;
    uint64_t now = 0, asked = 0;
    int asks = 0;
    Internet net;
    void frame();
    void send(int protocol, const std::vector<uint8_t>& body);
    void control(int protocol, int code, int number, const std::vector<uint8_t>& body);
    void ask(int protocol);
    void negotiate(int protocol, const uint8_t* p, size_t n);
};
