// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A "WiFi modem" plugged into an emulated computer's serial port. It understands a modem's AT commands, as the
// ones made for real old computers do. Dialling an address and a port, ATDT example.com:23, connects to it;
// dialling a number, usually 777, is an internet provider (PPP).
#pragma once
#include "ppp.h"
#include "serial.h"

class WifiModem : public SerialPlug {
public:
    WifiModem() = default;
    ~WifiModem() override;
    void frame(uint64_t milliseconds) override;
    void take(uint8_t b) override;
    bool ready() const override { return rts && (!out.empty() || (online && ppp && ppp->ready())); }
    uint8_t give() override;
    int lines() const override { return (toSend.size() < 8192 ? CTS : 0) | DSR | (carrier() ? DCD : 0); }
    void setLines(bool dtr, bool rts) override;
    bool carrier() const { return ppp || fd >= 0; }

private:
    enum Reply { OK = 0, CONNECT = 1, NO_CARRIER = 3, ERROR = 4, NO_ANSWER = 8 };
    std::string line, last;
    std::deque<uint8_t> out, toSend;
    bool echo = true, words = true, quiet = false, online = false, dtr = true, rts = true;
    int escape = 43, client = 0;
    uint32_t recent = 0;
    uint64_t now = 0, spoke = 0;                     // when it last sent anything
    int pluses = 0; uint64_t plusAt = 0;
    std::unique_ptr<Ppp> ppp;
    std::unique_ptr<Lookup> lookup;
    int fd = -1, dialling = -1;
    uint16_t port = 0;
    uint64_t dialled = 0;
    bool telnet = false, plain = false; int telnetStep = 0; uint8_t telnetVerb = 0;
    void say(const std::string& s);
    void reply(Reply r);
    void command(const std::string& s);
    void dial(std::string to);
    void hangUp();
    void toLine(uint8_t b);
};
