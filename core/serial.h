// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What can be plugged into a serial port. The computer's side asks for a byte when it has room for one.
#pragma once
#include <cstdint>

struct SerialPlug {
    enum Lines { CTS = 1, DSR = 2, DCD = 4 };        // what it tells the computer
    virtual ~SerialPlug() = default;
    virtual void frame(uint64_t milliseconds) = 0;   // sixty times a second, with the time since anything
    virtual void take(uint8_t b) = 0;                // the computer has sent this
    virtual bool ready() const = 0;                  // there's a byte for the computer
    virtual uint8_t give() = 0;
    virtual int lines() const = 0;
    virtual void setLines(bool dtr, bool rts) = 0;   // what the computer tells it
    virtual void setBaud(uint32_t) {}
};
