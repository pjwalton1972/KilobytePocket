// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tunnel.h"
#include "monocypher/monocypher.h"
#include "random.h"
#include <cstring>

namespace {
uint8_t* bytes(std::string& s) { return reinterpret_cast<uint8_t*>(s.data()); }
const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }
std::string text(const uint8_t* p, size_t n) { return {reinterpret_cast<const char*>(p), n}; }

std::string hmac(const std::string& key, const std::string& s) {
    std::string a(64, 0x36), b(64, 0x5C);
    for (size_t i = 0; i < key.size(); i++) { a[i] ^= key[i]; b[i] ^= key[i]; }
    return sha256(b + sha256(a + s));
}
// Noise's HKDF, with up to three results.
void derive(const uint8_t ck[32], const std::string& in, std::string& a, std::string& b, std::string* c = nullptr) {
    const std::string t = hmac(text(ck, 32), in);
    a = hmac(t, "\x01");
    b = hmac(t, a + "\x02");
    if (c) *c = hmac(t, b + "\x03");
}
void lock(uint8_t* o, uint8_t mac[16], const uint8_t key[32], uint64_t n, const uint8_t* ad, size_t adSize, const uint8_t* p, size_t size) {
    uint8_t nonce[12] = {};
    for (int i = 0; i < 8; i++) nonce[4 + i] = uint8_t(n >> i * 8);
    crypto_aead_ctx c;
    crypto_aead_init_ietf(&c, key, nonce);
    crypto_aead_write(&c, o, mac, ad, adSize, p, size);
    crypto_wipe(&c, sizeof c);
}
bool unlock(uint8_t* o, const uint8_t mac[16], const uint8_t key[32], uint64_t n, const uint8_t* ad, size_t adSize, const uint8_t* p, size_t size) {
    uint8_t nonce[12] = {};
    for (int i = 0; i < 8; i++) nonce[4 + i] = uint8_t(n >> i * 8);
    crypto_aead_ctx c;
    crypto_aead_init_ietf(&c, key, nonce);
    const bool good = crypto_aead_read(&c, o, mac, ad, adSize, p, size) == 0;
    crypto_wipe(&c, sizeof c);
    return good;
}
}

Pass pairing(const std::string& code) {
    std::string s;
    for (char c : code) {
        if (c >= 'a' && c <= 'z') c = char(c - 32);
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z' && c != 'U')) s += c;
        else if (c != ' ' && c != '-' && c != '.') return {};
    }
    if (s.size() != 12) return {};
    return {std::string("pairing", 8), sha256("Kilobyte Pocket pairing " + s)};
}

void Tunnel::forget() { crypto_wipe(ck, 32); crypto_wipe(k, 32); crypto_wipe(secret, 32); crypto_wipe(out, 32); crypto_wipe(in, 32); crypto_wipe(made.key.data(), made.key.size()); made = {}; on = false; sent = had = 0; }

void Tunnel::mix(const std::string& s) { const std::string r = sha256(text(h, 32) + s); memcpy(h, r.data(), 32); }
void Tunnel::mixKey(const uint8_t* p) { std::string a, b; derive(ck, text(p, 32), a, b); memcpy(ck, a.data(), 32); memcpy(k, b.data(), 32); }
void Tunnel::mixSecret(const std::string& s) { std::string a, b, c; derive(ck, s, a, b, &c); memcpy(ck, a.data(), 32); mix(b); memcpy(k, c.data(), 32); }
void Tunnel::begin(const std::string& id) {
    forget();
    const std::string r = sha256("Noise_NNpsk0_25519_ChaChaPoly_SHA256");
    memcpy(h, r.data(), 32); memcpy(ck, r.data(), 32);
    mix("POCKET2" + id);
}
// Every time there's something to prove, the key's a new one, so it's always number 0.
std::string Tunnel::tag() { std::string t(16, 0); lock(nullptr, bytes(t), k, 0, h, 32, nullptr, 0); mix(t); return t; }
bool Tunnel::tagIs(const std::string& s) { if (!unlock(nullptr, bytes(s), k, 0, h, 32, nullptr, 0)) return false; mix(s); return true; }
void Tunnel::split(bool first) {
    std::string a, b, c, d;
    derive(ck, "", a, b);
    memcpy(first ? out : in, a.data(), 32); memcpy(first ? in : out, b.data(), 32);
    derive(ck, "Kilobyte Pocket's own", c, d);
    made = {d.substr(0, 8), c};
    crypto_wipe(ck, 32); crypto_wipe(k, 32); crypto_wipe(secret, 32);
    on = true;
}

std::string Tunnel::start(const Pass& p, const uint8_t fresh[32]) {
    if (p.id.size() != 8 || p.key.size() != 32) return "";
    begin(p.id);
    memcpy(secret, fresh, 32);
    std::string e(32, 0);
    crypto_x25519_public_key(bytes(e), secret);
    mixSecret(p.key);
    mix(e); mixKey(bytes(e));
    return p.id + e + tag();
}

bool Tunnel::finish(const std::string& r) {
    if (on || r.size() != 48) return false;
    // One that's wrong changes nothing: the right one may be behind it.
    uint8_t h0[32], ck0[32], k0[32], shared[32];
    memcpy(h0, h, 32); memcpy(ck0, ck, 32); memcpy(k0, k, 32);
    const std::string e = r.substr(0, 32);
    mix(e); mixKey(bytes(e));
    crypto_x25519(shared, secret, bytes(e));
    mixKey(shared);
    crypto_wipe(shared, 32);
    if (!tagIs(r.substr(32))) { memcpy(h, h0, 32); memcpy(ck, ck0, 32); memcpy(k, k0, 32); return false; }
    split(true);
    return true;
}

std::string Tunnel::answer(const std::string& s, const std::string& key, const uint8_t fresh[32]) {
    if (s.size() != 56) return "";
    begin(s.substr(0, 8));
    const std::string theirs = s.substr(8, 32);
    mixSecret(key);
    mix(theirs); mixKey(bytes(theirs));
    if (!tagIs(s.substr(40))) return "";
    memcpy(secret, fresh, 32);
    std::string e(32, 0);
    crypto_x25519_public_key(bytes(e), secret);
    mix(e); mixKey(bytes(e));
    uint8_t shared[32];
    crypto_x25519(shared, secret, bytes(theirs));
    mixKey(shared);
    crypto_wipe(shared, 32);
    e += tag();
    split(false);
    return e;
}

std::string Tunnel::seal(const std::string& s) {
    std::string o(4 + s.size() + 16, 0);
    const uint32_t n = sent++;
    for (int i = 0; i < 4; i++) o[size_t(i)] = char(n >> i * 8);
    lock(bytes(o) + 4, bytes(o) + 4 + s.size(), out, n, nullptr, 0, bytes(s), s.size());
    return o;
}
bool Tunnel::open(const std::string& s, std::string& o) {
    if (!on || s.size() < 20) return false;
    uint32_t n = 0;
    for (size_t i = 0; i < 4; i++) n |= uint32_t(uint8_t(s[i])) << i * 8;
    if (n < had || n == ~0u) return false;
    o.resize(s.size() - 20);
    if (!unlock(bytes(o), bytes(s) + s.size() - 16, in, n, nullptr, 0, bytes(s) + 4, o.size())) return false;
    had = n + 1;
    return true;
}
