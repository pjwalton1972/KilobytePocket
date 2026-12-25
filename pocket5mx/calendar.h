// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What's in the diary, and iCalendar files (.ics), which other calendars can read and make. Whatever it doesn't
// understand in one is kept as it was. Days are counted from 1 January 2000, and minutes from midnight.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace calendar {
struct Date { int year, month, day; };               // month from 0
int dayOf(int year, int month, int day);
Date dateOf(int day);
int daysIn(int year, int month);
inline int weekday(int day) { return ((day + 5) % 7 + 7) % 7; }                 // 0 is Monday
int weekOf(int day);                                 // of the year, as ISO 8601 counts them

enum Repeat : uint8_t { ONCE, DAILY, WEEKLY, MONTHLY, YEARLY };

struct Entry {
    std::string text;
    int day = 0, days = 1;                           // days: more than one if it goes on
    int from = -1, to = -1;                          // -1: all day; to is -1 if it isn't known
    Repeat repeat = ONCE;
    int every = 1, count = 0, until = 0x7FFFFFFF;    // of its repeats
    uint8_t on = 0;                                  // which weekdays, Monday lowest, if it's weekly
    int nth = 0;                                     // if monthly: the nth of its weekday; -1 is the last
    std::vector<int> except;                         // days that it isn't on after all
    bool fixed = false;                              // from elsewhere, with more to it than can be changed here
    bool vague = false;                              // and it repeats in a way that isn't understood
    static constexpr int NONE = -1000000;
    int alarm = NONE;                                // minutes before it starts (or before midnight, if it's all day)
    std::string alarmMore;                           // the rest of what the file says about it
    std::string uid, more;                           // more: the lines that aren't ours, or all of them if it's fixed
    bool startsOn(int d) const;
    bool isOn(int d) const;                          // or still going on
};

class Diary {
public:
    std::vector<Entry> entries;
    bool parse(std::string_view file);               // false if it isn't a calendar
    std::string format(uint32_t now) const;          // now: seconds since 2000
    std::vector<int> on(int day) const;              // which entries, in order
    std::string freshId(uint32_t now) const;
    // The first alarm after a moment, in minutes since 2000; -1 if there's none for years. which: whose they are, and
    // on: the days those start.
    int64_t nextAlarm(int64_t after, std::vector<int>& which, std::vector<int>& on) const;
private:
    std::string outside;                             // the lines that aren't in any entry
};

// "9", "930", "9:30", "9.30pm", "14h": minutes, or -1. used: how much of s it was.
int readTime(std::string_view s, size_t* used = nullptr);
std::string showTime(int minutes);
}
