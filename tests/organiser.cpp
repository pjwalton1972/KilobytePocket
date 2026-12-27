// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Does to a diary or an address book what the Psion does when something's changed: reads all of it, and writes it again.
// organiser diary|contacts < FILE > FILE, or with things to do: add TEXT DAY FROM TO, text OLD NEW, delete TEXT, skip TEXT DAY,
// set NAME SLOT VALUE. For Kilobyte Pocket Link's own tests, which want to know what that does to what it gives a Psion.
#include "../pocket5mx/calendar.h"
#include "../pocket5mx/vcard.h"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <iterator>

int main(int argc, char** argv) {
    std::string in((std::istreambuf_iterator<char>(std::cin)), {});
    auto day = [](const char* s) { const int n = atoi(s); return calendar::dayOf(n / 10000, n / 100 % 100 - 1, n % 100); };
    if (std::string(argv[1]) == "diary") {
        calendar::Diary d;
        if (!in.empty() && !d.parse(in)) { fprintf(stderr, "that isn't a calendar\n"); return 1; }
        for (int i = 2; i < argc; i++) {
            const std::string a = argv[i];
            auto find = [&](const char* t) -> calendar::Entry& { for (auto& e : d.entries) if (e.text == t) return e; fprintf(stderr, "there's no %s\n", t); exit(1); };
            if (a == "add") { calendar::Entry e; e.text = argv[++i]; e.day = day(argv[++i]); e.from = atoi(argv[++i]); e.to = atoi(argv[++i]); e.uid = d.freshId(800000000u + unsigned(i)); d.entries.push_back(e); }
            else if (a == "text") { auto& e = find(argv[++i]); if (e.fixed) { fprintf(stderr, "it's fixed\n"); return 1; } e.text = argv[++i]; }
            else if (a == "time") { auto& e = find(argv[++i]); if (e.fixed) { fprintf(stderr, "it's fixed\n"); return 1; } e.day = day(argv[++i]); e.from = atoi(argv[++i]); e.to = atoi(argv[++i]); }
            else if (a == "alarm") { auto& e = find(argv[++i]); e.alarm = atoi(argv[++i]); }
            else if (a == "skip") { auto& e = find(argv[++i]); e.except.push_back(day(argv[++i])); }
            else if (a == "delete") { auto& e = find(argv[++i]); d.entries.erase(d.entries.begin() + (&e - d.entries.data())); }
            else if (a == "list") { for (auto& e : d.entries) { const auto t = calendar::dateOf(e.day); fprintf(stderr, "%04d%02d%02d %d %d %s%s\n", t.year, t.month + 1, t.day, e.from, e.to, e.text.c_str(), e.fixed ? " (fixed)" : ""); } }
            else return 2;
        }
        std::cout << d.format(800000000u);
        return 0;
    }
    vcard::Book b;
    if (!b.parse(in)) { fprintf(stderr, "that isn't an address book\n"); return 1; }
    for (int i = 2; i < argc; i++) {
        const std::string a = argv[i];
        auto find = [&](const char* t) { for (size_t k = 0; k < b.cards.size(); k++) if (b.cards[k].shown == t) return k; fprintf(stderr, "there's no %s\n", t); exit(1); };
        if (a == "set") { auto& c = b.cards[find(argv[++i])]; const int s = atoi(argv[++i]); if (!c.set(vcard::Slot(s), argv[++i])) return 1; c.tidy(); }
        else if (a == "add") { vcard::Card c; c.lines.push_back({"VERSION:3.0\r\n", "VERSION", "", ""}); c.set(vcard::NAME, argv[++i]); c.set(vcard::MOBILE, argv[++i]); c.tidy(); b.cards.push_back(c); }
        else if (a == "delete") b.cards.erase(b.cards.begin() + long(find(argv[++i])));
        else return 2;
    }
    b.sort();
    std::cout << b.format();
}
