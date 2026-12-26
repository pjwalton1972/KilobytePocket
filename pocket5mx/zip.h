// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zip files, which is what .docx, .odt, .xlsx and .ods really are, and the XML inside them.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

uint32_t crc32(const uint8_t* p, size_t n);
// Undoes zlib's "raw" packing. False if it's damaged, or not exactly this big.
bool inflate(const uint8_t* p, size_t n, uint8_t* out, size_t size);
// The same, but a piece at a time to whatever's taking it, which can say that it's had enough.
bool inflate(const uint8_t* p, size_t n, bool (*sink)(void*, const uint8_t*, size_t), void* to);

class Unzip {
public:
    bool open(const std::string& file);              // which has to stay where it is
    bool has(std::string_view name) const;
    bool get(std::string_view name, std::string& out, size_t most) const;          // false if it isn't there, or it's damaged or too big
private:
    struct Part { std::string_view name; uint32_t at, packed, size, check; uint16_t way; };
    std::string_view all;
    std::vector<Part> parts;
};

// Makes one, with nothing squashed: it's quicker, and everything can read it.
class Zip {
public:
    explicit Zip(uint32_t dosTime) : when(dosTime) {}
    void add(std::string_view name, std::string_view data);
    std::string& done();
private:
    std::string out, list;
    uint32_t when;
    uint16_t count = 0;
};

// Goes through XML a piece at a time. Anything that opens is sure to be closed: <a/> is both.
class Xml {
public:
    explicit Xml(std::string_view s) : p(s.data()), end(s.data() + s.size()) {}
    enum Kind { OPEN, CLOSE, TEXT, END } kind = END;
    std::string_view name;                           // as it's written, with its prefix
    std::string_view raw;                            // TEXT: as it's written
    Kind next();
    bool is(std::string_view n) const { return name == n; }
    std::string at(std::string_view attribute) const;                       // "" if it isn't there
    bool has(std::string_view attribute) const;
    const char* place() const { return p; }
    void skip();                                     // to the end of what's just opened
    static void plain(std::string_view s, std::string& out);                // with &amp; and the like put right
    static void put(std::string& out, std::string_view s);                  // and the other way
private:
    const char *p, *end;
    std::string_view inside;                         // what's in the tag
    bool closing = false;
    bool find(std::string_view attribute, std::string_view& v) const;
};
