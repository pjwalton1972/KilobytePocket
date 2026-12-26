// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A PC's serial port: a 16550A. What's received waits outside until the program has room for it, so nothing is lost
// however slow the program is.
#pragma once
#include "serial.h"
#include <cstdint>

class Uart {
public:
    static constexpr int CLOCK = 1843200;
    explicit Uart(int cyclesPerSecond) : rate(cyclesPerSecond) {}
    void reset();
    void plug(SerialPlug* p) { cable = p; tell(); }
    uint8_t in(int r);
    void out(int r, uint8_t v);
    void poll(int64_t now);
    bool interrupt() const { return (mcr & 8) && source() != 1; }
    bool inUse() const { return mcr & 1; }           // a program has said that it's ready

private:
    SerialPlug* cable = nullptr;
    int rate;
    uint8_t ier = 0, lcr = 0, mcr = 0, msr = 0, scratch = 0, fcr = 0;
    uint16_t divisor = 96;
    uint8_t queue[16] = {}; int count = 0, from = 0;
    bool sent = false;                               // there's room to send, and that hasn't been mentioned
    int64_t now = 0, next = 0;
    uint8_t source() const;
    void lines();
    void tell();
    void receive(uint8_t b) { if (count < 16) queue[(from + count++) & 15] = b; }
};
