// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Messages to and from a computer that's running Kilobyte Pocket Link (link/), of any size, in order and none missing. It's the
// same on the cable and by way of a WiFi modem. They go in pieces, each sealed in the tunnel: 'm' is some of a message, 'M' the
// end of one, and 'a' says how far it's got.
#pragma once
#include "call.h"
#include "tunnel.h"
#include <cstdint>
#include <string>
#include <vector>

class Stream {
public:
    enum Step { NOTHING, SAID, THROUGH, LOST };      // SAID and LOST: why or how is in text
    std::string text;
    ~Stream() { close(); }
    void cable();                                    // waits there until someone answers
    void wifi(const std::string& number, const Pass& pass);
    Step poll();                                     // often
    bool on() const { return state != OFF; }
    bool through() const { return state == ONLINE; }
    bool room() const { return out.size() < WINDOW * 2; }                  // for more, without it piling up here
    void send(const std::string& message);
    bool take(std::string& message);
    bool sent() const { return out.empty(); }
    Pass own() const { return tunnel.own(); }        // to be known by from now on, if that's what's agreed
    void close();
private:
    static constexpr size_t WINDOW = 6, PIECE = 900, BIGGEST = 70000;
    enum State { OFF, CALLING, KNOCKING, ONLINE } state = OFF;
    Call call;
    Tunnel tunnel;
    Pass pass;
    bool wired = false, hidden = false, gone = false, owed = false;
    std::string knock, coming;
    std::vector<std::string> out, in;                // pieces to send, and messages that have come
    size_t going = 0;                                // how many of out are on their way
    uint16_t first = 0, next = 0;                    // out's first, and the one that's wanted
    int tries = 0;
    uint32_t at = 0, heard = 0, said = 0, again = 0; // in ticks
    std::vector<uint8_t> piece;
    void begin();
    void raw(const std::string& s);
    void seal(char kind, uint16_t n, const std::string& s = "");
    void hear(uint8_t b);
    void whole();
    Step lost(const std::string& why) { text = why; close(); return LOST; }
};
