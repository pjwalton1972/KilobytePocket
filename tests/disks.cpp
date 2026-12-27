// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Divides a card in two, and formats parts of all sizes: disks CARD.img [OUT.img MEGABYTES]
#include "../pocket5mx/disks.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

static std::map<uint32_t, std::vector<uint8_t>> disk;       // what isn't there has never been written
static uint32_t sectors;
static long left = -1;
static bool io(uint32_t n, uint8_t* p, bool write) {
    if (n >= sectors) return false;
    if (write) { if (!left) return false; if (left > 0) left--; disk[n].assign(p, p + 512); return true; }
    if (auto i = disk.find(n); i != disk.end()) memcpy(p, i->second.data(), 512); else memset(p, 0xE5, 512);
    return true;
}
static bool put(uint32_t n, const uint8_t* p) { return io(n, const_cast<uint8_t*>(p), true); }
#define CHECK(x) do { if (!(x)) { printf("%s is wrong, at %u sectors\n", #x, sectors); return 1; } } while (0)

int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    const std::string card(std::istreambuf_iterator<char>(f), {});
    std::string some(300000, 0), s;
    for (size_t i = 0; i < some.size(); i++) some[i] = char(i * 7 + i / 251);
    std::vector<uint32_t> sizes = {128 << 11, 256 << 11, 512 << 11, 1000 << 11, 2047 << 11, 2100 << 11, 3800u << 11, 7600u << 11, 15000u << 11};
    if (argc > 3) sizes = {uint32_t(atoi(argv[3])) << 11};
    for (uint32_t size : sizes) for (int half = 2; half >= 0; half--) {
        disk.clear(); sectors = size; left = -1;
        for (size_t i = 0; i * 512 < card.size(); i++) disk[uint32_t(i)].assign(card.begin() + long(i * 512), card.begin() + long(i * 512 + 512));
        static Fat own, files;
        CHECK(!disks::find(own, files, io) && files.ready() && !own.ready());
        CHECK(files.makeFolder("NOTES", 1) && files.makeFolder("DOS", 1) && files.makeFolder("DOS/A long one", 1) && files.write("DOS/A long one", "A long name.txt", "deep", 1) && files.write("NOTES", "A.TXT", some, 1) && files.write("", "POCKET.SET", "set", 1));
        if (half) {                                  // the power goes: everything has to be where it was, or all of it moved
            left = half == 1 ? 300 : 1900 + size % 1000;
            disks::divide(files, own, io, size, disks::MOST, 2);
            left = -1;
            disks::find(own, files, io);
            CHECK(files.read("NOTES", "A.TXT", s) && s == some && files.read("DOS/A long one", "A long name.txt", s) && s == "deep");
            continue;
        }
        const uint32_t biggest = size == (3800u << 11) && argc < 4 ? disks::SIXTEEN : disks::MOST;
        CHECK(disks::spare(io, size).count);
        CHECK(disks::divide(files, own, io, size, biggest, 2));
        CHECK(disks::find(own, files, io));
        CHECK(own.read("", "POCKET.SET", s) && s == "set" && !files.read("", "POCKET.SET", s) && own.read("", "POCKET.EXE", s, 8) && !files.read("", "POCKET.EXE", s, 8));
        CHECK(own.read("", "COMMAND.COM", s) && files.read("", "COMMAND.COM", s) && !own.read("NOTES", "A.TXT", s));
        CHECK(files.read("NOTES", "A.TXT", s) && s == some && files.read("DOS/A long one", "A long name.txt", s) && s == "deep");
        CHECK(files.freeKB() > (std::min(size, disks::MOST) - 40960) / 2 * 9 / 10 || biggest == disks::SIXTEEN);
        // A disk for DOS, in a file.
        static Fat::Whole w;
        static Fat inside;
        CHECK(files.makeFolder("DISKS", 3) && files.create("DISKS", "MY DOS.IMG", 30 << 20, 3, w));
        CHECK(disks::blank([](uint32_t n, const uint8_t* p) { return put(w.at(n), p); }, 30 << 11));
        CHECK(inside.mount([](uint32_t n, uint8_t* p, bool write) { return w.at(n) && io(w.at(n), p, write); }) && inside.write("", "A.TXT", some, 1) && inside.read("", "A.TXT", s) && s == some);
        printf("%u MB: %u KB free of its files' part\n", size >> 11, files.freeKB());
    }
    if (argc > 3) {
        FILE* o = fopen(argv[2], "wb");
        for (auto& [n, b] : disk) { fseek(o, long(n) * 512, SEEK_SET); fwrite(b.data(), 1, 512, o); }
        fseek(o, long(sectors) * 512 - 1, SEEK_SET); fputc(0, o); fclose(o);
    }
}
