// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// An address book, as vCard files (.vcf) have them: 2.1, 3.0 or 4.0. Any line that hasn't been changed here is written
// back exactly as it was, whether it's understood or not.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vcard {
enum Slot { NAME, COMPANY, MOBILE, HOME, WORK, BIRTHDAY, EMAIL, ADDRESS, NOTE, SLOTS };

struct Line { std::string raw, name, types, value; };        // name and types are in capitals; value's been made readable

class Card {
public:
    std::vector<Line> lines;
    std::string shown, sorted;                       // its name, and the same made easy to sort and search
    std::string get(Slot s) const;                   // a birthday comes as 25/12/1970, or 25/12
    bool set(Slot s, const std::string& text);       // false if it's no good: a birthday that isn't a date
    std::vector<std::pair<std::string, std::string>> all() const;               // everything there is to show, with what it is
    bool has(std::string_view find) const;           // find: from simple()
    void tidy();                                     // after a change
private:
    int find(Slot s) const;
    int version() const;                             // 21, 30 or 40
    void put(int at, const char* name, const char* type, const std::string& value, bool structured);
};

struct Book {
    std::vector<Card> cards;
    bool parse(std::string_view file);               // false if there are none in it, and it isn't empty
    std::string format() const;
    void sort();
};
std::string simple(std::string_view s);              // small letters without accents
}
