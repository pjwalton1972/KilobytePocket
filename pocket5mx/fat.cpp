// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "fat.h"
#include <algorithm>
#include <cstring>

namespace {
uint32_t get16(const uint8_t* p) { return uint32_t(p[0] | p[1] << 8); }
uint32_t get32(const uint8_t* p) { return get16(p) | get16(p + 2) << 16; }
void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t* p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

char upper(char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; }
// DOS's kind of name, or false if it isn't one.
bool packName(const std::string& name, uint8_t* out) {
    std::string n;
    for (char c : name) { if (uint8_t(c) <= ' ' || uint8_t(c) > 126 || strchr("\"*+,/:;<=>?[\\]|", c)) return false; n += upper(c); }
    memset(out, ' ', 11);
    size_t i = 0; int at = 0;
    for (; i < n.size() && n[i] != '.'; i++) { if (at >= 8) return false; out[at++] = uint8_t(n[i]); }
    if (!at) return false;
    if (i < n.size()) for (i++, at = 8; i < n.size(); i++) { if (at >= 11) return false; out[at++] = uint8_t(n[i]); }
    return true;
}
std::string unpackName(const uint8_t* e) {
    std::string n;
    for (int i = 0; i < 8 && e[i] != ' '; i++) n += char(i == 0 && e[0] == 5 ? 0xE5 : e[i]);
    if (e[8] != ' ') { n += '.'; for (int i = 8; i < 11 && e[i] != ' '; i++) n += char(e[i]); }
    return n;
}

// Long names are in entries of their own in front of the file's, last part first, thirteen letters to each.
constexpr int LETTERS[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
uint8_t checkOf(const uint8_t* e) { uint8_t c = 0; for (int i = 0; i < 11; i++) c = uint8_t((c << 7 | c >> 1) + e[i]); return c; }
std::vector<uint16_t> widen(const std::string& s) {
    std::vector<uint16_t> o;
    for (size_t i = 0; i < s.size();) {
        const uint8_t a = uint8_t(s[i++]);
        int more = a >= 0xF0 ? 3 : a >= 0xE0 ? 2 : a >= 0xC0 ? 1 : 0;
        uint32_t c = more ? a & (0x3F >> more) : a;
        while (more-- && i < s.size()) c = c << 6 | (uint8_t(s[i++]) & 63);
        if (c > 0xFFFF) { c -= 0x10000; o.push_back(uint16_t(0xD800 | (c >> 10 & 0x3FF))); o.push_back(uint16_t(0xDC00 | (c & 0x3FF))); } else o.push_back(uint16_t(c));
    }
    return o;
}
std::string narrow(const uint16_t* p, size_t n) {
    std::string o;
    for (size_t i = 0; i < n && p[i]; i++) {
        uint32_t c = p[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && p[i + 1] >= 0xDC00 && p[i + 1] < 0xE000) c = 0x10000 + ((c & 0x3FF) << 10) + (p[++i] & 0x3FF);
        if (c < 0x80) o += char(c);
        else if (c < 0x800) { o += char(0xC0 | c >> 6); o += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += char(0xE0 | c >> 12); o += char(0x80 | (c >> 6 & 63)); o += char(0x80 | (c & 63)); }
        else { o += char(0xF0 | c >> 18); o += char(0x80 | (c >> 12 & 63)); o += char(0x80 | (c >> 6 & 63)); o += char(0x80 | (c & 63)); }
    }
    return o;
}
// Gathers one as its entries go by.
struct Long {
    uint16_t text[260]; int next = -1, size = 0; uint8_t check = 0;
    bool part(const uint8_t* e) {                    // true if this was a bit of one
        if (e[11] != 0x0F || e[0] == 0xE5) return false;
        const int n = e[0] & 0x3F;
        if (e[0] & 0x40) { next = n; size = n * 13; check = e[13]; }
        if (!n || n > 20 || n != next || e[13] != check) { next = -1; return true; }
        for (int i = 0; i < 13; i++) text[(n - 1) * 13 + i] = uint16_t(get16(e + LETTERS[i]));
        next--;
        return true;
    }
    std::string take(const uint8_t* e) { const bool good = next == 0 && check == checkOf(e); next = -1; return good ? narrow(text, size_t(size)) : ""; }
};
bool same(const std::string& a, const std::string& b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return upper(x) == upper(y); }); }
}

bool Fat::mount(Sector s) {
    io = s; clusters = 0; held = 0xFFFFFFFF; changed = false; look = 2;
    if (!io(0, buffer, false) || get16(buffer + 510) != 0xAA55) return false;
    uint32_t base = 0;
    if (!(buffer[0] == 0xEB || buffer[0] == 0xE9) || get16(buffer + 11) != 512) {        // it's in parts
        for (int i = 0; i < 4 && !base; i++) {
            const uint8_t* e = buffer + 0x1BE + i * 16;
            if (e[4] == 1 || e[4] == 4 || e[4] == 6 || e[4] == 0x0E) base = get32(e + 8);
        }
        if (!base || !io(base, buffer, false)) return false;
    }
    const uint32_t reserved = get16(buffer + 14), entries = get16(buffer + 17);
    const uint32_t total = get16(buffer + 19) ? get16(buffer + 19) : get32(buffer + 32);
    perCluster = buffer[13]; copies = buffer[16]; fatSize = get16(buffer + 22);
    if (get16(buffer + 11) != 512 || !perCluster || (perCluster & (perCluster - 1)) || !fatSize || copies < 1 || copies > 2 || !entries || !reserved) return false;
    fatAt = base + reserved;
    rootAt = fatAt + fatSize * uint32_t(copies);
    rootSectors = (entries * 32 + 511) / 512;
    dataAt = rootAt + rootSectors;
    if (total <= dataAt - base) return false;
    const uint32_t n = (total - (dataAt - base)) / perCluster;
    if (n >= 65525) return false;
    sixteen = n >= 4085;
    if (fatSize * 512 < (sixteen ? (n + 2) * 2 : ((n + 2) * 3 + 1) / 2)) return false;
    clusters = n;
    return true;
}

bool Fat::flush() {
    if (!changed) return true;
    for (int c = 0; c < copies; c++) if (!io(fatAt + held + uint32_t(c) * fatSize, table, true)) return false;
    changed = false;
    return true;
}

bool Fat::hold(uint32_t sector) {
    if (held == sector) return true;
    if (!flush()) return false;
    held = 0xFFFFFFFF;
    if (!io(fatAt + sector, table, false)) return false;
    held = sector;
    return true;
}

bool Fat::get(uint32_t c, uint32_t& v) {
    if (sixteen) { if (!hold(c >> 8)) return false; v = get16(table + (c & 255) * 2); return true; }
    const uint32_t at = c * 3 / 2;
    if (!hold(at / 512)) return false;
    v = table[at % 512];
    if (!hold((at + 1) / 512)) return false;
    v |= uint32_t(table[(at + 1) % 512]) << 8;
    v = c & 1 ? v >> 4 : v & 0xFFF;
    return true;
}

bool Fat::set(uint32_t c, uint32_t v) {
    if (sixteen) { if (!hold(c >> 8)) return false; put16(table + (c & 255) * 2, v); changed = true; return true; }
    const uint32_t at = c * 3 / 2;
    if (!hold(at / 512)) return false;
    uint8_t& a = table[at % 512];
    a = uint8_t(c & 1 ? (a & 0x0F) | v << 4 : v);
    changed = true;
    if (!hold((at + 1) / 512)) return false;
    uint8_t& b = table[(at + 1) % 512];
    b = uint8_t(c & 1 ? v >> 4 : (b & 0xF0) | (v >> 8 & 0x0F));
    changed = true;
    return true;
}

uint32_t Fat::freeKB() {
    uint32_t n = 0, v = 0;
    for (uint32_t c = 2; c < clusters + 2; c++) { if (!get(c, v)) return 0; n += !v; }
    return n * perCluster / 2;
}

bool Fat::allocate(uint32_t count, uint32_t& first) {
    first = 0;
    uint32_t before = 0, v = 0, c = look;
    for (uint32_t seen = 0; count; c++, seen++) {
        if (seen > clusters) { flush(); if (first) release(first); return false; }           // full
        if (c >= clusters + 2) c = 2;
        if (!get(c, v)) return false;
        if (v) continue;
        if (!set(c, sixteen ? 0xFFFF : 0xFFF) || (before && !set(before, c))) return false;
        if (!first) first = c;
        before = c;
        count--;
    }
    look = c >= clusters + 2 ? 2 : c;
    return flush();
}

bool Fat::release(uint32_t c) {
    uint32_t v = 0;
    for (uint32_t n = 0; c >= 2 && c < clusters + 2 && n <= clusters; n++) {
        if (!get(c, v) || !set(c, 0)) return false;
        look = std::min(look, c);
        c = v;
    }
    return flush();
}

template <class F> bool Fat::each(uint32_t folder, F f) {
    uint32_t c = folder;
    for (uint32_t n = 0; n <= clusters; n++) {
        const uint32_t from = folder ? sectorOf(c) : rootAt, count = folder ? perCluster : rootSectors;
        for (uint32_t s = 0; s < count; s++) {
            if (!io(from + s, buffer, false)) return false;
            for (int i = 0; i < 512; i += 32) if (f(buffer + i, Place{from + s, i})) return true;
        }
        if (!folder || !get(c, c) || c < 2 || c >= clusters + 2) return true;
    }
    return false;
}

bool Fat::find(uint32_t folder, const std::string& name, Place& p, uint8_t* entry) {
    uint8_t want[11];
    const bool plain = packName(name, want);
    bool found = false;
    static Long l;
    l.next = -1;
    each(folder, [&](uint8_t* e, Place at) {
        if (!e[0]) return true;
        if (l.part(e)) return false;
        const std::string whole = l.take(e);
        if (e[0] == 0xE5 || (e[11] & 0x08) || !((plain && !memcmp(e, want, 11)) || (!whole.empty() && same(whole, name)))) return false;
        p = at; memcpy(entry, e, 32); found = true;
        return true;
    });
    return found;
}

bool Fat::folderStart(const std::string& name, uint32_t& cluster) {
    cluster = 0;
    if (name.empty()) return ready();
    Place p; uint8_t e[32];
    if (!ready() || !find(0, name, p, e) || !(e[11] & 0x10)) return false;
    cluster = get16(e + 26);
    return cluster >= 2 && cluster < clusters + 2;
}

bool Fat::list(const std::string& folder, std::vector<Entry>& out) {
    out.clear();
    uint32_t c;
    if (!folderStart(folder, c)) return false;
    static Long l;
    l.next = -1;
    return each(c, [&](uint8_t* e, Place) {
        if (!e[0]) return true;
        if (l.part(e)) return false;
        const std::string whole = l.take(e);
        if (e[0] == 0xE5 || e[0] == '.' || (e[11] & 0x0A)) return false;      // gone, itself, or hidden or a label
        out.push_back({whole.empty() ? unpackName(e) : whole, get32(e + 28), get32(e + 22), bool(e[11] & 0x10)});
        return false;
    });
}

bool Fat::read(const std::string& folder, const std::string& name, std::string& out, uint32_t most) {
    out.clear();
    uint32_t f; Place p; uint8_t e[32];
    if (!folderStart(folder, f) || !find(f, name, p, e) || (e[11] & 0x10)) return false;
    uint32_t left = std::min(get32(e + 28), most), c = get16(e + 26);
    out.reserve(left);
    while (left) {
        if (c < 2 || c >= clusters + 2) return false;
        for (uint32_t s = 0; s < perCluster && left; s++) {
            if (!io(sectorOf(c) + s, buffer, false)) return false;
            const uint32_t n = std::min<uint32_t>(left, 512);
            out.append(reinterpret_cast<char*>(buffer), n);
            left -= n;
        }
        if (left && !get(c, c)) return false;
    }
    return true;
}

// Somewhere for a new entry, making the folder longer if need be.
bool Fat::room(uint32_t folder, size_t n, std::vector<Place>& p) {
    p.clear();
    if (!each(folder, [&](uint8_t* e, Place at) { if (e[0] && e[0] != 0xE5) { p.clear(); return false; } p.push_back(at); return p.size() == n; })) return false;
    if (p.size() == n) return true;
    if (!folder) return false;                       // the top one can't grow
    uint32_t more;
    if (!allocate(1, more)) return false;
    memset(buffer, 0, 512);
    for (uint32_t s = 0; s < perCluster; s++) if (!io(sectorOf(more) + s, buffer, true)) return false;
    uint32_t c = folder, v;
    while (get(c, v) && v >= 2 && v < clusters + 2) c = v;
    if (!set(c, more) || !flush()) return false;
    return room(folder, n, p);
}

bool Fat::write(const std::string& folder, const std::string& name, const std::string& data, uint32_t when) {
    uint32_t f, first = 0, old = 0;
    uint8_t want[11], e[32] = {};
    if (data.size() > BIGGEST || !folderStart(folder, f)) return false;
    Place p;
    const bool had = find(f, name, p, e);
    std::vector<Place> places;
    std::vector<uint16_t> whole;
    if (had) { if (e[11] & 0x11) return false; old = get16(e + 26); }
    else {
        if (packName(name, want)) { if (std::any_of(name.begin(), name.end(), [](char c) { return c >= 'a' && c <= 'z'; })) whole = widen(name); }       // to keep its small letters
        else {                 // it needs a long one, and one of DOS's that's nothing else's
            whole = widen(name);
            if (name.empty() || whole.size() > 120 || name.back() == '.' || name.back() == ' ' || name[0] == ' ') return false;
            for (char c : name) if (uint8_t(c) < ' ' || strchr("\"*/:<>?\\|", c)) return false;
            const size_t dot = name.rfind('.');
            std::string stem, end;
            for (size_t i = 0; i < name.size(); i++) {
                const char c = upper(name[i]);
                if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') { if (dot != std::string::npos && i > dot) { if (end.size() < 3) end += c; } else if (stem.size() < 6) stem += c; }
            }
            if (stem.empty()) stem = "FILE";
            for (int n = 1;; n++) {
                const std::string tail = "~" + std::to_string(n), s = stem.substr(0, 8 - tail.size()) + tail + (end.empty() ? "" : "." + end);
                Place q; uint8_t x[32];
                if (n > 999 || !packName(s, want)) return false;
                if (!find(f, s, q, x)) break;
            }
        }
        if (!room(f, (whole.size() + 12) / 13 + 1, places)) return false;
        p = places.back();
    }
    const uint32_t size = perCluster * 512, need = (uint32_t(data.size()) + size - 1) / size;
    if (need && !allocate(need, first)) return false;
    uint32_t c = first;
    for (uint32_t at = 0; at < data.size();) {
        for (uint32_t s = 0; s < perCluster && at < data.size(); s++, at += 512) {
            const uint32_t n = std::min<uint32_t>(uint32_t(data.size()) - at, 512);
            memcpy(buffer, data.data() + at, n);
            memset(buffer + n, 0, 512 - n);
            if (!io(sectorOf(c) + s, buffer, true)) { release(first); return false; }
        }
        if (at < data.size() && !get(c, c)) return false;
    }
    for (size_t i = 0; i + 1 < places.size(); i++) {
        const size_t n = places.size() - 1 - i;      // the last part's first
        if (!io(places[i].sector, buffer, false)) return false;
        uint8_t* o = buffer + places[i].at;
        memset(o, 0, 32);
        o[0] = uint8_t(n | (i ? 0 : 0x40)); o[11] = 0x0F; o[13] = checkOf(want);
        for (size_t k = 0; k < 13; k++) { const size_t at = (n - 1) * 13 + k; put16(o + LETTERS[k], at < whole.size() ? whole[at] : at == whole.size() ? 0 : 0xFFFF); }
        if (!io(places[i].sector, buffer, true)) return false;
    }
    if (!io(p.sector, buffer, false)) return false;
    uint8_t* o = buffer + p.at;
    if (!had) { memset(o, 0, 32); memcpy(o, want, 11); put32(o + 14, when); }
    o[11] |= 0x20;
    put16(o + 18, when >> 16);
    put32(o + 22, when);
    put16(o + 26, first);
    put32(o + 28, uint32_t(data.size()));
    if (!io(p.sector, buffer, true)) return false;
    return !old || release(old);
}

// Takes an entry away, with the long name that may be in front of it.
bool Fat::forget(uint32_t folder, const Place& p) {
    std::vector<Place> before;
    each(folder, [&](uint8_t* e, Place at) {
        if (at.sector == p.sector && at.at == p.at) return true;
        if (e[0] != 0xE5 && e[11] == 0x0F) before.push_back(at); else before.clear();
        return false;
    });
    before.push_back(p);
    for (const Place& b : before) {
        if (!io(b.sector, buffer, false)) return false;
        buffer[b.at] = 0xE5;
        if (!io(b.sector, buffer, true)) return false;
    }
    return true;
}

bool Fat::remove(const std::string& folder, const std::string& name) {
    uint32_t f; Place p; uint8_t e[32];
    if (!folderStart(folder, f) || !find(f, name, p, e) || (e[11] & 0x11)) return false;
    const uint32_t c = get16(e + 26);
    return forget(f, p) && (!c || release(c));
}

bool Fat::makeFolder(const std::string& name, uint32_t when) {
    uint32_t c; Place p; uint8_t e[32], want[11];
    std::vector<Place> one;
    if (!ready() || !packName(name, want) || find(0, name, p, e) || !room(0, 1, one) || !allocate(1, c)) return false;
    p = one[0];
    memset(buffer, 0, 512);
    for (uint32_t s = perCluster; s-- > 1;) if (!io(sectorOf(c) + s, buffer, true)) return false;
    for (int i = 0; i < 2; i++) {
        uint8_t* o = buffer + i * 32;
        memset(o, ' ', 11); memset(o, '.', size_t(i + 1));
        o[11] = 0x10; put32(o + 22, when);
        put16(o + 26, i ? 0 : c);
    }
    if (!io(sectorOf(c), buffer, true) || !io(p.sector, buffer, false)) return false;
    uint8_t* o = buffer + p.at;
    memset(o, 0, 32); memcpy(o, want, 11);
    o[11] = 0x10; put32(o + 14, when); put32(o + 22, when); put16(o + 26, c);
    return io(p.sector, buffer, true);
}
