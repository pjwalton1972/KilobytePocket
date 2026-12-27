// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The mail that's on the card, in the folder MAIL: what's in each box, the messages, and what's been written here. The web
// server (server/mail.py) looks after the accounts themselves, and says what's new.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
class Fat;

struct Post {
    enum Flag : uint8_t { SEEN = 1, STAR = 2, ANSWERED = 4 };
    // What's been done here that the mail server hasn't been told. GONE and FILED messages aren't shown.
    enum Do : uint8_t { DO_SEEN = 1, DO_STAR = 2, GONE = 4, FILED = 8, MOVED = 16 };
    struct Message {
        uint32_t uid = 0, date = 0, size = 0;        // date: seconds since 1970, by the clock here
        uint8_t flags = 0, files = 0, todo = 0, told = 0;       // told: which of todo is on its way
        std::string who, address, subject, to;       // to: where it's being moved
        bool hidden() const { return todo & (GONE | FILED | MOVED); }
    };
    struct Account { std::string id, address, name, sign; };
    struct Box {
        std::string account, folder;
        uint32_t valid = 0, total = 0;               // valid: the server's word for whether uids are still the same ones
        char letter = 'A';                           // what its files start with
        std::vector<Message> messages;               // newest first
        bool changed = false;
        int unread() const;
        bool inbox() const;
        int find(uint32_t uid) const;
    };
    struct Whole { std::string to, cc, subject, id, reply, page; };                                  // the rest of a message. page: as Page wants it, packed
    // Something written here: its headers, and its words. The files with it are named as FOLDER/NAME.
    struct Letter {
        std::string account, to, cc, bcc, subject, answers, answersId, text, id;                     // answers: the uid and so on of what it's about
        std::vector<std::string> files;
        std::string format() const;
        bool parse(const std::string& s);
        bool empty() const { return to.empty() && cc.empty() && bcc.empty() && subject.empty() && files.empty() && text.find_first_not_of(" \n") == std::string::npos; }
    };
    enum Shelf { DRAFTS, WAITING, SENT, SHELVES };
    struct Kept { std::string name, to, subject, wrong; uint32_t when; };        // wrong: why it didn't go

    explicit Post(Fat& f) : card(f) {}
    std::vector<Account> accounts;
    std::vector<Box> boxes;
    std::vector<Kept> shelf[SHELVES];                // newest first
    int keep = 100;                                  // how many of each box's are here
    int every = 0;                                   // how often to look for more by itself, in minutes, or 0 for never
    void look(int minutes) { every = minutes; listChanged = true; save(); }

    void load();
    bool save();                                     // what's changed of it
    bool failed = false;                             // the card wouldn't have it
    Box& box(const std::string& account, const std::string& folder);           // makes it, if there isn't one
    void dropBox(size_t n);
    // The accounts there are now. Those that have gone take their mail with them.
    void nowHas(const std::vector<Account>& l);
    std::string without(const std::vector<Account>& l) const;                 // one with mail here that isn't among those: its address, or ""
    const Account* account(const std::string& id) const;

    bool read(const Box& b, uint32_t uid, Whole& w);
    // From the server: M and U. False if they're nonsense.
    bool arrived(const std::string& m, std::vector<size_t>& asked, bool& fresh);
    bool updated(const std::string& m, std::vector<size_t>& asked);
    void forget(Box& b, size_t n);                   // one, and its file
    std::string request(std::vector<size_t>& asked); // what to ask, and which box each part of it is about

    bool put(Shelf s, Letter& l, std::string& name); // name: the one it has, or "" for a new one
    bool take(Shelf s, const std::string& name, Letter& l);
    void bin(Shelf s, const std::string& name);
    void move(Shelf from, const std::string& name, Shelf to);
    void wrong(const std::string& name, const std::string& why);               // of one that's waiting

    static std::string ranges(const std::vector<uint32_t>& sorted);
    static std::vector<std::pair<uint32_t, uint32_t>> unranges(std::string_view s);
    static std::string day(uint32_t date, uint32_t now, bool full = false);
    static uint32_t clock();                         // seconds since 1970, here
    static std::string summary(Fat& card);           // for the home screen
private:
    Fat& card;
    bool listChanged = false;
    std::string fileOf(const Box& b, uint32_t uid) const;
    bool saveBox(Box& b);
    void loadBox(Box& b);
    void loadShelves();
    static const char* endOf(Shelf s) { return s == DRAFTS ? ".DRF" : s == WAITING ? ".OUT" : ".SNT"; }
};
