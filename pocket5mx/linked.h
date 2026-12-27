// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The computers that this can go through: those with Kilobyte Pocket Link, and web servers. They're kept in Pocket's part of
// the card. One's chosen, for everything; Web and Email can each have one of their own instead.
#pragma once
#include "tunnel.h"
#include <vector>
class Fat;

struct Computer {
    int n = 0;                                       // which it is, for good
    bool wifi = true;
    bool fresh = false;                              // the pass is only a pairing code's, that hasn't been used yet
    bool link = false;                               // it's been seen to be Kilobyte Pocket Link
    std::string address, name, itself;               // name: what someone here calls it, or "". itself: what it calls itself
    Pass pass;                                       // what it knows this Psion by
    bool ready() const { return !pass.id.empty() && (!wifi || !address.empty()); }
    std::string server() const { return !ready() ? "" : wifi ? address : "cable"; }                  // for Link::ask
    std::string called() const { return !name.empty() ? name : !itself.empty() ? itself : !address.empty() ? address : "The computer"; }
};

struct Linked {
    enum For { ALL, WEB, MAIL };
    std::vector<Computer> all;
    int chosen[3] = {0, 0, 0};                       // for everything; and Web's and Email's own, or 0 to go with everything's
    static Fat *own, *files;                         // where they're kept, and where they used to be
    void load();
    bool keep() const;
    Computer* find(int n);
    Computer* use(For f) { Computer* c = f == ALL ? nullptr : find(chosen[f]); return c ? c : find(chosen[ALL]); }
    Computer& add(Computer c);
    void remove(int n);
    static void met(int n, const Pass& p);           // a code has been used, and this is what it's known by now
};

// The list of them, to choose from, add to and change. Gives somewhere to go, or 0. what: who it's for.
int connections(Linked::For what);
// One of them, or a new one if n is 0. False if it was left as it was.
bool editComputer(int& n, int& go);
