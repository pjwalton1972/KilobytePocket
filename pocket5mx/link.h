// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Calls the web server (server/pocketweb.py) with a WiFi modem on the serial port, and brings back what it sends. All of
// it's in small pieces with a check on each, so what the cable spoils is sent again.
#pragma once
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
    void ask(const std::string& server, const std::string& request);
    bool poll();                                     // call it whenever anything happens. True if there's a message
    bool take(Message& m);
    size_t waiting() const { return messages.size(); }
    bool busy() const { return want; }
    bool on() const { return state != OFF; }
    void close();                                    // the port goes off, which it does by itself 20 seconds after it's done

private:
    enum State { OFF, WAKING, HELLO, SPEEDS, DIALLING, ONLINE } state = OFF;
    std::string server, called, request, heard;
    std::vector<Message> messages;
    std::string coming;                              // a message, so far
    std::vector<uint8_t> piece;
    bool want = false, hidden = false, asked = false, gone = false, faster = false, held = false;
    uint8_t number = 0;
    uint16_t next = 0;
    int tries = 0;
    uint32_t again = 0;
    uint32_t at = 0;                                 // when it last got anywhere, in ticks
    void trouble(const std::string& s);
    void say(const char* s);
    void enter(State s);
    void frame(char kind, uint16_t index, const std::string& data);
    void piecesDone();
    void missed();
    void hear(uint8_t b);
};
