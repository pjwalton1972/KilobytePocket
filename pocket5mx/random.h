// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SHA-256, and numbers that no one can guess. A 5mx has nothing that makes those, so they come from when keys are
// pressed and let go, exactly where the pen goes, and from what's kept on the card of last time's.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

class Sha256 {
public:
    Sha256();
    void add(const void* p, size_t n);
    void add(std::string_view s) { add(s.data(), s.size()); }
    std::string done();                              // 32 bytes
private:
    uint32_t h[8]; uint8_t block[64]; uint64_t total = 0;
    void turn(const uint8_t* p);
};
std::string sha256(std::string_view s);

namespace rnd {
// Something has happened. "worth": whether it was a person's doing, and so can't be guessed.
void stir(uint32_t a, uint32_t b, bool worth);
void stir(std::string_view s);                       // last time's: worth nothing by itself here
bool ready();                                        // enough has happened
int percent();
void enough();                                       // last time's had enough in it
void bytes(uint8_t* p, size_t n);
std::string forNextTime();                           // to be kept on the card, and used once
}
