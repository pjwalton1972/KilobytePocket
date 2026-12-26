// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "zip.h"
#include <cstring>

// ------------------------------------------------------------ unpacking

uint32_t crc32(const uint8_t* p, size_t n) {
    static uint32_t table[256];
    if (!table[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1; table[i] = c; }
    uint32_t c = ~0u;
    while (n--) c = c >> 8 ^ table[(c ^ *p++) & 255];
    return ~c;
}

namespace {
struct Bits {
    const uint8_t *p, *end;
    uint32_t hold = 0; int have = 0; bool bad = false;
    uint32_t take(int n) {
        while (have < n) { if (p == end) { bad = true; return 0; } hold |= uint32_t(*p++) << have; have += 8; }
        const uint32_t v = hold & ((1u << n) - 1);
        hold >>= n; have -= n;
        return v;
    }
};
struct Codes {
    uint16_t count[16], symbol[288], quick[512];     // quick: for the next nine bits, which it is and how long; 0 if it's longer
    bool make(const uint8_t* length, int n) {
        memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++) count[length[i]]++;
        count[0] = 0;
        int left = 1;
        for (int i = 1; i < 16; i++) { left = left * 2 - count[i]; if (left < 0) return false; }
        uint16_t at[16]; at[1] = 0;
        for (int i = 1; i < 15; i++) at[i + 1] = uint16_t(at[i] + count[i]);
        for (int i = 0; i < n; i++) if (length[i]) symbol[at[length[i]]++] = uint16_t(i);
        memset(quick, 0, sizeof quick);
        for (int k = 1, code = 0, s = 0; k < 10; k++, code <<= 1) for (int i = 0; i < count[k]; i++, code++, s++) {
            uint32_t back = 0;                       // the first bit of a code is the lowest one here
            for (int b = 0; b < k; b++) back |= uint32_t(code >> b & 1) << (k - 1 - b);
            for (; back < 512; back += 1u << k) quick[back] = uint16_t(symbol[s] << 4 | k);
        }
        return true;
    }
    int read(Bits& b) const {
        while (b.have < 9 && b.p != b.end) { b.hold |= uint32_t(*b.p++) << b.have; b.have += 8; }
        if (const uint16_t q = quick[b.hold & 511]; q && (q & 15) <= b.have) { b.hold >>= q & 15; b.have -= q & 15; return q >> 4; }
        int code = 0, first = 0, index = 0;
        for (int i = 1; i < 16; i++) {
            code |= int(b.take(1));
            if (b.bad) return -1;
            if (code - count[i] < first) return symbol[index + code - first];
            index += count[i]; first = (first + count[i]) << 1; code <<= 1;
        }
        return -1;
    }
};
}

// sink: what takes it when out's full, which has the last 32 KB kept at its start each time. Without one, it all has to fit exactly.
static bool unpack(const uint8_t* p, size_t n, uint8_t* out, size_t size, bool (*sink)(void*, const uint8_t*, size_t), void* to) {
    static const uint16_t LENGTH[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t LENGTH_MORE[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t BACK[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t BACK_MORE[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static Codes letters, backs;
    Bits b{p, p + n};
    size_t at = 0, given = 0;
    auto space = [&](size_t k) {                     // for that many more
        if (k <= size - at) return true;
        if (!sink || !sink(to, out + given, at - given)) return false;
        const size_t keep = at < 32768 ? at : 32768;
        memmove(out, out + at - keep, keep);
        at = given = keep;
        return k <= size - at;
    };
    for (bool last = false; !last;) {
        last = b.take(1);
        const uint32_t kind = b.take(2);
        uint8_t lengths[320];
        if (kind == 0) {
            b.p -= b.have / 8; b.hold = 0; b.have = 0;
            if (b.end - b.p < 4) return false;
            const size_t k = size_t(b.p[0] | b.p[1] << 8);
            if (k != size_t(~(b.p[2] | b.p[3] << 8) & 0xFFFF) || size_t(b.end - b.p) < k + 4) return false;
            b.p += 4;
            for (size_t left = k; left;) { const size_t m = sink && left > 16384 ? 16384 : left; if (!space(m)) return false; memcpy(out + at, b.p, m); b.p += m; at += m; left -= m; }
            continue;
        }
        if (kind == 1) {
            memset(lengths, 8, 144); memset(lengths + 144, 9, 112); memset(lengths + 256, 7, 24); memset(lengths + 280, 8, 8);
            letters.make(lengths, 288);
            memset(lengths, 5, 30);
            backs.make(lengths, 30);
        } else if (kind == 2) {
            static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int a = int(b.take(5)) + 257, c = int(b.take(5)) + 1, d = int(b.take(4)) + 4;
            if (a > 286 || c > 30) return false;
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < d; i++) lengths[ORDER[i]] = uint8_t(b.take(3));
            if (!letters.make(lengths, 19)) return false;
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < a + c;) {
                const int s = letters.read(b);
                if (s < 0) return false;
                if (s < 16) { lengths[i++] = uint8_t(s); continue; }
                if (s == 16 && !i) return false;
                const uint8_t v = s == 16 ? lengths[i - 1] : 0;
                int times = s == 16 ? 3 + int(b.take(2)) : s == 17 ? 3 + int(b.take(3)) : 11 + int(b.take(7));
                if (i + times > a + c) return false;
                while (times--) lengths[i++] = v;
            }
            uint8_t rest[30];
            memcpy(rest, lengths + a, size_t(c));
            if (!letters.make(lengths, a) || !backs.make(rest, c)) return false;
        } else return false;
        for (;;) {
            const int s = letters.read(b);
            if (s < 0 || b.bad) return false;
            if (s == 256) break;
            if (s < 256) { if (at == size && !space(1)) return false; out[at++] = uint8_t(s); continue; }
            if (s > 285) return false;
            const size_t k = LENGTH[s - 257] + b.take(LENGTH_MORE[s - 257]);
            const int d = backs.read(b);
            if (d < 0 || d > 29) return false;
            const size_t back = BACK[d] + b.take(BACK_MORE[d]);
            if (b.bad || back > at || !space(k)) return false;
            for (size_t i = 0; i < k; i++, at++) out[at] = out[at - back];
        }
    }
    return !b.bad && (sink ? sink(to, out + given, at - given) : at == size);
}
bool inflate(const uint8_t* p, size_t n, uint8_t* out, size_t size) { return unpack(p, n, out, size, nullptr, nullptr); }
bool inflate(const uint8_t* p, size_t n, bool (*sink)(void*, const uint8_t*, size_t), void* to) {
    std::vector<uint8_t> window(65536);
    return unpack(p, n, window.data(), window.size(), sink, to);
}

// ------------------------------------------------------------ zip files

namespace {
uint32_t get16(std::string_view s, size_t i) { return uint32_t(uint8_t(s[i]) | uint8_t(s[i + 1]) << 8); }
uint32_t get32(std::string_view s, size_t i) { return get16(s, i) | get16(s, i + 2) << 16; }
void put16(std::string& s, uint32_t v) { s += char(v); s += char(v >> 8); }
void put32(std::string& s, uint32_t v) { put16(s, v); put16(s, v >> 16); }
}

bool Unzip::open(const std::string& file) {
    all = file; parts.clear();
    if (all.size() < 22) return false;
    size_t e = all.size() - 22;                      // what's at the end says where the list is
    while (get32(all, e) != 0x06054B50) if (!e-- || all.size() - e > 66000) return false;
    size_t at = get32(all, e + 16);
    for (uint32_t n = get16(all, e + 10); n--;) {
        if (at + 46 > all.size() || get32(all, at) != 0x02014B50) return false;
        const uint32_t name = get16(all, at + 28);
        if (at + 46 + name > all.size()) return false;
        const uint32_t here = get32(all, at + 42);
        if (here + 30 <= all.size() && here < all.size() && get32(all, here) == 0x04034B50)
            parts.push_back({all.substr(at + 46, name), here + 30 + get16(all, here + 26) + get16(all, here + 28), get32(all, at + 20), get32(all, at + 24), get32(all, at + 16), uint16_t(get16(all, at + 8) & 1 ? 99 : get16(all, at + 10))});
        at += 46 + name + get16(all, at + 30) + get16(all, at + 32);
    }
    return !parts.empty();
}
bool Unzip::has(std::string_view name) const { for (auto& p : parts) if (p.name == name) return true; return false; }
bool Unzip::get(std::string_view name, std::string& out, size_t most) const {
    out.clear();
    for (auto& p : parts) {
        if (p.name != name) continue;
        if (p.size > most || p.at > all.size() || p.packed > all.size() - p.at) return false;
        if (p.way == 0 && p.packed == p.size) out.assign(all.substr(p.at, p.size));
        else {
            if (p.way != 8) return false;
            out.resize(p.size);
            if (!inflate(reinterpret_cast<const uint8_t*>(all.data()) + p.at, p.packed, reinterpret_cast<uint8_t*>(out.data()), p.size)) { out.clear(); return false; }
        }
        return crc32(reinterpret_cast<const uint8_t*>(out.data()), out.size()) == p.check;
    }
    return false;
}

void Zip::add(std::string_view name, std::string_view data) {
    std::string h;                                   // what both places say about it
    put16(h, 20); put16(h, 0x0800); put16(h, 0); put16(h, when); put16(h, when >> 16);
    put32(h, crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size()));
    put32(h, uint32_t(data.size())); put32(h, uint32_t(data.size())); put16(h, uint32_t(name.size())); put16(h, 0);
    put32(list, 0x02014B50); put16(list, 20); list += h;
    put16(list, 0); put16(list, 0); put16(list, 0); put32(list, 0); put32(list, uint32_t(out.size())); list += name;
    out.reserve(out.size() + data.size() + list.size() + 200);
    put32(out, 0x04034B50); out += h; out += name; out += data;
    count++;
}
std::string& Zip::done() {
    const uint32_t at = uint32_t(out.size()), n = uint32_t(list.size());
    out += list;
    put32(out, 0x06054B50); put32(out, 0); put16(out, count); put16(out, count); put32(out, n); put32(out, at); put16(out, 0);
    return out;
}

// ------------------------------------------------------------ XML

Xml::Kind Xml::next() {
    if (closing) { closing = false; return kind = CLOSE; }
    for (;;) {
        if (p >= end) return kind = END;
        if (*p != '<') {
            const char* e = static_cast<const char*>(memchr(p, '<', size_t(end - p)));
            if (!e) e = end;
            raw = {p, size_t(e - p)};
            p = e;
            return kind = TEXT;
        }
        const std::string_view rest(p, size_t(end - p));
        if (rest.substr(0, 9) == "<![CDATA[") {      // (its text is plain already, but none of these files has any that matters)
            const size_t e = rest.find("]]>");
            if (e == rest.npos) { p = end; continue; }
            raw = rest.substr(9, e - 9); p += e + 3;
            return kind = TEXT;
        }
        if (rest.size() > 1 && (rest[1] == '?' || rest[1] == '!')) {
            const char* stop = rest.substr(0, 4) == "<!--" ? "-->" : ">";
            const size_t e = rest.find(stop);
            p = e == rest.npos ? end : p + e + strlen(stop);
            continue;
        }
        const bool close = rest.size() > 1 && rest[1] == '/';
        const char* s = p + 1 + close;
        const char* e = s;
        for (char quote = 0; e < end && (quote || *e != '>'); e++) if (quote) { if (*e == quote) quote = 0; } else if (*e == '"' || *e == '\'') quote = *e;
        if (e >= end) { p = end; continue; }
        const char* n = s;
        while (n < e && uint8_t(*n) > ' ' && *n != '/') n++;
        name = {s, size_t(n - s)};
        inside = {n, size_t(e - n)};
        p = e + 1;
        if (close) return kind = CLOSE;
        closing = !inside.empty() && inside.back() == '/';
        return kind = OPEN;
    }
}
bool Xml::find(std::string_view a, std::string_view& v) const {
    for (size_t i = 0; i < inside.size();) {
        while (i < inside.size() && (uint8_t(inside[i]) <= ' ' || inside[i] == '/')) i++;
        const size_t s = i;
        while (i < inside.size() && inside[i] != '=' && uint8_t(inside[i]) > ' ') i++;
        const std::string_view n = inside.substr(s, i - s);
        while (i < inside.size() && inside[i] != '"' && inside[i] != '\'') i++;
        if (i >= inside.size()) return false;
        const size_t e = inside.find(inside[i], i + 1);
        if (e == inside.npos) return false;
        if (n == a) { v = inside.substr(i + 1, e - i - 1); return true; }
        i = e + 1;
    }
    return false;
}
std::string Xml::at(std::string_view a) const { std::string_view v; std::string s; if (find(a, v)) plain(v, s); return s; }
bool Xml::has(std::string_view a) const { std::string_view v; return find(a, v); }
void Xml::skip() { for (int deep = 1; deep;) { const Kind k = next(); if (k == END) return; deep += k == OPEN ? 1 : k == CLOSE ? -1 : 0; } }

void Xml::plain(std::string_view s, std::string& out) {
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '&') { out += s[i]; continue; }
        const size_t e = s.find(';', i);
        if (e == s.npos || e - i > 10) { out += '&'; continue; }
        const std::string_view n = s.substr(i + 1, e - i - 1);
        uint32_t c = 0;
        if (n == "amp") c = '&'; else if (n == "lt") c = '<'; else if (n == "gt") c = '>'; else if (n == "quot") c = '"'; else if (n == "apos") c = '\'';
        else if (n.size() > 1 && n[0] == '#') {
            const bool x = (n[1] | 32) == 'x';
            for (size_t k = 1 + x; k < n.size(); k++) { const char d = char(n[k] | 32); c = c * (x ? 16 : 10) + uint32_t(d <= '9' ? n[k] - '0' : d - 'a' + 10); }
        } else { out += '&'; continue; }
        if (c < 0x80) out += char(c); else if (c < 0x800) { out += char(0xC0 | c >> 6); out += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += char(0xE0 | c >> 12); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
        else if (c < 0x110000) { out += char(0xF0 | c >> 18); out += char(0x80 | (c >> 12 & 63)); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
        i = e;
    }
}
void Xml::put(std::string& out, std::string_view s) {
    size_t from = 0;                                 // most of it goes across in long pieces
    for (size_t i = 0; i < s.size(); i++) {
        const char* w;
        switch (s[i]) { case '&': w = "&amp;"; break; case '<': w = "&lt;"; break; case '>': w = "&gt;"; break; case '"': w = "&quot;"; break; default: if (uint8_t(s[i]) >= 32) continue; w = ""; }
        out.append(s.substr(from, i - from)); out += w;
        from = i + 1;
    }
    out.append(s.substr(from));
}
