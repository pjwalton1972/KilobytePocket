// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Gets a WiFi modem on the serial port to call somewhere: it finds the modem, whatever speed that's at, and dials. There are
// three families of them: the WiRSa, The Old Net's and others that began as the same program (AT$SSID=), Zimodem (ATW), and
// some newer ones (AT+IPR=).
#pragma once
#include <cstdint>
#include <string>

class Call {
public:
    enum Step { NOTHING, SAID, THROUGH, FAILED, DONE };      // SAID: how it's going is in text. FAILED: so is why, and the port's off
    std::string text;
    void to(const std::string& number, const std::string& who);      // host:port, and what to call it: "the web server"
    // Tells the modem which WiFi network to join, and to remember it. It ends with DONE and what to say, or FAILED.
    void join(const std::string& network, const std::string& password);
    ~Call() { forget(); }
    Step poll();                                     // often, until it's through or it's failed
    void hangUp();
    bool on() const { return state != OFF; }
    bool through() const { return state == ONLINE; }
    const std::string& number() const { return called; }
    // Looks for what the modem says when the other end goes, in what comes from it. True if that's it.
    bool gone(uint8_t b);
    bool cable() const { return wired; }

private:
    enum State { OFF, WAKING, HELLO, SPEEDS, CHANGING, PLAIN, DIALLING, JOINING, ONLINE } state = OFF;
    std::string called, who, heard;
    std::string network, password;                   // when it's to join one
    bool wired = false;                              // "cable" was the number, so there is no modem
    bool asked = false, faster = false, quoted = false, joined = false;
    int tries = 0, part = 0;
    uint32_t at = 0;
    void say(const std::string& s);
    void enter(State s);
    void start();
    void dial();
    void forget();
    Step joining();
    Step failed(const std::string& s) { text = s; hangUp(); return FAILED; }
    Step done(const std::string& s) { text = s; hangUp(); return DONE; }
};
