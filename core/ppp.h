// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// PPP: how a computer sends internet packets down a serial line. This is the internet provider's end.
#pragma once
#include "internet.h"
#include "pppline.h"

class Ppp : public PppLine {
public:
    void poll(uint64_t milliseconds);
    bool finished() const { return over && out.empty(); }    // it has said goodbye
    bool open() const { return ipOpen; }

private:
    bool over = false, ipOpen = false;
    bool lcpMine = false, lcpIts = false, ipMine = false, ipIts = false;
    uint32_t mapSoon = ~0u;
    bool shortProtocolSoon = false, shortAddressSoon = false;
    uint8_t id = 1;
    uint64_t now = 0, asked = 0;
    int asks = 0;
    Internet net;
    void packet(int protocol, const uint8_t* p, size_t n) override;
    void ask(int protocol);
    void negotiate(int protocol, const uint8_t* p, size_t n);
};
