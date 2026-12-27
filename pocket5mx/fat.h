// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The files on a card: FAT12, FAT16 and FAT32, with DOS's names or long ones (UTF-8), and folders like "DOS/GAMES". A file is written somewhere new
// before its old contents are let go, so that losing power leaves one or the other.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class Fat {
public:
    using Sector = bool (*)(uint32_t n, uint8_t* p, bool write);
    struct Entry { std::string name; uint32_t size, when; bool folder; std::string dos; };    // the long name if it has one. when: DOS's date and time. dos: its short name
    static constexpr uint32_t BIGGEST = 1 << 20;     // that's read or written all at once
    struct Part { uint32_t start = 0, count = 0; uint8_t type = 0; bool fat() const { return type == 1 || type == 4 || type == 6 || type == 0x0B || type == 0x0C || type == 0x0E; } };
    // Where a file is on the card, for changing it where it is.
    struct Run { uint32_t first, sector, count; };
    struct Whole { uint32_t size = 0; std::vector<Run> runs; uint32_t at(uint32_t n) const; bool has(uint32_t sector) const; };       // at: its sector n, or 0

    static bool parts(Sector s, Part (&p)[4]);       // false: it isn't in parts
    bool mount(Sector s);                            // the first one it can read. false: there isn't one
    bool mountAt(Sector s, uint32_t start);
    bool again() { return mountAt(io, began); }      // if something else may have written to it
    bool startsAt(uint32_t s) const { return ready() && began == s; }
    bool ready() const { return clusters != 0; }
    bool raw(uint32_t sector, uint8_t* p, bool write) { return io(sector, p, write); }       // what Whole says
    uint32_t freeKB();
    // folder is "" for the top one.
    bool list(const std::string& folder, std::vector<Entry>& out);
    bool read(const std::string& folder, const std::string& name, std::string& out, uint32_t most = BIGGEST);
    bool write(const std::string& folder, const std::string& name, const std::string& data, uint32_t when);
    bool remove(const std::string& folder, const std::string& name);
    bool makeFolder(const std::string& name, uint32_t when);
    bool removeFolder(const std::string& name);      // if there's nothing in it
    // Gives something another name, and another folder if it's a file. If there's a file with that name already, it's gone once this is done.
    // over: even if it's marked as not to be changed, and then this gets its marks.
    bool move(const std::string& folder, const std::string& name, const std::string& toFolder, const std::string& toName, bool over = false);
    bool open(const std::string& folder, const std::string& name, Whole& w);
    bool touch(const std::string& folder, const std::string& name, uint32_t when);       // it was changed then
    bool create(const std::string& folder, const std::string& name, uint32_t size, uint32_t when, Whole& w);       // with whatever was there before in it

private:
    struct Place { uint32_t sector = 0; int at = 0; };
    Sector io = nullptr;
    uint32_t began = 0, fatAt = 0, fatSize = 0, rootAt = 0, rootSectors = 0, dataAt = 0, clusters = 0, perCluster = 0, look = 2;
    uint32_t rootCluster = 0, infoAt = 0, unused = UNKNOWN;      // FAT32's: where the top folder and the note of what's free are
    static constexpr uint32_t UNKNOWN = 0xFFFFFFFF;
    int copies = 0, bits = 16;
    uint32_t held = 0xFFFFFFFF;                      // which of the FAT's sectors is in table
    bool changed = false;
    uint8_t table[512], buffer[512];

    bool hold(uint32_t sector);
    bool flush();
    bool get(uint32_t cluster, uint32_t& v);
    bool set(uint32_t cluster, uint32_t v);
    uint32_t sectorOf(uint32_t cluster) const { return dataAt + (cluster - 2) * perCluster; }
    bool allocate(uint32_t count, uint32_t& first);
    bool release(uint32_t first);
    bool noted(bool good);                           // writes down what's free, if there's somewhere for it
    bool put(const std::string& folder, const std::string& name, const char* data, uint32_t size, uint32_t when);
    bool named(uint32_t folder, const std::string& name, uint8_t* packed, std::vector<uint16_t>& whole);
    bool enter(const uint8_t* packed, const std::vector<uint16_t>& whole, const std::vector<Place>& places);
    bool chain(uint32_t first, uint32_t size, Whole& w);
    static uint32_t startOf(const uint8_t* e) { return uint32_t(e[26] | e[27] << 8) | uint32_t(e[20] | e[21] << 8) << 16; }
    // Goes through a folder's entries until f returns true. f may change the entry, saying so in dirty.
    template <class F> bool each(uint32_t folder, F f);
    bool folderStart(const std::string& name, uint32_t& cluster);
    bool find(uint32_t folder, const std::string& name, Place& p, uint8_t* entry);
    bool room(uint32_t folder, size_t n, std::vector<Place>& p);      // n of them, one after another
    bool forget(uint32_t folder, const Place& p);
};
