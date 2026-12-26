// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What passes between Web and the web server, so that no one else can read it, change it or pretend to be either of them.
// It's Noise_NNpsk0_25519_ChaChaPoly_SHA256 (noiseprotocol.org), and the secret that both have already is this Psion's own,
// or a pairing code the first time. server/pocketweb.py has the other half.
#pragma once
#include <cstdint>
#include <string>

struct Pass { std::string id, key; };                // 8 bytes that say which Psion it is, and 32 that prove it
Pass pairing(const std::string& code);               // the one for a code, however it was typed. Its id is empty if it isn't one

class Tunnel {
public:
    ~Tunnel() { forget(); }
    void forget();
    std::string start(const Pass& p, const uint8_t fresh[32]);              // what to send first. fresh: numbers that no one can guess
    bool finish(const std::string& reply);                                  // the other end has the same secret, and it's ready
    std::string answer(const std::string& start, const std::string& key, const uint8_t fresh[32]);     // the other end's part: "" if it isn't who it says
    bool ready() const { return on; }
    std::string seal(const std::string& s);
    bool open(const std::string& s, std::string& out);                      // false if it isn't right, or it's come before
    Pass own() const { return made; }                                       // what pairing made, to be kept for next time

private:
    uint8_t h[32], ck[32], k[32], secret[32], out[32], in[32];
    uint32_t sent = 0, had = 0;
    bool on = false;
    Pass made;
    void begin(const std::string& id);
    void mix(const std::string& s);
    void mixKey(const uint8_t* p);
    void mixSecret(const std::string& s);
    std::string tag();
    bool tagIs(const std::string& s);
    void split(bool first);
};
