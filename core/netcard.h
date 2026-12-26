// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What DOS programs take for an Ethernet card. There's no Ethernet: when a program starts to use it, it dials the
// internet with the modem on the serial port (777, as WiFi modems like it) and sends the packets that way. It answers for
// itself what only a real network would have: "who has this address?", and DHCP, with what the other end gave us.
#pragma once
#include "pppline.h"
#include "serial.h"
#include <string>

class NetCard : private PppLine {
public:
    static constexpr uint8_t ME[6] = {0x02, 'P', 'o', 'c', 'k', 1}, OTHER[6] = {0x02, 'P', 'o', 'c', 'k', 2};
    void plug(SerialPlug* p) { hangUp(); cable = p; }
    void use(bool yes);                              // whether any program wants it
    void hangUp();
    bool active() const { return state != OFF; }
    bool up() const { return state == UP; }
    void poll(int64_t milliseconds);
    void sendFrame(const uint8_t* p, size_t n);      // Ethernet's, from the computer
    const std::vector<uint8_t>* waiting() const { return frames.empty() ? nullptr : &frames.front(); }
    void taken() { frames.pop_front(); }

private:
    enum { OFF, WAKING, HELLO, DIALLING, LINK, UP, RESTING } state = OFF;
    SerialPlug* cable = nullptr;
    std::string heard;
    std::deque<std::vector<uint8_t>> frames;
    bool wanted = false, lcpMine = false, lcpIts = false, ipMine = false;
    int64_t now = 0, at = 0, idle = 0;
    int tries = 0;
    uint8_t id = 1;
    uint32_t address = 0, other = 0, names[2] = {};
    bool askNames = true;
    void enter(int s);
    void say(const char* s);
    void flush();
    void ask();
    void packet(int protocol, const uint8_t* p, size_t n) override;
    void deliver(int type, const std::vector<uint8_t>& body, bool everyone = false);
    void dhcp(const uint8_t* p, size_t n);
};
