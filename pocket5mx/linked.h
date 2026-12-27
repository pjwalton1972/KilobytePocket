// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What's remembered about Kilobyte Pocket Link, in Pocket's part of the card. Web and Email use it too, unless they've a web server of their own.
#pragma once
#include "tunnel.h"
class Fat;

struct Linked {
    bool wifi = false;
    std::string address, computer;                   // where it is, and what it's called
    Pass pass;                                       // what it knows this Psion by. Empty if they haven't met
    static Fat* own;                                 // where it's kept
    void load();
    void keep() const;
    // For Link::ask: "cable", or its address. Empty if there's nothing to be going on with.
    std::string server() const { return pass.id.empty() ? "" : wifi ? address : "cable"; }
};
