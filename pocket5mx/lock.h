// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Files with a password, locked the way that Word and Excel lock theirs, so that those can open them too and we can open those.
#pragma once
#include <cstdint>
#include <string>

struct Lock {
    std::string password;                            // "" when there isn't one
    uint8_t key[16] = {};                            // worked out from it once, as that's meant to take a while
    std::string about;                               // what goes in the file for whoever tries a password
    bool ready = false;
    void forget() { *this = Lock(); }
};
namespace locks {
bool locked(const std::string& file);                // it might only be an older Word's
extern void (*progress)(int percent);                // called while it's working a key out
// What's inside, with the password that's in l. Why not, or nullptr.
const char* open(const std::string& file, Lock& l, std::string& inside);
// Locks it. random: fills some bytes with what can't be guessed.
std::string shut(const std::string& inside, Lock& l, void (*random)(uint8_t*, size_t));
}
