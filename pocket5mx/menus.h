// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Menus that drop down from the black strip along the top.
#pragma once
#include "ui.h"

struct Choice { const char* label; int does; const char* keys = ""; bool line = false; };       // keys: what does the same, if any do. line: there's one above it
struct DropDown { const char* name; const Choice* choices; int n; };

class MenuBar {
public:
    static constexpr int TALL = 23;
    MenuBar(const DropDown* m, int n) : menus(m), count(n) {}
    void draw(std::string_view title, std::string_view right = "") const;       // the title's at the other end, before what's on the right of it
    int at(int x, int y) const;                      // which menu's there, or -1
    // Opens that one, and any others that are asked for. What was chosen does, or 0; or one of the GO_ keys.
    int open(int which) const;
    int letter(int key) const;                       // which begins with this, or -1
private:
    const DropDown* menus;
    int count;
    int left(int i) const;
};
