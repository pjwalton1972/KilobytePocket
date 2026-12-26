// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The files on a card: FAT12 and FAT16, one folder deep, with DOS's names or long ones (UTF-8). A file is written somewhere new
// before its old contents are let go, so that losing power leaves one or the other.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class Fat {
public:
    using Sector = bool (*)(uint32_t n, uint8_t* p, bool write);
    struct Entry { std::string name; uint32_t size, when; bool folder; };    // the long name if it has one. when: DOS's date and time
    static constexpr uint32_t BIGGEST = 1 << 20;

    bool mount(Sector s);                            // false: there's no card that it can read
    bool ready() const { return clusters != 0; }
    uint32_t freeKB();
    // folder is "" for the top one.
    bool list(const std::string& folder, std::vector<Entry>& out);
    bool read(const std::string& folder, const std::string& name, std::string& out, uint32_t most = BIGGEST);
    bool write(const std::string& folder, const std::string& name, const std::string& data, uint32_t when);
    bool remove(const std::string& folder, const std::string& name);
    bool makeFolder(const std::string& name, uint32_t when);

private:
    struct Place { uint32_t sector = 0; int at = 0; };
    Sector io = nullptr;
    uint32_t fatAt = 0, fatSize = 0, rootAt = 0, rootSectors = 0, dataAt = 0, clusters = 0, perCluster = 0, look = 2;
    int copies = 0;
    bool sixteen = true;
    uint32_t held = 0xFFFFFFFF;                      // which of the FAT's sectors is in table
    bool changed = false;
    uint8_t table[512], buffer[512];

    bool hold(uint32_t sector);
    bool flush();
    bool get(uint32_t cluster, uint32_t& v);
    bool set(uint32_t cluster, uint32_t v);
    uint32_t end() const { return sixteen ? 0xFFF8 : 0xFF8; }
    uint32_t sectorOf(uint32_t cluster) const { return dataAt + (cluster - 2) * perCluster; }
    bool allocate(uint32_t count, uint32_t& first);
    bool release(uint32_t first);
    // Goes through a folder's entries until f returns true. f may change the entry, saying so in dirty.
    template <class F> bool each(uint32_t folder, F f);
    bool folderStart(const std::string& name, uint32_t& cluster);
    bool find(uint32_t folder, const std::string& name, Place& p, uint8_t* entry);
    bool room(uint32_t folder, size_t n, std::vector<Place>& p);      // n of them, one after another
    bool forget(uint32_t folder, const Place& p);
};
