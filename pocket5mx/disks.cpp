// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "disks.h"
#include "../core/pc_boot.h"
#include <algorithm>
#include <cstring>

namespace {
void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t* p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
constexpr uint32_t ALIGN = 2048, WORTH = 32 * 2048;
bool ours(const std::string& n) { for (const char* o : {"POCKET.EXE", "POCKET.LDD", "POCKET.SET", "POCKET.PEN", "POCKET.DOS", "POCKET.RUN", "POCKET.LNK", "POCKET.NEW", "POCKET.NEX", "POCKET.OLD", "KERNEL.SYS"}) if (n == o) return true; return false; }
// What DOS starts with, which stays in Pocket's part too, in case the other's emptied.
bool starts(const std::string& n) { for (const char* o : {"COMMAND.COM", "CONFIG.SYS", "AUTOEXEC.BAT"}) if (n == o) return true; return false; }

bool copy(Fat& a, Fat& b, Fat::Sector io, const std::string& folder, const Fat::Entry& f) {
    Fat::Whole from, to;
    if (!a.open(folder, f.name, from) || !b.create(folder, f.name, f.size, f.when, to)) return false;
    uint8_t s[512];
    for (uint32_t i = 0; i < f.size / 512 + (f.size % 512 != 0); i++) if (!io(from.at(i), s, false) || !io(to.at(i), s, true)) return false;
    return true;
}
bool carry(Fat& a, Fat& b, Fat::Sector io, const std::string& folder, uint32_t when) {
    std::vector<Fat::Entry> l;
    if (!a.list(folder, l)) return false;
    for (const Fat::Entry& f : l) {
        const std::string whole = folder.empty() ? f.name : folder + "/" + f.name;
        if (folder.empty() && ours(f.name)) continue;
        if (f.folder ? !b.makeFolder(whole, when) || !carry(a, b, io, whole, when) : !copy(a, b, io, folder, f)) return false;
    }
    return true;
}
void clear(Fat& a, const std::string& folder) {
    std::vector<Fat::Entry> l;
    a.list(folder, l);
    for (const Fat::Entry& f : l) {
        if (folder.empty() && (ours(f.name) || starts(f.name))) continue;
        const std::string whole = folder.empty() ? f.name : folder + "/" + f.name;
        if (f.folder) { clear(a, whole); a.removeFolder(whole); } else a.remove(folder, f.name);
    }
}
Fat::Sector through;
}

namespace disks {
Shape shape(uint32_t n) { return n <= 1024 * 16 * 63 ? Shape{16, 63} : Shape{255, 63}; }

void entry(uint8_t* t, int n, uint32_t start, uint32_t count, Shape s, bool active) {
    uint8_t* e = t + 0x1BE + n * 16;
    auto place = [&](uint8_t* p, uint32_t at) {
        const uint32_t c = std::min<uint32_t>(at / uint32_t(s.heads * s.spt), 1023);
        p[0] = uint8_t(at / uint32_t(s.spt) % uint32_t(s.heads)); p[1] = uint8_t(at % uint32_t(s.spt) + 1) | uint8_t(c >> 2 & 0xC0); p[2] = uint8_t(c);
    };
    e[0] = active ? 0x80 : 0;
    place(e + 1, start);
    e[4] = count < 65536 ? 4 : count <= SIXTEEN ? 6 : 0x0B;
    place(e + 5, start + count - 1);
    put32(e + 8, start); put32(e + 12, count);
    t[510] = 0x55; t[511] = 0xAA;
}

bool format(Put put, uint32_t start, uint32_t count, Shape shape, const char* label) {
    const bool big = count > SIXTEEN;
    uint32_t each = big ? count > 8u << 21 ? 64 : 32 : 4;
    while (!big && count / each > 65500) each *= 2;
    while (big && count / each < 67000) each /= 2;
    const uint32_t reserved = big ? 32 : 1, root = big ? 0 : 32;
    const uint32_t list = (count / each + 2) * (big ? 4 : 2) / 512 + 1;
    uint8_t s[512];
    auto blank = [&](uint32_t at, uint32_t n) { memset(s, 0, 512); while (n--) if (!put(start + at++, s)) return false; return true; };
    // The lists first, so that until it's finished it isn't anything.
    if (!blank(0, reserved + list * 2 + root + (big ? each : 0))) return false;
    for (uint32_t k = 0; k < 2; k++) {
        memset(s, 0, 512);
        if (big) { put32(s, 0x0FFFFFF8); put32(s + 4, 0x0FFFFFFF); put32(s + 8, 0x0FFFFFFF); } else { put16(s, 0xFFF8); put16(s + 2, 0xFFFF); }
        if (!put(start + reserved + k * list, s)) return false;
    }
    char name[12] = "           ";
    memcpy(name, label, std::min<size_t>(strlen(label), 11));
    memset(s, 0, 512); memcpy(s, name, 11); s[11] = 8;
    if (!put(start + reserved + list * 2, s)) return false;
    // All that it does if a PC starts from it is say that there's nothing to start.
    static const uint8_t CODE[] = {0x0E, 0x1F, 0xBE, 0, 0, 0xAC, 0x22, 0xC0, 0x74, 0x0B, 0x56, 0xB4, 0x0E, 0xBB, 7, 0, 0xCD, 0x10, 0x5E, 0xEB, 0xF0, 0x32, 0xE4, 0xCD, 0x16, 0xCD, 0x19, 0xEB, 0xFE};
    static const char WORDS[] = "\r\nThere's no DOS on this disk yet.\r\n";
    const uint32_t code = big ? 90 : 62;
    if (big) {
        const uint32_t clusters = (count - reserved - list * 2) / each;
        memset(s, 0, 512);
        put32(s, 0x41615252); put32(s + 484, 0x61417272); put32(s + 488, clusters - 1); put32(s + 492, 3); put32(s + 508, 0xAA550000);
        if (!put(start + 1, s) || !put(start + 7, s)) return false;
    }
    memset(s, 0, 512);
    s[0] = 0xEB; s[1] = uint8_t(code - 2); s[2] = 0x90;
    memcpy(s + 3, "MSDOS5.0", 8);
    put16(s + 11, 512); s[13] = uint8_t(each); put16(s + 14, reserved); s[16] = 2; put16(s + 17, root * 16);
    put16(s + 19, count < 65536 ? count : 0); s[21] = 0xF8; put16(s + 22, big ? 0 : list);
    put16(s + 24, uint32_t(shape.spt)); put16(s + 26, uint32_t(shape.heads)); put32(s + 28, start); put32(s + 32, count < 65536 ? 0 : count);
    if (big) { put32(s + 36, list); put32(s + 44, 2); put16(s + 48, 1); put16(s + 50, 6); }
    uint8_t* e = s + (big ? 64 : 36);
    e[0] = 0x80; e[2] = 0x29; put32(e + 3, start * 2654435761u ^ count); memcpy(e + 7, name, 11); memcpy(e + 18, big ? "FAT32   " : "FAT16   ", 8);
    memcpy(s + code, CODE, sizeof CODE);
    put16(s + code + 3, 0x7C00 + code + sizeof CODE);
    memcpy(s + code + sizeof CODE, WORDS, sizeof WORDS);
    s[510] = 0x55; s[511] = 0xAA;
    return (!big || put(start + 6, s)) && put(start, s);
}

bool blank(Put put, uint32_t n) {
    const Shape s = shape(n);
    n -= n % uint32_t(s.heads * s.spt);
    uint8_t t[512] = {};
    memcpy(t, PC_MBR, std::min<size_t>(sizeof PC_MBR, 0x1BE));
    entry(t, 0, uint32_t(s.spt), n - uint32_t(s.spt), s, true);
    return format(put, uint32_t(s.spt), n - uint32_t(s.spt), s, "DOS") && put(0, t);
}

Fat::Part spare(Fat::Sector io, uint32_t sectors) {
    Fat::Part p[4];
    uint32_t end = 0;
    bool slot = false;
    if (!Fat::parts(io, p)) return {};
    for (const Fat::Part& q : p) { end = std::max(end, q.start + q.count); slot |= !q.type; }
    end = (end + ALIGN - 1) / ALIGN * ALIGN;
    sectors = std::min(sectors, MOST);
    return !slot || end + WORTH > sectors ? Fat::Part{} : Fat::Part{end, sectors - end, 0};
}

bool divide(Fat& own, Fat& files, Fat::Sector io, uint32_t sectors, uint32_t biggest, uint32_t when) {
    Fat::Part p = spare(io, sectors), all[4];
    if (!p.count || !Fat::parts(io, all)) return false;
    p.count = std::min(p.count, biggest);
    through = io;
    const Shape s = shape(sectors);
    uint8_t t[512];
    if (!format([](uint32_t n, const uint8_t* b) { return through(n, const_cast<uint8_t*>(b), true); }, p.start, p.count, s, "FILES")) return false;
    if (!files.mountAt(io, p.start) || !carry(own, files, io, "", when) || !io(0, t, false)) return false;
    int n = 0;
    while (all[n].type) n++;
    entry(t, n, p.start, p.count, s, false);
    if (!io(0, t, true)) return false;
    clear(own, "");
    return true;
}

bool find(Fat& own, Fat& files, Fat::Sector io) {
    Fat::Part p[4];
    std::string s;
    if (Fat::parts(io, p)) for (int i = 0; i < 4; i++) for (int j = 0; p[i].fat() && j < 4; j++)
        if (j != i && p[j].fat() && own.mountAt(io, p[i].start) && own.read("", "POCKET.EXE", s, 1) && files.mountAt(io, p[j].start)) return true;
    own.mountAt(io, 0xFFFFFFFF);                     // none
    files.mount(io);
    return false;
}
}
