// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// As in [MS-OFFCRYPTO] and [MS-CFB]. What's written is their "standard" kind, AES with 128 bits. What's read is that and the newer
// "agile" kind.
#include "lock.h"
#include "ui.h"
#include "zip.h"
#include "monocypher/monocypher-ed25519.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace locks {
static void nothing(int) {}
void (*progress)(int) = nothing;
namespace {
// ------------------------------------------------------------ SHA-1

struct Sha1 {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint8_t held[64];
    uint64_t total = 0;
    static uint32_t rol(uint32_t x, int n) { return x << n | x >> (32 - n); }
    void turn(const uint8_t* p) {
        uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        // (Five at a time, so that nothing has to be moved along.)
#define NEXT(i) (i < 16 ? w[i] : (w[(i) & 15] = rol(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[(i) & 15], 1)))
#define FIVE(F, K, i) e += rol(a, 5) + F(b, c, d) + K + NEXT(i); b = rol(b, 30); d += rol(e, 5) + F(a, b, c) + K + NEXT(i + 1); a = rol(a, 30); c += rol(d, 5) + F(e, a, b) + K + NEXT(i + 2); e = rol(e, 30); \
        b += rol(c, 5) + F(d, e, a) + K + NEXT(i + 3); d = rol(d, 30); a += rol(b, 5) + F(c, d, e) + K + NEXT(i + 4); c = rol(c, 30);
#define PICK(x, y, z) (z ^ (x & (y ^ z)))
#define ODD(x, y, z) (x ^ y ^ z)
#define MOST(x, y, z) ((x & y) | (z & (x | y)))
        FIVE(PICK, 0x5A827999, 0) FIVE(PICK, 0x5A827999, 5) FIVE(PICK, 0x5A827999, 10) FIVE(PICK, 0x5A827999, 15)
        FIVE(ODD, 0x6ED9EBA1, 20) FIVE(ODD, 0x6ED9EBA1, 25) FIVE(ODD, 0x6ED9EBA1, 30) FIVE(ODD, 0x6ED9EBA1, 35)
        FIVE(MOST, 0x8F1BBCDC, 40) FIVE(MOST, 0x8F1BBCDC, 45) FIVE(MOST, 0x8F1BBCDC, 50) FIVE(MOST, 0x8F1BBCDC, 55)
        FIVE(ODD, 0xCA62C1D6, 60) FIVE(ODD, 0xCA62C1D6, 65) FIVE(ODD, 0xCA62C1D6, 70) FIVE(ODD, 0xCA62C1D6, 75)
#undef NEXT
#undef FIVE
#undef PICK
#undef ODD
#undef MOST
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    void add(const void* from, size_t n) {
        const uint8_t* p = static_cast<const uint8_t*>(from);
        while (n) { const size_t at = size_t(total & 63), k = std::min(n, 64 - at); memcpy(held + at, p, k); total += k; p += k; n -= k; if (!(total & 63)) turn(held); }
    }
    void done(uint8_t* out) {
        const uint64_t bits = total * 8;
        uint8_t b = 0x80;
        add(&b, 1); b = 0;
        while ((total & 63) != 56) add(&b, 1);
        uint8_t l[8];
        for (int i = 0; i < 8; i++) l[i] = uint8_t(bits >> (56 - i * 8));
        add(l, 8);
        for (int i = 0; i < 20; i++) out[i] = uint8_t(h[i / 4] >> (24 - i % 4 * 8));
    }
};
struct Hash {                                        // either of the ones that they use
    bool big;
    size_t size() const { return big ? 64 : 20; }
    void of(const void* a, size_t n, const void* b, size_t m, uint8_t* out) const {
        if (big) { crypto_sha512_ctx c; crypto_sha512_init(&c); crypto_sha512_update(&c, static_cast<const uint8_t*>(a), n); crypto_sha512_update(&c, static_cast<const uint8_t*>(b), m); crypto_sha512_final(&c, out); return; }
        Sha1 s; s.add(a, n); s.add(b, m); s.done(out);
    }
};

// ------------------------------------------------------------ AES

struct Aes {
    static inline uint8_t box[256], unbox[256];
    static inline uint32_t forth[256], back[256];
    uint32_t key[60], unkey[60];
    int rounds;
    static uint8_t twice(uint8_t x) { return uint8_t(x << 1 ^ (x & 128 ? 0x1B : 0)); }
    static uint8_t times(uint8_t a, uint8_t b) { uint8_t r = 0; for (; b; b >>= 1, a = twice(a)) if (b & 1) r ^= a; return r; }
    static uint32_t rol(uint32_t x, int n) { return n ? x << n | x >> (32 - n) : x; }
    static void tables() {
        if (box[0]) return;
        uint8_t p = 1, q = 1;
        do {                                         // p goes through everything, and q is what undoes it
            p = uint8_t(p ^ twice(p));
            q ^= uint8_t(q << 1); q ^= uint8_t(q << 2); q ^= uint8_t(q << 4); if (q & 128) q ^= 9;
            auto r = [&](int n) { return uint8_t(q << n | q >> (8 - n)); };
            box[p] = uint8_t(q ^ r(1) ^ r(2) ^ r(3) ^ r(4) ^ 0x63);
        } while (p != 1);
        box[0] = 0x63;
        for (int i = 0; i < 256; i++) unbox[box[i]] = uint8_t(i);
        for (int i = 0; i < 256; i++) {
            const uint8_t s = box[i], u = unbox[i];
            forth[i] = uint32_t(twice(s)) | uint32_t(s) << 8 | uint32_t(s) << 16 | uint32_t(uint8_t(twice(s) ^ s)) << 24;
            back[i] = uint32_t(times(u, 14)) | uint32_t(times(u, 9)) << 8 | uint32_t(times(u, 13)) << 16 | uint32_t(times(u, 11)) << 24;
        }
    }
    static uint32_t get(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
    static void put(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (i * 8)); }
    Aes(const uint8_t* k, int bytes) {
        tables();
        const int n = bytes / 4;
        rounds = n + 6;
        for (int i = 0; i < n; i++) key[i] = get(k + i * 4);
        uint8_t r = 1;
        auto sub = [](uint32_t v) { return uint32_t(box[v & 255]) | uint32_t(box[v >> 8 & 255]) << 8 | uint32_t(box[v >> 16 & 255]) << 16 | uint32_t(box[v >> 24]) << 24; };
        for (int i = n; i < rounds * 4 + 4; i++) {
            uint32_t t = key[i - 1];
            if (i % n == 0) { t = sub(rol(t, 24)) ^ r; r = twice(r); } else if (n > 6 && i % n == 4) t = sub(t);
            key[i] = key[i - n] ^ t;
        }
        for (int i = 0; i <= rounds; i++) for (int j = 0; j < 4; j++) {
            const uint32_t v = key[(rounds - i) * 4 + j];
            unkey[i * 4 + j] = !i || i == rounds ? v : back[box[v & 255]] ^ rol(back[box[v >> 8 & 255]], 8) ^ rol(back[box[v >> 16 & 255]], 16) ^ rol(back[box[v >> 24]], 24);
        }
    }
    void block(uint8_t* b, bool lock) const {
        const uint32_t *k = lock ? key : unkey, *t = lock ? forth : back;
        const uint8_t* s = lock ? box : unbox;
        const int d = lock ? 1 : 3;                  // which way the rows go round
        uint32_t v[4], n[4];
        for (int i = 0; i < 4; i++) v[i] = get(b + i * 4) ^ k[i];
        for (int r = 1; r < rounds; r++) {
            for (int i = 0; i < 4; i++) n[i] = t[v[i] & 255] ^ rol(t[v[(i + d) & 3] >> 8 & 255], 8) ^ rol(t[v[(i + 2) & 3] >> 16 & 255], 16) ^ rol(t[v[(i + d * 3) & 3] >> 24], 24) ^ k[r * 4 + i];
            memcpy(v, n, sizeof v);
        }
        for (int i = 0; i < 4; i++) put(b + i * 4, (uint32_t(s[v[i] & 255]) | uint32_t(s[v[(i + d) & 3] >> 8 & 255]) << 8 | uint32_t(s[v[(i + 2) & 3] >> 16 & 255]) << 16 | uint32_t(s[v[(i + d * 3) & 3] >> 24]) << 24) ^ k[rounds * 4 + i]);
    }
    void unchain(uint8_t* p, size_t n, const uint8_t* iv) const {          // CBC
        uint8_t was[16], now[16];
        memcpy(was, iv, 16);
        for (; n >= 16; n -= 16, p += 16) { memcpy(now, p, 16); block(p, false); for (int i = 0; i < 16; i++) p[i] ^= was[i]; memcpy(was, now, 16); }
    }
};

// ------------------------------------------------------------ the file that it's all in, which is like a small disk

uint32_t get16(const std::string& s, size_t i) { return i + 2 <= s.size() ? uint32_t(uint8_t(s[i]) | uint8_t(s[i + 1]) << 8) : 0; }
uint32_t get32(const std::string& s, size_t i) { return get16(s, i) | get16(s, i + 2) << 16; }
void put16(std::string& s, uint32_t v) { s += char(v); s += char(v >> 8); }
void put32(std::string& s, uint32_t v) { put16(s, v); put16(s, v >> 16); }

struct Disk {
    const std::string& f;
    size_t sector = 512, small = 64;
    std::vector<uint32_t> fat, smallFat;
    std::string root;                                // what the little files are in

    std::string chain(uint32_t at, size_t most) const {
        std::string o;
        for (size_t n = 0; at < fat.size() && n <= fat.size() && o.size() < most; n++) { const size_t i = (size_t(at) + 1) * sector; if (i + sector > f.size()) { o.append(f, std::min(i, f.size()), sector); break; } o.append(f, i, sector); at = fat[at]; }
        return o;
    }
    bool read(const char* name, std::string& out) const {
        // Every entry's looked at: names like these aren't in it twice.
        const std::string list = chain(get32(f, 48), 200000);
        for (size_t i = 0; i + 128 <= list.size(); i += 128) {
            const size_t n = strlen(name);
            if (get16(list, i + 64) != n * 2 + 2 || list[i + 66] != 2) continue;
            bool same = true;
            for (size_t k = 0; k < n; k++) same &= list[i + k * 2] == name[k] && !list[i + k * 2 + 1];
            if (!same) continue;
            const uint32_t at = get32(list, i + 116);
            const size_t size = get32(list, i + 120);
            if (size > f.size()) return false;
            if (size >= 4096) out = chain(at, size);
            else { out.clear(); uint32_t k = at; for (size_t m = 0; k < smallFat.size() && m < 70 && out.size() < size; m++) { if ((size_t(k) + 1) * small > root.size()) break; out.append(root, k * small, small); k = smallFat[k]; } }
            if (out.size() < size) return false;
            out.resize(size);
            return true;
        }
        return false;
    }
    bool open() {
        if (f.size() < 1536) return false;
        const uint32_t shift = get16(f, 30);
        if (shift != 9 && shift != 12) return false;
        sector = size_t(1) << shift;
        const uint32_t many = get32(f, 44);
        if (many > 109 || many * sector > f.size()) return false;    // (more than that's in more than 7 MB)
        for (uint32_t i = 0; i < many; i++) { const size_t at = (size_t(get32(f, 76 + i * 4)) + 1) * sector; if (at + sector > f.size()) return false; for (size_t k = 0; k < sector; k += 4) fat.push_back(get32(f, at + k)); }
        const std::string s = chain(get32(f, 60), 100000), list = chain(get32(f, 48), sector);
        for (size_t k = 0; k + 4 <= s.size(); k += 4) smallFat.push_back(get32(s, k));
        if (list.size() < 128) return false;
        root = chain(get32(list, 116), 200000);
        return true;
    }
};

struct Entry { const char* name; int kind; std::string data; int left, right, child; };          // kind: 1 a folder, 2 a file, 5 the first
std::string disk(const std::vector<Entry>& l) {
    std::string small, body;                         // the little files, and then all the sectors
    std::vector<uint32_t> fat, smallFat;
    auto store = [&](std::string s) { const uint32_t at = uint32_t(fat.size()); const size_t n = (s.size() + 511) / 512; s.resize(n * 512); body += s; for (size_t i = 0; i < n; i++) fat.push_back(i + 1 < n ? at + uint32_t(i) + 1 : 0xFFFFFFFE); return at; };
    std::vector<uint32_t> starts;
    for (auto& e : l) {
        if (e.kind != 2) { starts.push_back(0); continue; }
        if (e.data.size() >= 4096) { starts.push_back(store(e.data)); continue; }
        starts.push_back(uint32_t(smallFat.size()));
        const size_t n = (e.data.size() + 63) / 64;
        std::string s = e.data; s.resize(n * 64); small += s;
        for (size_t i = 0; i < n; i++) smallFat.push_back(i + 1 < n ? uint32_t(smallFat.size()) + 1 : 0xFFFFFFFE);
    }
    const size_t smallSize = small.size();
    const uint32_t first = store(small);
    while (smallFat.size() % 128) smallFat.push_back(0xFFFFFFFF);
    std::string s;
    for (uint32_t v : smallFat) put32(s, v);
    const uint32_t smallAt = store(s), smallMany = uint32_t(smallFat.size() / 128);
    s.clear();
    for (size_t i = 0; i < l.size(); i++) {
        const Entry& e = l[i];
        const size_t n = strlen(e.name);
        for (size_t k = 0; k < 32; k++) { s += k < n ? e.name[k] : '\0'; s += '\0'; }
        put16(s, uint32_t(n * 2 + 2)); s += char(e.kind); s += '\1';
        for (int v : {e.left, e.right, e.child}) put32(s, uint32_t(v));
        s.append(36, '\0');
        put32(s, e.kind == 5 ? first : starts[i]);
        put32(s, uint32_t(e.kind == 5 ? smallSize : e.data.size())); put32(s, 0);
    }
    while (s.size() % 512) { s.append(64, '\0'); put32(s, 0); for (int i = 0; i < 3; i++) put32(s, 0xFFFFFFFF); s.append(48, '\0'); }
    const uint32_t listAt = store(s);
    // The table of what's next has itself in it.
    size_t n = 1;
    while (n * 128 < fat.size() + n) n++;
    const uint32_t fatAt = uint32_t(fat.size());
    for (size_t i = 0; i < n; i++) fat.push_back(0xFFFFFFFD);
    while (fat.size() % 128) fat.push_back(0xFFFFFFFF);
    std::string o("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8);
    o.append(16, '\0');
    put16(o, 0x3E); put16(o, 3); put16(o, 0xFFFE); put16(o, 9); put16(o, 6); o.append(6, '\0');
    put32(o, 0); put32(o, uint32_t(n)); put32(o, listAt); put32(o, 0); put32(o, 4096); put32(o, smallAt); put32(o, smallMany); put32(o, 0xFFFFFFFE); put32(o, 0);
    for (size_t i = 0; i < 109; i++) put32(o, i < n ? fatAt + uint32_t(i) : 0xFFFFFFFF);
    o += body;
    for (uint32_t v : fat) put32(o, v);
    return o;
}

// ------------------------------------------------------------ keys

std::string wide(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size();) { const uint32_t c = ui::next(s, i); if (c > 0xFFFF) { put16(o, 0xD800 + ((c - 0x10000) >> 10)); put16(o, 0xDC00 + ((c - 0x10000) & 1023)); } else put16(o, c); }
    return o;
}
// The slow part, so that trying lots of passwords is too.
void spin(const Hash& h, const std::string& salt, const std::string& password, uint32_t times, uint8_t* out) {
    const std::string p = wide(password);
    h.of(salt.data(), salt.size(), p.data(), p.size(), out);
    if (!h.big) {
        // Each time round is one block, the same but for its first 24 bytes, so there's no need to begin again.
        uint8_t b[64] = {};
        b[24] = 0x80; b[63] = 24 * 8;
        memcpy(b + 4, out, 20);
        for (uint32_t i = 0; i < times; i++) {
            Aes::put(b, i);
            Sha1 s;
            s.turn(b);
            for (int k = 0; k < 5; k++) { const uint32_t v = s.h[k]; uint8_t* o = b + 4 + k * 4; o[0] = uint8_t(v >> 24); o[1] = uint8_t(v >> 16); o[2] = uint8_t(v >> 8); o[3] = uint8_t(v); }
            if (!(i & 2047)) progress(int(uint64_t(i) * 100 / times));
        }
        memcpy(out, b + 4, 20);
        return;
    }
    for (uint32_t i = 0; i < times; i++) {
        uint8_t n[4];
        Aes::put(n, i);
        h.of(n, 4, out, h.size(), out);
        if (!(i & 1023)) progress(int(uint64_t(i) * 100 / times));
    }
}
void standardKey(const std::string& salt, const std::string& password, uint8_t* key, int bytes) {
    const Hash h{false};
    uint8_t s[20], pad[64], x[40];
    spin(h, salt, password, 50000, s);
    const uint8_t zero[4] = {};
    h.of(s, 20, zero, 4, s);
    for (int k = 0; k < 2; k++) { memset(pad, k ? 0x5C : 0x36, 64); for (int i = 0; i < 20; i++) pad[i] ^= s[i]; h.of(pad, 64, nullptr, 0, x + k * 20); }
    memcpy(key, x, size_t(bytes));
}
std::string unbase(const std::string& s) {
    std::string o;
    uint32_t v = 0; int n = 0;
    for (char c : s) { const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; if (d < 0) continue; v = v << 6 | uint32_t(d); if ((n += 6) >= 8) { n -= 8; o += char(v >> n); } }
    return o;
}
constexpr const char* WRONG = "That isn't its password";
constexpr const char* OTHER = "It's locked in a way that can't be opened here";

const char* standard(const std::string& about, std::string& pack, Lock& l, std::string& inside) {
    const size_t head = 12, size = get32(about, 8), v = head + size;
    const uint32_t kind = get32(about, head + 8), bits = get32(about, head + 16);
    if ((kind != 0x660E && kind != 0x660F && kind != 0x6610) || (bits != 128 && bits != 192 && bits != 256) || get32(about, v) != 16 || about.size() < v + 72) return OTHER;
    uint8_t key[32], check[16], proof[32], want[20];
    standardKey(about.substr(v + 4, 16), l.password, key, int(bits / 8));
    const Aes a(key, int(bits / 8));
    memcpy(check, about.data() + v + 20, 16); memcpy(proof, about.data() + v + 40, 32);
    a.block(check, false); a.block(proof, false); a.block(proof + 16, false);
    Hash{false}.of(check, 16, nullptr, 0, want);
    if (memcmp(want, proof, 20)) return WRONG;
    const size_t n = get32(pack, 0);
    if (pack.size() < 8 || n > pack.size() - 8) return "It's damaged";
    for (size_t i = 8; i + 16 <= pack.size(); i += 16) a.block(reinterpret_cast<uint8_t*>(&pack[i]), false);
    inside = pack.substr(8, n);
    // It can be locked again just as it was.
    if (bits == 128) { memcpy(l.key, key, 16); l.about = about; l.ready = true; }
    return nullptr;
}

const char* agile(const std::string& about, std::string& pack, Lock& l, std::string& inside) {
    std::string dataSalt, salt, checkIn, checkOut, locked, how, dataHow;
    int spins = 0, bits = 0, dataBits = 0;
    Xml x(std::string_view(about).substr(8));
    while (x.next() != Xml::END) {
        if (x.kind != Xml::OPEN) continue;
        if (x.is("keyData")) { dataSalt = unbase(x.at("saltValue")); dataHow = x.at("hashAlgorithm"); dataBits = atoi(x.at("keyBits").c_str()); if (x.at("cipherChaining") != "ChainingModeCBC" || x.at("cipherAlgorithm") != "AES") return OTHER; }
        else if (x.is("p:encryptedKey")) {
            spins = atoi(x.at("spinCount").c_str()); bits = atoi(x.at("keyBits").c_str()); how = x.at("hashAlgorithm"); salt = unbase(x.at("saltValue"));
            checkIn = unbase(x.at("encryptedVerifierHashInput")); checkOut = unbase(x.at("encryptedVerifierHashValue")); locked = unbase(x.at("encryptedKeyValue"));
        }
    }
    auto known = [](const std::string& s) { return s == "SHA1" || s == "SHA-1" || s == "SHA512"; };
    if (!known(how) || !known(dataHow) || salt.size() != 16 || dataSalt.size() != 16 || spins < 0 || spins > 10000000 || (bits != 128 && bits != 192 && bits != 256) || (dataBits != 128 && dataBits != 192 && dataBits != 256) || checkIn.size() != 16 || checkOut.size() > 64 || checkOut.size() % 16 || locked.size() != 32) return OTHER;
    const Hash h{how == "SHA512"};
    if (checkOut.size() < h.size() || size_t(dataBits / 8) > locked.size()) return OTHER;
    uint8_t s[64], k[64], out[64];
    spin(h, salt, l.password, uint32_t(spins), s);
    auto undo = [&](const char* purpose, std::string& d) {
        memset(k, 0x36, sizeof k);
        h.of(s, h.size(), purpose, 8, k);
        Aes(k, bits / 8).unchain(reinterpret_cast<uint8_t*>(d.data()), d.size(), reinterpret_cast<const uint8_t*>(salt.data()));
    };
    undo("\xFE\xA7\xD2\x76\x3B\x4B\x9E\x79", checkIn);
    undo("\xD7\xAA\x0F\x6D\x30\x61\x34\x4E", checkOut);
    h.of(checkIn.data(), checkIn.size(), nullptr, 0, out);
    if (memcmp(out, checkOut.data(), h.size())) return WRONG;
    undo("\x14\x6E\x0B\xE7\xAB\xAC\xD0\xD6", locked);
    const Aes a(reinterpret_cast<const uint8_t*>(locked.data()), dataBits / 8);
    const Hash dh{dataHow == "SHA512"};
    const size_t n = get32(pack, 0);
    if (pack.size() < 8 || n > pack.size() - 8) return "It's damaged";
    for (size_t i = 8, part = 0; i < pack.size(); i += 4096, part++) {
        uint8_t b[4];
        Aes::put(b, uint32_t(part));
        dh.of(dataSalt.data(), dataSalt.size(), b, 4, out);
        a.unchain(reinterpret_cast<uint8_t*>(&pack[i]), std::min<size_t>(4096, pack.size() - i), out);
    }
    inside = pack.substr(8, n);
    return nullptr;                                  // (and it's locked the other way when it's saved)
}
}

bool locked(const std::string& f) { return !f.compare(0, 8, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1"); }

const char* open(const std::string& file, Lock& l, std::string& inside) {
    Disk d{file, 512, 64, {}, {}, {}};
    std::string about, pack;
    if (!d.open() || !d.read("EncryptionInfo", about) || !d.read("EncryptedPackage", pack)) return "It's from an older Word or Excel: save it as .docx or .xlsx first";
    l.ready = false;
    const uint32_t a = get16(about, 0), b = get16(about, 2);
    return a == 4 && b == 4 ? agile(about, pack, l, inside) : b == 2 && a > 1 && a < 5 && about.size() > 100 ? standard(about, pack, l, inside) : OTHER;
}

std::string shut(const std::string& in, Lock& l, void (*random)(uint8_t*, size_t)) {
    if (!l.ready) {
        uint8_t salt[16], check[16], proof[32] = {};
        random(salt, 16); random(check, 16);
        const std::string s(reinterpret_cast<char*>(salt), 16);
        standardKey(s, l.password, l.key, 16);
        Hash{false}.of(check, 16, nullptr, 0, proof);
        const Aes a(l.key, 16);
        a.block(check, true); a.block(proof, true); a.block(proof + 16, true);
        std::string& o = l.about;
        o.clear();
        const std::string who = wide(std::string("Microsoft Enhanced RSA and AES Cryptographic Provider") + '\0');
        put16(o, 3); put16(o, 2); put32(o, 0x24);
        put32(o, uint32_t(32 + who.size()));
        for (uint32_t v : {0x24u, 0u, 0x660Eu, 0x8004u, 128u, 0x18u, 0u, 0u}) put32(o, v);
        o += who;
        put32(o, 16); o += s; o.append(reinterpret_cast<char*>(check), 16);
        put32(o, 20); o.append(reinterpret_cast<char*>(proof), 32);
        l.ready = true;
    }
    std::string pack;
    pack.reserve(in.size() + 32);
    put32(pack, uint32_t(in.size())); put32(pack, 0);
    pack += in;
    while ((pack.size() - 8) % 16) pack += '\0';
    const Aes a(l.key, 16);
    for (size_t i = 8; i < pack.size(); i += 16) a.block(reinterpret_cast<uint8_t*>(&pack[i]), true);
    // Word looks for these too, though they always say the same.
    auto name = [](std::string& o, const char* s) { const std::string w = wide(s); put32(o, uint32_t(w.size())); o += w; while (o.size() % 4) o += '\0'; };
    auto versions = [](std::string& o) { for (int i = 0; i < 3; i++) { put16(o, 1); put16(o, 0); } };
    std::string version, map, info, how, entry;
    name(version, "Microsoft.Container.DataSpaces"); versions(version);
    put32(entry, 1); put32(entry, 0); name(entry, "EncryptedPackage"); name(entry, "StrongEncryptionDataSpace");
    put32(map, 8); put32(map, 1); put32(map, uint32_t(entry.size() + 4)); map += entry;
    put32(info, 8); put32(info, 1); name(info, "StrongEncryptionTransform");
    put32(how, 0x58); put32(how, 1); name(how, "{FF9A3F03-56EF-4613-BDD5-5A41C1D07246}"); name(how, "Microsoft.Container.EncryptionTransform"); versions(how);
    put32(how, 0); put32(how, 0); put32(how, 0); put32(how, 4);
    // In the order that names go in here: the shortest first.
    return disk({{"Root Entry", 5, "", -1, -1, 2}, {"EncryptedPackage", 2, std::move(pack), -1, -1, -1}, {"EncryptionInfo", 2, l.about, 3, 1, -1}, {"\6DataSpaces", 1, "", -1, -1, 5}, {"Version", 2, version, -1, -1, -1},
        {"DataSpaceMap", 2, map, 4, 7, -1}, {"DataSpaceInfo", 1, "", -1, -1, 8}, {"TransformInfo", 1, "", 6, -1, 9}, {"StrongEncryptionDataSpace", 2, info, -1, -1, -1}, {"StrongEncryptionTransform", 1, "", -1, -1, 10}, {"\6Primary", 2, how, -1, -1, -1}});
}
}
