// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// PPP's packets, as they go down a serial line: marked, checked, and with what might upset it hidden.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

class PppLine {
public:
    virtual ~PppLine() = default;
    void take(uint8_t b);                            // from the line
    bool ready() const { return !out.empty(); }
    uint8_t give() { const uint8_t b = out.front(); out.pop_front(); return b; }

protected:
    enum { LCP = 0xC021, IPCP = 0x8021, PAP = 0xC023, IP = 0x0021 };
    enum { REQUEST = 1, AGREE, SUGGEST, REJECT, GOODBYE, GOODBYE_TOO, BAD_CODE, BAD_PROTOCOL, ECHO, ECHOED };
    std::vector<uint8_t> in;
    std::deque<uint8_t> out;
    bool escaped = false;
    uint32_t map = ~0u;                              // which control characters it needs hidden
    bool shortProtocol = false, shortAddress = false;
    virtual void packet(int protocol, const uint8_t* p, size_t n) = 0;
    void send(int protocol, const std::vector<uint8_t>& body);
    void control(int protocol, int code, int number, const std::vector<uint8_t>& body);

private:
    void frame();
};
