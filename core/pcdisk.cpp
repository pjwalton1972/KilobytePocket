// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pcdisk.h"
#include "pc_boot.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>

namespace pcdisk {

namespace {

void put16(uint8_t* p, unsigned v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t* p, uint32_t v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }
unsigned get16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t get32(const uint8_t* p) { return get16(p) | (uint32_t(get16(p + 2)) << 16); }

struct Node {
    std::string name;                         // 8.3, upper case
    std::vector<uint16_t> longName;           // if it's wanted and different
    size_t entries() const { return 1 + (longName.size() + 12) / 13; }
    bool dir = false;
    const std::vector<uint8_t>* data = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    std::vector<std::string> taken;
    uint32_t cluster = 0;
    Node* parent = nullptr;
};

struct Volume {
    uint8_t* base;                            // start of the volume (boot sector)
    uint32_t sectors;
    int spc, reserved, fats, rootEntries, spf, spt, heads;
    uint32_t hidden;
    uint8_t media;
    bool fat16;
    uint32_t dataStart() const { return uint32_t(reserved + fats * spf + rootEntries * 32 / 512); }
    uint32_t clusters() const { return (sectors - dataStart()) / spc; }
    uint32_t next = 2;
    std::vector<uint32_t> fat;
    uint8_t* sector(uint32_t s) { return base + size_t(s) * 512; }
    uint8_t* clusterPtr(uint32_t c) { return sector(dataStart() + (c - 2) * spc); }
};

constexpr uint16_t DOS_DATE = ((1990 - 1980) << 9) | (1 << 5) | 1, DOS_TIME = 12 << 11;

void dirEntry(uint8_t* e, const std::string& name83, uint8_t attr, uint32_t cluster, uint32_t size) {
    memset(e, ' ', 11);
    std::string base = name83, ext;
    size_t dot = name83.find('.');
    if (dot != std::string::npos && name83 != "." && name83 != "..") { base = name83.substr(0, dot); ext = name83.substr(dot + 1); }
    memcpy(e, base.data(), std::min<size_t>(8, base.size()));
    memcpy(e + 8, ext.data(), std::min<size_t>(3, ext.size()));
    e[11] = attr;
    memset(e + 12, 0, 10);
    put16(e + 22, DOS_TIME); put16(e + 24, DOS_DATE);
    put16(e + 26, cluster); put32(e + 28, size);
}

std::vector<uint16_t> utf16(const std::string& s) {
    std::vector<uint16_t> out;
    for (size_t i = 0; i < s.size() && out.size() < 250;) {
        const uint8_t c = uint8_t(s[i++]);
        const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        uint32_t u = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
        for (int k = 0; k < more && i < s.size(); k++) u = u << 6 | (uint8_t(s[i++]) & 63);
        if (u < 32 || (u < 128 && strchr("\"*/:<>?\\|", int(u)))) u = '_';
        if (u > 0xFFFF) { u -= 0x10000; out.push_back(uint16_t(0xD800 | u >> 10)); out.push_back(uint16_t(0xDC00 | (u & 0x3FF))); }
        else out.push_back(uint16_t(u));
    }
    return out;
}

std::string utf8(const std::vector<uint16_t>& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        uint32_t u = s[i];
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < s.size()) u = 0x10000 + ((u & 0x3FF) << 10) + (s[++i] & 0x3FF);
        if (u < 0x80) out += u < 32 || u == '/' || u == '\\' ? '_' : char(u);
        else if (u < 0x800) { out += char(0xC0 | u >> 6); out += char(0x80 | (u & 63)); }
        else if (u < 0x10000) { out += char(0xE0 | u >> 12); out += char(0x80 | (u >> 6 & 63)); out += char(0x80 | (u & 63)); }
        else { out += char(0xF0 | u >> 18); out += char(0x80 | (u >> 12 & 63)); out += char(0x80 | (u >> 6 & 63)); out += char(0x80 | (u & 63)); }
    }
    return out == "." || out == ".." ? "_" : out;
}

constexpr uint8_t LONG_PLACES[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

// A long name's entries, which go before the ordinary one.
uint8_t* longEntries(uint8_t* e, const std::vector<uint16_t>& name, const std::string& name83) {
    uint8_t short11[32];
    dirEntry(short11, name83, 0, 0, 0);
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = uint8_t((sum >> 1 | sum << 7) + short11[i]);
    const size_t n = (name.size() + 12) / 13;
    for (size_t part = n; part-- > 0; e += 32) {
        memset(e, 0, 32);
        e[0] = uint8_t((part + 1) | (part == n - 1 ? 0x40 : 0));
        e[11] = 0x0F;
        e[13] = sum;
        for (size_t i = 0; i < 13; i++) { const size_t k = part * 13 + i; put16(e + LONG_PLACES[i], k < name.size() ? name[k] : k == name.size() ? 0 : 0xFFFF); }
    }
    return e;
}

bool allocate(Volume& v, uint32_t bytes, uint32_t& first) {
    uint32_t csize = uint32_t(v.spc) * 512;
    uint32_t n = (bytes + csize - 1) / csize;
    if (n == 0) { first = 0; return true; }
    if (v.next + n > v.clusters() + 2) return false;
    first = v.next;
    for (uint32_t i = 0; i < n; i++) v.fat[v.next + i] = (i + 1 < n) ? v.next + i + 1 : 0xFFFF;
    v.next += n;
    return true;
}

bool writeTree(Volume& v, Node& dir, bool root, uint8_t* rootArea, std::string& err) {
    // Directory contents: entries for each child (and . and .. for subdirectories)
    size_t count = root ? 0 : 2;
    for (auto& k : dir.kids) count += k->entries();
    std::vector<uint8_t> buf((count + 1) * 32, 0);
    size_t i = 0;
    if (!root) {
        dirEntry(&buf[0], ".", 0x10, dir.cluster, 0);
        dirEntry(&buf[32], "..", 0x10, dir.parent && dir.parent->parent ? dir.parent->cluster : 0, 0);
        i = 2;
    }
    // Allocate children first so their clusters are known.
    for (auto& k : dir.kids) {
        if (k->dir) {
            size_t entries = 3;
            for (auto& g : k->kids) entries += g->entries();
            if (!allocate(v, uint32_t(entries * 32), k->cluster)) { err = "Too many files for the disk"; return false; }
        } else {
            if (!allocate(v, uint32_t(k->data->size()), k->cluster)) { err = "The files don't fit on the disk"; return false; }
            if (k->cluster) memcpy(v.clusterPtr(k->cluster), k->data->data(), k->data->size());
        }
    }
    for (auto& k : dir.kids) {
        uint8_t attr = k->dir ? 0x10 : 0x20;
        if (root && (k->name == "KERNEL.SYS" || k->name == "POCKET.LDD")) attr = 0x27;      // hidden, so they're not in the way
        if (root && (k->name == "COMMAND.COM" || k->name == "POCKET.EXE")) attr = 0x21;          // DEL leaves these alone
        if (!k->longName.empty()) i = size_t(longEntries(&buf[i * 32], k->longName, k->name) - buf.data()) / 32;
        dirEntry(&buf[i * 32], k->name, attr, k->cluster, k->dir ? 0 : uint32_t(k->data->size()));
        i++;
    }
    if (root) {
        if (count > size_t(v.rootEntries)) { err = "Too many files in the top folder"; return false; }
        memcpy(rootArea, buf.data(), count * 32);
    } else {
        memcpy(v.clusterPtr(dir.cluster), buf.data(), count * 32);
    }
    for (auto& k : dir.kids) if (k->dir && !writeTree(v, *k, false, nullptr, err)) return false;
    return true;
}

bool buildTree(Node& root, const std::vector<File>& files, bool longNames) {
    // KERNEL.SYS and COMMAND.COM first: the FreeDOS boot sector finds the kernel anywhere,
    // but old DOS boot sectors want the system files to lead the root directory.
    std::vector<const File*> order;
    for (auto& f : files) { std::string u = f.path; for (auto& c : u) c = char(toupper(c)); if (u == "KERNEL.SYS") order.push_back(&f); }
    for (auto& f : files) { std::string u = f.path; for (auto& c : u) c = char(toupper(c)); if (u == "COMMAND.COM") order.push_back(&f); }
    for (auto& f : files) { std::string u = f.path; for (auto& c : u) c = char(toupper(c)); if (u != "KERNEL.SYS" && u != "COMMAND.COM") order.push_back(&f); }
    std::map<std::string, Node*> dirs;
    for (const File* f : order) {
        Node* cur = &root;
        std::string path = f->path;
        size_t pos = 0;
        while (true) {
            size_t slash = path.find_first_of("/\\", pos);
            std::string part = path.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
            pos = slash == std::string::npos ? std::string::npos : slash + 1;
            if (part.empty()) { if (pos == std::string::npos) break; continue; }
            if (pos == std::string::npos) {
                auto n = std::make_unique<Node>();
                n->name = shortName(part, cur->taken);
                if (longNames && part != n->name) n->longName = utf16(part);
                n->data = &f->data;
                n->parent = cur;
                cur->kids.push_back(std::move(n));
                break;
            }
            // Folder
            std::string key;
            for (Node* p = cur; p; p = p->parent) key = p->name + "/" + key;
            std::string up = part; for (auto& c : up) c = char(toupper(c));
            key += up;
            auto it = dirs.find(key);
            if (it != dirs.end()) { cur = it->second; continue; }
            auto n = std::make_unique<Node>();
            n->name = shortName(part, cur->taken);
            if (longNames && part != n->name) n->longName = utf16(part);
            n->dir = true;
            n->parent = cur;
            Node* raw = n.get();
            cur->kids.push_back(std::move(n));
            dirs[key] = raw;
            cur = raw;
        }
    }
    return true;
}

void writeBpb(uint8_t* bs, const Volume& v, const std::string& label, bool hard) {
    memcpy(bs + 3, "FreeDOS ", 8);
    put16(bs + 11, 512);
    bs[13] = uint8_t(v.spc);
    put16(bs + 14, unsigned(v.reserved));
    bs[16] = uint8_t(v.fats);
    put16(bs + 17, unsigned(v.rootEntries));
    put16(bs + 19, v.sectors < 65536 ? v.sectors : 0);
    bs[21] = v.media;
    put16(bs + 22, unsigned(v.spf));
    put16(bs + 24, unsigned(v.spt));
    put16(bs + 26, unsigned(v.heads));
    put32(bs + 28, v.hidden);
    put32(bs + 32, v.sectors < 65536 ? 0 : v.sectors);
    bs[36] = hard ? 0x80 : 0x00;
    bs[37] = 0;
    bs[38] = 0x29;
    put32(bs + 39, 0x4B445544);
    std::string l = label.substr(0, 11);
    for (auto& c : l) c = char(toupper(c));
    l.resize(11, ' ');
    memcpy(bs + 43, l.data(), 11);
    memcpy(bs + 54, v.fat16 ? "FAT16   " : "FAT12   ", 8);
}

bool format(Volume& v, const std::vector<File>& files, const std::string& label, bool hard, std::string& err, bool longNames = false) {
    uint8_t* bs = v.base;
    memcpy(bs, v.fat16 ? PC_BOOT_FAT16 : PC_BOOT_FAT12, 512);
    writeBpb(bs, v, label, hard);
    v.fat.assign(v.clusters() + 2, 0);
    v.fat[0] = 0xFF00u | v.media; v.fat[1] = 0xFFFF;
    Node root;
    buildTree(root, files, longNames);
    uint8_t* rootArea = v.sector(uint32_t(v.reserved + v.fats * v.spf));
    // Volume label entry
    std::vector<uint8_t> rootBuf;
    if (!writeTree(v, root, true, rootArea, err)) return false;
    // Move entries along one to make room for the label
    size_t used = 0;
    while (used < size_t(v.rootEntries) && rootArea[used * 32]) used++;
    if (used < size_t(v.rootEntries)) {
        memmove(rootArea + 32, rootArea, used * 32);
        std::string l = label.substr(0, 11); for (auto& c : l) c = char(toupper(c)); l.resize(11, ' ');
        memset(rootArea, 0, 32);
        memcpy(rootArea, l.data(), 11);
        rootArea[11] = 0x08;
        put16(rootArea + 22, DOS_TIME); put16(rootArea + 24, DOS_DATE);
    }
    // FATs
    for (int f = 0; f < v.fats; f++) {
        uint8_t* p = v.sector(uint32_t(v.reserved + f * v.spf));
        for (uint32_t c = 0; c < v.fat.size(); c++) {
            uint32_t val = v.fat[c];
            if (v.fat16) put16(p + c * 2, val);
            else {
                uint32_t o = c * 3 / 2;
                if (o + 1 >= uint32_t(v.spf) * 512) break;
                val &= 0xFFF;
                if (c & 1) { p[o] = uint8_t((p[o] & 0x0F) | (val << 4)); p[o + 1] = uint8_t(val >> 4); }
                else { p[o] = uint8_t(val); p[o + 1] = uint8_t((p[o + 1] & 0xF0) | (val >> 8)); }
            }
        }
    }
    return true;
}

}  // namespace

std::string shortName(const std::string& name, std::vector<std::string>& taken) {
    auto clean = [](const std::string& s, size_t max) {
        std::string out;
        for (char c : s) {
            unsigned char u = static_cast<unsigned char>(c);
            if (u <= ' ' || c == '.' || c == '"' || c == '*' || c == '+' || c == ',' || c == '/' || c == ':' ||
                c == ';' || c == '<' || c == '=' || c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' || c == '|' || u >= 0x80)
                continue;
            out += char(toupper(c));
        }
        if (out.size() > max) out.resize(max);
        return out;
    };
    size_t dot = name.rfind('.');
    std::string base = clean(dot == std::string::npos || dot == 0 ? name : name.substr(0, dot), 255);
    std::string ext = dot == std::string::npos || dot == 0 ? "" : clean(name.substr(dot + 1), 3);
    if (base.empty()) base = "FILE";
    bool lossy = base.size() > 8;
    std::string b8 = base.substr(0, 8);
    auto full = [&](const std::string& b) { return ext.empty() ? b : b + "." + ext; };
    std::string candidate = full(b8);
    bool clash = std::find(taken.begin(), taken.end(), candidate) != taken.end();
    for (int n = 1; (lossy || clash) && n < 100000; n++) {
        std::string suffix = "~" + std::to_string(n);
        std::string b = base.substr(0, std::min<size_t>(base.size(), 8 - suffix.size())) + suffix;
        candidate = full(b);
        clash = std::find(taken.begin(), taken.end(), candidate) != taken.end();
        lossy = false;
        if (!clash) break;
    }
    taken.push_back(candidate);
    return candidate;
}

std::vector<uint8_t> makeFloppy(size_t bytes, const std::vector<File>& files, const std::string& label, std::string& err) {
    struct F { size_t size; int spc, root, spf, spt, heads; uint8_t media; };
    static const F FORMATS[] = {
        {163840, 1, 64, 1, 8, 1, 0xFE}, {184320, 1, 64, 2, 9, 1, 0xFC}, {327680, 2, 112, 1, 8, 2, 0xFF},
        {368640, 2, 112, 2, 9, 2, 0xFD}, {737280, 2, 112, 3, 9, 2, 0xF9}, {1228800, 1, 224, 7, 15, 2, 0xF9},
        {1474560, 1, 224, 9, 18, 2, 0xF0},
    };
    const F* fmt = nullptr;
    for (auto& f : FORMATS) if (f.size == bytes) fmt = &f;
    if (!fmt) { err = "Unsupported floppy size"; return {}; }
    std::vector<uint8_t> img(bytes, 0);
    Volume v{};
    v.base = img.data();
    v.sectors = uint32_t(bytes / 512);
    v.spc = fmt->spc; v.reserved = 1; v.fats = 2; v.rootEntries = fmt->root; v.spf = fmt->spf;
    v.spt = fmt->spt; v.heads = fmt->heads; v.hidden = 0; v.media = fmt->media; v.fat16 = false;
    if (!format(v, files, label, false, err)) return {};
    return img;
}

// Makes a part of a disk from start to its end.
static bool makePart(std::vector<uint8_t>& img, int n, uint32_t start, const std::vector<File>& files, const std::string& label, std::string& err, bool longNames) {
    const uint32_t heads = 16, spt = 63, end = uint32_t(img.size() / 512) - 1, count = end + 1 - start;
    uint8_t* e = &img[size_t(0x1BE + n * 16)];
    auto place = [&](uint8_t* p, uint32_t at) { const uint32_t c = at / (heads * spt); p[0] = uint8_t(at / spt % heads); p[1] = uint8_t((at % spt + 1) | (c >> 2 & 0xC0)); p[2] = uint8_t(c); };
    e[0] = n ? 0 : 0x80;
    place(e + 1, start);
    e[4] = count < 65536 ? 0x04 : 0x06;
    place(e + 5, end);
    put32(e + 8, start);
    put32(e + 12, count);
    Volume v{};
    v.base = img.data() + size_t(start) * 512;
    v.sectors = count;
    v.reserved = 1; v.fats = 2; v.rootEntries = 512; v.spt = int(spt); v.heads = int(heads);
    v.hidden = start; v.media = 0xF8; v.fat16 = true;
    v.spc = 4;
    while (count / v.spc > 65000) v.spc *= 2;
    uint32_t clusters = count / v.spc;
    v.spf = int((clusters + 2) * 2 / 512 + 1);
    return format(v, files, label, true, err, longNames);
}

std::vector<uint8_t> makeHardDisk(int sizeMB, const std::vector<File>& files, const std::string& label, std::string& err, bool longNames) {
    if (sizeMB < 10 || sizeMB > 500) { err = "Hard disks can be 10 to 500 MB"; return {}; }
    const size_t track = 63 * 512, cylinder = 16 * track;
    std::vector<uint8_t> img(size_t(sizeMB) * 1024 * 1024 / cylinder * cylinder, 0);
    // MBR with one active partition from track 1 to the end
    memcpy(img.data(), PC_MBR, sizeof PC_MBR);
    img[510] = 0x55; img[511] = 0xAA;
    if (!makePart(img, 0, 63, files, label, err, longNames)) return {};
    return img;
}

bool addPart(std::vector<uint8_t>& img, int sizeMB, const std::vector<File>& files, const std::string& label, std::string& err) {
    const uint32_t start = uint32_t((img.size() / 512 + 2047) / 2048 * 2048);
    if (sizeMB < 10 || img.size() < 512 || img[0x1BE + 16 + 4]) { err = "It can't have another part"; return false; }
    img.resize(size_t(start) * 512 + (size_t(sizeMB) << 20), 0);
    return makePart(img, 1, start, files, label, err, true);
}

bool listFiles(const std::vector<uint8_t>& image, std::vector<File>& out, bool withData, bool longNames) {
    if (image.size() < 1024) return false;
    size_t base = 0;
    // A hard disk: find the first FAT partition, or the last if the first is only Pocket's own (pocket5mx/disks.h)
    if (image[510] == 0x55 && image[511] == 0xAA && !(image[0] == 0xEB || image[0] == 0xE9)) {
        for (int p = 0; p < 4; p++) {
            const uint8_t* e = &image[0x1BE + p * 16];
            if (e[4] == 0x01 || e[4] == 0x04 || e[4] == 0x06 || e[4] == 0x0E) { base = size_t(get32(e + 8)) * 512; if (base + 512 > image.size() || (memcmp(&image[base + 43], "POCKET     ", 11) && memcmp(&image[base + 43], "PSIREN     ", 11))) break; }
        }
    }
    if (base + 512 > image.size()) return false;
    const uint8_t* bs = &image[base];
    unsigned bps = get16(bs + 11), spc = bs[13], res = get16(bs + 14), fats = bs[16], rootN = get16(bs + 17);
    uint32_t total = get16(bs + 19) ? get16(bs + 19) : get32(bs + 32);
    unsigned spf = get16(bs + 22);
    if (bps != 512 || spc == 0 || fats == 0 || fats > 2 || spf == 0 || rootN == 0) return false;
    uint32_t rootSec = res + fats * spf, dataSec = rootSec + (rootN * 32 + 511) / 512;
    if (total <= dataSec) return false;
    uint32_t clusters = (total - dataSec) / spc;
    bool fat16 = clusters >= 4085;
    auto fatEntry = [&](uint32_t c) -> uint32_t {
        size_t f = base + size_t(res) * 512;
        if (fat16) { size_t o = f + c * 2; return o + 1 < image.size() ? get16(&image[o]) : 0xFFFF; }
        size_t o = f + c * 3 / 2;
        if (o + 1 >= image.size()) return 0xFFF;
        unsigned v = get16(&image[o]);
        return (c & 1) ? (v >> 4) : (v & 0xFFF);
    };
    auto readChain = [&](uint32_t c, uint32_t size, bool isDir) {
        std::vector<uint8_t> data;
        uint32_t end = fat16 ? 0xFFF8 : 0xFF8;
        int guard = 0;
        while (c >= 2 && c < end && guard++ < 70000) {
            size_t off = base + (size_t(dataSec) + size_t(c - 2) * spc) * 512;
            if (off + size_t(spc) * 512 > image.size()) break;
            data.insert(data.end(), image.begin() + long(off), image.begin() + long(off + size_t(spc) * 512));
            if (!isDir && data.size() >= size) break;
            c = fatEntry(c);
        }
        if (!isDir && data.size() > size) data.resize(size);
        return data;
    };
    struct Dir { std::vector<uint8_t> bytes; std::string prefix; int depth; };
    std::vector<Dir> stack;
    Dir root;
    size_t ro = base + size_t(rootSec) * 512;
    if (ro + rootN * 32 > image.size()) return false;
    root.bytes.assign(image.begin() + long(ro), image.begin() + long(ro + rootN * 32));
    root.depth = 0;
    stack.push_back(std::move(root));
    while (!stack.empty()) {
        Dir d = std::move(stack.back());
        stack.pop_back();
        std::vector<uint16_t> longer;
        for (size_t i = 0; i + 32 <= d.bytes.size(); i += 32) {
            const uint8_t* e = &d.bytes[i];
            if (e[0] == 0) break;
            if (longNames && e[11] == 0x0F && e[0] != 0xE5) {
                // Its parts come last first.
                if (e[0] & 0x40) longer.clear();
                std::vector<uint16_t> part;
                for (int k : LONG_PLACES) { const unsigned u = get16(e + k); if (!u || u == 0xFFFF) break; part.push_back(uint16_t(u)); }
                longer.insert(longer.begin(), part.begin(), part.end());
                continue;
            }
            if (e[0] == 0xE5 || e[0] == '.' || (e[11] & 0x08) || e[11] == 0x0F) { longer.clear(); continue; }
            std::string name;
            for (int k = 0; k < 8 && e[k] != ' '; k++) name += char(e[k]);
            std::string ext;
            for (int k = 8; k < 11 && e[k] != ' '; k++) ext += char(e[k]);
            if (!ext.empty()) name += "." + ext;
            if (!longer.empty()) { name = utf8(longer); longer.clear(); }
            uint32_t cl = get16(e + 26), size = get32(e + 28);
            if (e[11] & 0x10) {
                if (d.depth < 8) {
                    Dir sub;
                    sub.bytes = readChain(cl, 0, true);
                    sub.prefix = d.prefix + name + "/";
                    sub.depth = d.depth + 1;
                    stack.push_back(std::move(sub));
                }
            } else {
                File f;
                f.path = d.prefix + name;
                if (withData) f.data = readChain(cl, size, false);
                else f.data.resize(0);
                out.push_back(std::move(f));
            }
        }
    }
    return true;
}

}  // namespace pcdisk
