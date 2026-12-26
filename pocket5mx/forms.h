// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Two pages that more than one program uses: a list to choose from, and a page of things that can each be changed.
#pragma once
#include "ui.h"
#include <vector>

// Which of them, or -1 for none. foot: what the keys do, if there's more to say.
int pick(const char* title, const std::vector<std::string>& names, int on = 0);

struct FormRow {
    const char* label;
    int value, least = 0, most = 0, step = 1;
    std::string (*show)(int) = nullptr;              // a number's words
    std::vector<std::string> names = {};             // or, if there are any, value's which of these
};
// False for Esc, and then the rows may have changed.
bool form(const char* title, std::vector<FormRow>& rows);
// One line of words.
bool askWords(const char* title, const char* label, std::string& words, bool secret = false, const char* more = "");
