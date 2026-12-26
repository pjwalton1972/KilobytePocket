// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Gets a WiFi modem on the serial port to call somewhere: it finds the modem, whatever speed that's at, and dials.
#pragma once
#include <cstdint>
#include <string>

class Call {
public:
    enum Step { NOTHING, SAID, THROUGH, FAILED };    // SAID: how it's going is in text. FAILED: so is why, and the port's off
    std::string text;
    void to(const std::string& number, const std::string& who);      // host:port, and what to call it: "the web server"
    Step poll();                                     // often, until it's through or it's failed
    void hangUp();
    bool on() const { return state != OFF; }
    bool through() const { return state == ONLINE; }
    const std::string& number() const { return called; }
    // Looks for what the modem says when the other end goes, in what comes from it. True if that's it.
    bool gone(uint8_t b);

private:
    enum State { OFF, WAKING, HELLO, SPEEDS, DIALLING, ONLINE } state = OFF;
    std::string called, who, heard;
    bool asked = false, faster = false;
    int tries = 0;
    uint32_t at = 0;
    void say(const std::string& s);
    void enter(State s);
    Step failed(const std::string& s) { text = s; hangUp(); return FAILED; }
};
