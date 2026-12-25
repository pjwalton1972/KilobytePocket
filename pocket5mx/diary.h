// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include "calendar.h"
class Fat;

struct DiaryFile {
    explicit DiaryFile(Fat& f) : card(f) {}
    calendar::Diary diary;
    bool locked = false;                             // there's one that can't be read, so it mustn't be written over
    void load();
    bool save();
    std::string coming();                            // what's next, in a few words, or ""
private:
    Fat& card;
};
int diary(DiaryFile& file);                          // returns when it's left, with where to go next (a ui::Key)
