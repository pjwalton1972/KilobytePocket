// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Calls the web server (server/pocketweb.py) with a WiFi modem on the serial port, and brings back what it sends. All of
// it's in small pieces with a check on each, so what the cable spoils is sent again, and in a tunnel that no one else can see into.
#pragma once
#include "call.h"
#include "tunnel.h"
#include <cstdint>
#include <string>
#include <vector>

uint32_t crc32(const uint8_t* p, size_t n);
// Undoes zlib's "raw" packing. False if it's damaged, or not exactly this big.
bool inflate(const uint8_t* p, size_t n, uint8_t* out, size_t size);
// What the server packs: its size, its check and then that. False if it's damaged, or too big.
bool unpack(const std::string& s, size_t at, size_t most, std::string& out);

class Link {
public:
    struct Message { char kind; std::string data; };     // S: how it's going. P: a page. F: a file, and B: some of it. I: a picture. D: that's all. E: what went wrong
    // server can be several addresses with commas between, to be tried in turn: at home, say, and from elsewhere.
    void ask(const std::string& server, const Pass& pass, const std::string& request);
    Pass paired;                                     // what to be known by from now on, when a pairing code has worked. Whoever keeps it empties it
    bool poll();                                     // call it whenever anything happens. True if there's a message
    bool take(Message& m);
    size_t waiting() const { return messages.size(); }
    bool busy() const { return want; }
    bool on() const { return call.on(); }
    void close();                                    // the port goes off, which it does by itself 20 seconds after it's done

private:
    Call call;
    Tunnel tunnel;
    Pass pass;
    std::string request, knock;                      // knock: what the tunnel starts with
    std::vector<std::string> servers;
    size_t which = 0;                                // of those, and it's tried first the next time
    int left = 0;                                    // how many are still to be tried
    bool unknown = false;                            // one hung up on us: it's there, but we aren't on its list
    std::vector<Message> messages;
    std::string coming;                              // a message, so far
    std::vector<uint8_t> piece;
    bool want = false, hidden = false, asked = false, gone = false, held = false;
    uint8_t number = 0;
    uint16_t next = 0;
    int tries = 0;
    uint32_t again = 0;
    uint32_t at = 0;                                 // when it last got anywhere, in ticks
    void trouble(const std::string& s);
    void frame(char kind, uint16_t index, const std::string& data);
    void raw(const std::string& b);
    bool another();
    void dial();
    void piecesDone();
    void missed();
    void hear(uint8_t b);
};
