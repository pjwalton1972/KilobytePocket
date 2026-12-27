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

bool Fat::parts(Sector s, Part (&p)[4]) {
    uint8_t b[512];
    if (!s(0, b, false) || get16(b + 510) != 0xAA55 || ((b[0] == 0xEB || b[0] == 0xE9) && get16(b + 11) == 512)) return false;
    for (int i = 0; i < 4; i++) { const uint8_t* e = b + 0x1BE + i * 16; p[i] = {get32(e + 8), get32(e + 12), e[4]}; if (!p[i].start || !p[i].count) p[i] = {}; }
    return true;
}

bool Fat::mount(Sector s) {
    Part p[4];
    if (!parts(s, p)) return mountAt(s, 0);
    for (const Part& q : p) if (q.fat() && mountAt(s, q.start)) return true;
    clusters = 0;
    return false;
}

bool Fat::mountAt(Sector s, uint32_t base) {
    io = s; began = base; clusters = 0; held = 0xFFFFFFFF; changed = false; look = 2; rootCluster = infoAt = 0; unused = UNKNOWN;
    if (!io(base, buffer, false) || get16(buffer + 510) != 0xAA55) return false;
    const uint32_t reserved = get16(buffer + 14), entries = get16(buffer + 17);
    const uint32_t total = get16(buffer + 19) ? get16(buffer + 19) : get32(buffer + 32);
    perCluster = buffer[13]; copies = buffer[16]; fatSize = get16(buffer + 22);
    const bool big = !fatSize && !entries;
    if (big) { fatSize = get32(buffer + 36); rootCluster = get32(buffer + 44); if (buffer[40] & 0x80) return false; }       // (lists that aren't kept the same)
    if (get16(buffer + 11) != 512 || !perCluster || (perCluster & (perCluster - 1)) || !fatSize || copies < 1 || copies > 2 || (!entries && !big) || !reserved) return false;
    fatAt = base + reserved;
    rootAt = fatAt + fatSize * uint32_t(copies);
    rootSectors = (entries * 32 + 511) / 512;
    dataAt = rootAt + rootSectors;
    if (total <= dataAt - base) return false;
    const uint32_t n = (total - (dataAt - base)) / perCluster;
    if (big ? n < 65525 || n >= 0x0FFFFFF5 || rootCluster < 2 || rootCluster >= n + 2 : n >= 65525) return false;
    bits = big ? 32 : n >= 4085 ? 16 : 12;
    if (uint64_t(fatSize) * 4096 < uint64_t(n + 2) * uint32_t(bits)) return false;
    if (big) {
        const uint32_t info = get16(buffer + 48);
        if (info && info < reserved && io(base + info, buffer, false) && get32(buffer) == 0x41615252 && get32(buffer + 484) == 0x61417272) {
            infoAt = base + info;
            if (get32(buffer + 488) <= n) unused = get32(buffer + 488);
            if (const uint32_t c = get32(buffer + 492); c >= 2 && c < n + 2) look = c;
        }
    }
    clusters = n;
    return true;
}

bool Fat::noted(bool good) {
    if (!infoAt) return good;
    if (!io(infoAt, buffer, false)) return false;
    put32(buffer + 488, unused); put32(buffer + 492, look);
    return io(infoAt, buffer, true) && good;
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
    if (bits == 32) { if (!hold(c >> 7)) return false; v = get32(table + (c & 127) * 4) & 0x0FFFFFFF; return true; }
    if (bits == 16) { if (!hold(c >> 8)) return false; v = get16(table + (c & 255) * 2); return true; }
    const uint32_t at = c * 3 / 2;
    if (!hold(at / 512)) return false;
    v = table[at % 512];
    if (!hold((at + 1) / 512)) return false;
    v |= uint32_t(table[(at + 1) % 512]) << 8;
    v = c & 1 ? v >> 4 : v & 0xFFF;
    return true;
}

bool Fat::set(uint32_t c, uint32_t v) {
    if (bits == 32) { if (!hold(c >> 7)) return false; uint8_t* p = table + (c & 127) * 4; put32(p, (get32(p) & 0xF0000000) | v); changed = true; return true; }
    if (bits == 16) { if (!hold(c >> 8)) return false; put16(table + (c & 255) * 2, v); changed = true; return true; }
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
    if (bits == 32 && unused != UNKNOWN) return uint32_t(uint64_t(unused) * perCluster / 2);
    uint32_t n = 0, v = 0;
    for (uint32_t c = 2; c < clusters + 2; c++) { if (!get(c, v)) return 0; n += !v; }
    unused = n;
    return uint32_t(uint64_t(n) * perCluster / 2);
}

bool Fat::allocate(uint32_t count, uint32_t& first) {
    first = 0;
    uint32_t before = 0, v = 0, c = look;
    for (uint32_t seen = 0; count; c++, seen++) {
        if (seen > clusters) { flush(); if (first) release(first); return false; }           // full
        if (c >= clusters + 2) c = 2;
        if (!get(c, v)) return false;
        if (v) continue;
        if (!set(c, bits == 32 ? 0x0FFFFFFF : bits == 16 ? 0xFFFF : 0xFFF) || (before && !set(before, c))) return false;
        if (!first) first = c;
        before = c;
        if (unused != UNKNOWN && unused) unused--;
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
        if (unused != UNKNOWN) unused++;
        c = v;
    }
    return flush();
}

template <class F> bool Fat::each(uint32_t folder, F f) {
    uint32_t c = folder ? folder : rootCluster;
    const bool chained = c;
    for (uint32_t n = 0; n <= clusters; n++) {
        const uint32_t from = chained ? sectorOf(c) : rootAt, count = chained ? perCluster : rootSectors;
        for (uint32_t s = 0; s < count; s++) {
            if (!io(from + s, buffer, false)) return false;
            for (int i = 0; i < 512; i += 32) if (f(buffer + i, Place{from + s, i})) return true;
        }
        if (!chained || !get(c, c) || c < 2 || c >= clusters + 2) return true;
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
    if (!ready()) return false;
    for (size_t at = 0; at < name.size();) {
        const size_t cut = std::min(name.find('/', at), name.size());
        Place p; uint8_t e[32];
        if (!find(cluster, name.substr(at, cut - at), p, e) || !(e[11] & 0x10)) return false;
        cluster = startOf(e);
        if (cluster < 2 || cluster >= clusters + 2) return false;
        at = cut + 1;
    }
    return true;
}

uint32_t Fat::Whole::at(uint32_t n) const {
    size_t a = 0, b = runs.size();
    while (a < b) {
        const Run& r = runs[(a + b) / 2];
        if (n < r.first) b = (a + b) / 2; else if (n >= r.first + r.count) a = (a + b) / 2 + 1; else return r.sector + n - r.first;
    }
    return 0;
}
bool Fat::Whole::has(uint32_t s) const { return std::any_of(runs.begin(), runs.end(), [&](const Run& r) { return s - r.sector < r.count; }); }

bool Fat::chain(uint32_t c, uint32_t size, Whole& w) {
    w.size = size; w.runs.clear();
    for (uint32_t done = 0, all = size / 512 + (size % 512 != 0); done < all; done += perCluster) {
        if (c < 2 || c >= clusters + 2) return false;
        if (w.runs.empty() || w.runs.back().sector + w.runs.back().count != sectorOf(c)) w.runs.push_back({done, sectorOf(c), 0});
        w.runs.back().count += perCluster;
        if (!get(c, c)) return false;
    }
    return true;
}

bool Fat::open(const std::string& folder, const std::string& name, Whole& w) {
    uint32_t f; Place p; uint8_t e[32];
    return folderStart(folder, f) && find(f, name, p, e) && !(e[11] & 0x10) && chain(startOf(e), get32(e + 28), w);
}

bool Fat::touch(const std::string& folder, const std::string& name, uint32_t when) {
    uint32_t f; Place p; uint8_t e[32];
    if (!folderStart(folder, f) || !find(f, name, p, e) || !io(p.sector, buffer, false)) return false;
    put32(buffer + p.at + 22, when);
    return io(p.sector, buffer, true);
}
bool Fat::create(const std::string& folder, const std::string& name, uint32_t size, uint32_t when, Whole& w) {
    return put(folder, name, nullptr, size, when) && open(folder, name, w);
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
        out.push_back({whole.empty() ? unpackName(e) : whole, get32(e + 28), get32(e + 22), bool(e[11] & 0x10), unpackName(e)});
        return false;
    });
}

bool Fat::read(const std::string& folder, const std::string& name, std::string& out, uint32_t most) {
    out.clear();
    uint32_t f; Place p; uint8_t e[32];
    if (!folderStart(folder, f) || !find(f, name, p, e) || (e[11] & 0x10)) return false;
    uint32_t left = std::min(get32(e + 28), most), c = startOf(e);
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
    if (!folder && !rootCluster) return false;       // the top one can't grow
    uint32_t more;
    if (!allocate(1, more)) return false;
    memset(buffer, 0, 512);
    for (uint32_t s = 0; s < perCluster; s++) if (!io(sectorOf(more) + s, buffer, true)) return false;
    uint32_t c = folder ? folder : rootCluster, v;
    while (get(c, v) && v >= 2 && v < clusters + 2) c = v;
    if (!set(c, more) || !flush()) return false;
    return room(folder, n, p);
}

// What to call something new: DOS's kind of name for it, that's nothing else's, and a long one if it needs that too.
bool Fat::named(uint32_t f, const std::string& name, uint8_t* want, std::vector<uint16_t>& whole) {
    if (packName(name, want)) { if (std::any_of(name.begin(), name.end(), [](char c) { return c >= 'a' && c <= 'z'; })) whole = widen(name); return true; }       // to keep its small letters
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
    for (int n = 1; n < 1000; n++) {
        const std::string tail = "~" + std::to_string(n), s = stem.substr(0, 8 - tail.size()) + tail + (end.empty() ? "" : "." + end);
        Place q; uint8_t x[32];
        if (!packName(s, want)) return false;
        if (!find(f, s, q, x)) return true;
    }
    return false;
}

// Writes a long name, in all of places but the last.
bool Fat::enter(const uint8_t* want, const std::vector<uint16_t>& whole, const std::vector<Place>& places) {
    for (size_t i = 0; i + 1 < places.size(); i++) {
        const size_t n = places.size() - 1 - i;      // the last part's first
        if (!io(places[i].sector, buffer, false)) return false;
        uint8_t* o = buffer + places[i].at;
        memset(o, 0, 32);
        o[0] = uint8_t(n | (i ? 0 : 0x40)); o[11] = 0x0F; o[13] = checkOf(want);
        for (size_t k = 0; k < 13; k++) { const size_t at = (n - 1) * 13 + k; put16(o + LETTERS[k], at < whole.size() ? whole[at] : at == whole.size() ? 0 : 0xFFFF); }
        if (!io(places[i].sector, buffer, true)) return false;
    }
    return true;
}

bool Fat::write(const std::string& folder, const std::string& name, const std::string& data, uint32_t when) {
    return data.size() <= BIGGEST && put(folder, name, data.data(), uint32_t(data.size()), when);
}

bool Fat::put(const std::string& folder, const std::string& name, const char* data, uint32_t bytes, uint32_t when) {
    uint32_t f, first = 0, old = 0;
    uint8_t want[11], e[32] = {};
    if (!folderStart(folder, f)) return false;
    Place p;
    const bool had = find(f, name, p, e);
    std::vector<Place> places;
    std::vector<uint16_t> whole;
    if (had) { if (e[11] & 0x11) return false; old = startOf(e); }
    else {
        if (!named(f, name, want, whole) || !room(f, (whole.size() + 12) / 13 + 1, places)) return false;
        p = places.back();
    }
    const uint32_t size = perCluster * 512, need = bytes / size + (bytes % size != 0);
    if (need && !allocate(need, first)) return false;
    uint32_t c = first;
    for (uint32_t at = 0; data && at < bytes;) {
        for (uint32_t s = 0; s < perCluster && at < bytes; s++, at += 512) {
            const uint32_t n = std::min<uint32_t>(bytes - at, 512);
            memcpy(buffer, data + at, n);
            memset(buffer + n, 0, 512 - n);
            if (!io(sectorOf(c) + s, buffer, true)) { release(first); return false; }
        }
        if (at < bytes && !get(c, c)) return false;
    }
    if (!enter(want, whole, places) || !io(p.sector, buffer, false)) return false;
    uint8_t* o = buffer + p.at;
    if (!had) { memset(o, 0, 32); memcpy(o, want, 11); put32(o + 14, when); }
    o[11] |= 0x20;
    put16(o + 18, when >> 16);
    put32(o + 22, when);
    put16(o + 26, first); put16(o + 20, first >> 16);
    put32(o + 28, bytes);
    if (!io(p.sector, buffer, true)) return false;
    return noted(!old || release(old));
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
    const uint32_t c = startOf(e);
    return forget(f, p) && noted(!c || release(c));
}

bool Fat::removeFolder(const std::string& name) {
    const size_t cut = name.rfind('/');
    const std::string in = cut == std::string::npos ? "" : name.substr(0, cut), own = name.substr(cut + 1);
    uint32_t f, c; Place p; uint8_t e[32];
    if (own.empty() || !folderStart(in, f) || !folderStart(name, c) || !find(f, own, p, e)) return false;
    bool any = false;
    each(c, [&](uint8_t* x, Place) { if (!x[0]) return true; any = x[0] != 0xE5 && x[0] != '.'; return any; });
    return !any && forget(f, p) && noted(release(c));
}

bool Fat::move(const std::string& folder, const std::string& name, const std::string& toFolder, const std::string& toName, bool over) {
    uint32_t f, t, old = 0; Place p, q; uint8_t e[32], o[32], want[11];
    if (!folderStart(folder, f) || !folderStart(toFolder, t) || !find(f, name, p, e) || (e[11] & 1)) return false;
    if ((e[11] & 0x10) && f != t) return false;      // (the way out of it would be wrong)
    std::vector<uint16_t> whole;
    std::vector<Place> places;
    if (find(t, toName, q, o)) {
        if (q.sector == p.sector && q.at == p.at) {  // the same name, with other capitals
            if (!forget(f, p)) return false;
        } else {
            if ((o[11] & (over ? 0x10 : 0x11)) || (e[11] & 0x10)) return false;
            if (over) e[11] = o[11];
            // It takes that one's place.
            old = startOf(o);
            memcpy(want, o, 11);
            places = {q};
        }
    }
    const bool fresh = places.empty();
    if (fresh && (!named(t, toName, want, whole) || !room(t, (whole.size() + 12) / 13 + 1, places) || !enter(want, whole, places))) return false;
    q = places.back();
    if (!io(q.sector, buffer, false)) return false;
    memcpy(buffer + q.at, e, 32); memcpy(buffer + q.at, want, 11);
    if (!io(q.sector, buffer, true)) return false;
    // Making room may have moved nothing, but the old name could have gone already.
    if (find(f, name, p, o) && (p.sector != q.sector || p.at != q.at) && !forget(f, p)) return false;
    return noted(!old || release(old));
}

bool Fat::makeFolder(const std::string& name, uint32_t when) {
    const size_t cut = name.rfind('/');
    const std::string in = cut == std::string::npos ? "" : name.substr(0, cut), own = name.substr(cut + 1);
    uint32_t f, c; Place p; uint8_t e[32], want[11];
    std::vector<Place> places;
    std::vector<uint16_t> whole;
    if (!folderStart(in, f) || find(f, own, p, e) || !named(f, own, want, whole) || !room(f, (whole.size() + 12) / 13 + 1, places) || !allocate(1, c)) return false;
    p = places.back();
    memset(buffer, 0, 512);
    for (uint32_t s = perCluster; s-- > 1;) if (!io(sectorOf(c) + s, buffer, true)) return false;
    for (int i = 0; i < 2; i++) {
        uint8_t* o = buffer + i * 32;
        memset(o, ' ', 11); memset(o, '.', size_t(i + 1));
        o[11] = 0x10; put32(o + 22, when);
        put16(o + 26, i ? f : c); put16(o + 20, (i ? f : c) >> 16);
    }
    if (!io(sectorOf(c), buffer, true) || !enter(want, whole, places) || !io(p.sector, buffer, false)) return false;
    uint8_t* o = buffer + p.at;
    memset(o, 0, 32); memcpy(o, want, 11);
    o[11] = 0x10; put32(o + 14, when); put32(o + 22, when); put16(o + 26, c); put16(o + 20, c >> 16);
    return noted(io(p.sector, buffer, true));
}
