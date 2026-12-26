// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "random.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }
}

Sha256::Sha256() : h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}

void Sha256::turn(const uint8_t* p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        const uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        const uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + a; v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}

void Sha256::add(const void* from, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(from);
    while (n) {
        const size_t at = size_t(total & 63), k = std::min(n, 64 - at);
        memcpy(block + at, p, k);
        total += k; p += k; n -= k;
        if (at + k == 64) turn(block);
    }
}

std::string Sha256::done() {
    const uint64_t bits = total * 8;
    const uint8_t one = 0x80, zero = 0;
    add(&one, 1);
    while ((total & 63) != 56) add(&zero, 1);
    uint8_t n[8];
    for (int i = 0; i < 8; i++) n[i] = uint8_t(bits >> (56 - i * 8));
    add(n, 8);
    std::string s;
    for (uint32_t x : h) for (int i = 24; i >= 0; i -= 8) s += char(x >> i);
    return s;
}
std::string sha256(std::string_view s) { Sha256 h; h.add(s); return h.done(); }

namespace rnd {
namespace {
uint8_t pool[32];
uint32_t turns = 0;
int happened = 0;
constexpr int NEEDED = 64;                           // presses and pen marks, at some four or more bits each
void mix(std::string_view label, const void* p, size_t n) {
    Sha256 h;
    h.add(label); h.add(pool, sizeof pool); h.add(&turns, sizeof turns); h.add(p, n);
    turns++;
    const std::string s = h.done();
    memcpy(pool, s.data(), sizeof pool);
}
}
void stir(uint32_t a, uint32_t b, bool worth) { const uint32_t v[2] = {a, b}; mix("stir", v, sizeof v); if (worth && happened < NEEDED) happened++; }
void stir(std::string_view s) { mix("seed", s.data(), s.size()); }
bool ready() { return happened >= NEEDED; }
int percent() { return happened * 100 / NEEDED; }
void enough() { happened = NEEDED; }
void bytes(uint8_t* p, size_t n) {
    while (n) {
        Sha256 h;
        h.add("give"); h.add(pool, sizeof pool); h.add(&turns, sizeof turns);
        const std::string s = h.done();
        turns++;
        const size_t k = std::min<size_t>(n, 32);
        memcpy(p, s.data(), k);
        p += k; n -= k;
    }
    mix("gone", nullptr, 0);                         // so that what was given can't be worked out from what's left
}
std::string forNextTime() { std::string s(32, 0); bytes(reinterpret_cast<uint8_t*>(s.data()), 32); return s; }
}
