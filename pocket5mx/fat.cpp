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

bool packName(const std::string& n, uint8_t* out) {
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
    if (!packName(name, want)) return false;
    bool found = false;
    each(folder, [&](uint8_t* e, Place at) {
        if (!e[0]) return true;
        if (e[0] == 0xE5 || (e[11] & 0x08) || memcmp(e, want, 11)) return false;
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
    return each(c, [&](uint8_t* e, Place) {
        if (!e[0]) return true;
        if (e[0] == 0xE5 || e[0] == '.' || (e[11] & 0x0A)) return false;      // gone, itself, or hidden or a label
        out.push_back({unpackName(e), get32(e + 28), get32(e + 22), bool(e[11] & 0x10)});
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
bool Fat::room(uint32_t folder, Place& p) {
    bool found = false;
    if (!each(folder, [&](uint8_t* e, Place at) { if (e[0] && e[0] != 0xE5) return false; p = at; found = true; return true; })) return false;
    if (found) return true;
    if (!folder) return false;                       // the top one can't grow
    uint32_t more;
    if (!allocate(1, more)) return false;
    memset(buffer, 0, 512);
    for (uint32_t s = 0; s < perCluster; s++) if (!io(sectorOf(more) + s, buffer, true)) return false;
    uint32_t c = folder, v;
    while (get(c, v) && v >= 2 && v < clusters + 2) c = v;
    if (!set(c, more) || !flush()) return false;
    p = {sectorOf(more), 0};
    return true;
}

bool Fat::write(const std::string& folder, const std::string& name, const std::string& data, uint32_t when) {
    uint32_t f, first = 0, old = 0;
    uint8_t want[11], e[32] = {};
    if (data.size() > BIGGEST || !packName(name, want) || !folderStart(folder, f)) return false;
    Place p;
    const bool had = find(f, name, p, e);
    if (had) { if (e[11] & 0x11) return false; old = get16(e + 26); }
    else if (!room(f, p)) return false;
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
    if (!ready() || !packName(name, want) || find(0, name, p, e) || !room(0, p) || !allocate(1, c)) return false;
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
