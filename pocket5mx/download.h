// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Files that the web server sends, on their way to the card.
#pragma once
#include <cstdint>
#include <string>
class Fat;

class Download {
public:
    explicit Download(Fat& f) : card(f) {}
    bool on = false;
    std::string name, folder;                        // where it's going
    int number = 0, count = 0;
    std::string why;                                 // it isn't going to work
    // F and B, as Link has them. False if it's failed. makeRoom: lets something go from memory, and is false if there's nothing.
    bool begin(const std::string& m, bool (*makeRoom)(void*) = nullptr, void* of = nullptr);
    bool more(const std::string& m);
    std::string progress() const;
    void stop() { on = false; data = std::string(); }
private:
    Fat& card;
    std::string data;
    uint32_t size = 0, check = 0, got = 0;
    bool finish();
    bool failed(const std::string& s) { why = s; stop(); return false; }
};
