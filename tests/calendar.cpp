// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The bare 5mx's calendar files. The right answers are python-dateutil's.
#include "../pocket5mx/calendar.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace calendar;
static const struct { const char *start, *rule, *days; } RULES[] = {
    {"20240131", "FREQ=MONTHLY;COUNT=5", "20240131 20240331 20240531 20240731 20240831"},
    {"20240229", "FREQ=YEARLY;COUNT=3", "20240229 20280229 20320229"},
    {"20260101", "FREQ=WEEKLY;INTERVAL=2;BYDAY=TU,TH;COUNT=7", "20260101 20260113 20260115 20260127 20260129 20260210 20260212"},
    {"20260130", "FREQ=MONTHLY;BYDAY=5FR;COUNT=5", "20260130 20260529 20260731 20261030 20270129"},
    {"20260125", "FREQ=MONTHLY;BYDAY=-1SU;UNTIL=20260901", "20260125 20260222 20260329 20260426 20260531 20260628 20260726 20260830"},
    {"20261225", "FREQ=DAILY;INTERVAL=3;UNTIL=20270110", "20261225 20261228 20261231 20270103 20270106 20270109"},
    {"20260107", "FREQ=WEEKLY;UNTIL=20260204", "20260107 20260114 20260121 20260128 20260204"},
};

int main() {
    int wrong = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { wrong++; printf("wrong: %s\n", what); } };
    for (auto& r : RULES) {
        Diary d;
        const std::string file = std::string("BEGIN:VCALENDAR\r\nX-KEEP:this\r\nBEGIN:VEVENT\r\nUID:1\r\nDTSTART;VALUE=DATE:") + r.start + "\r\nRRULE:" + r.rule
            + "\r\nSUMMARY:Caf\xC3\xA9\\, a long one that's been fol\r\n ded\r\nLOCATION:Here\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        for (int again = 0; again < 2; again++) {
            check(d.parse(again ? d.format(0) : file) && d.entries.size() == 1, r.rule);
            if (d.entries.empty()) continue;
            std::string got;
            for (int k = dayOf(2024, 0, 1); k < dayOf(2045, 0, 1); k++) if (d.entries[0].startsOn(k)) { const Date t = dateOf(k); char s[40]; snprintf(s, sizeof s, "%s%04d%02d%02d", got.empty() ? "" : " ", t.year, t.month + 1, t.day); got += s; }
            check(got == r.days, r.rule);
            check(d.entries[0].text == "Caf\xC3\xA9, a long one that's been folded", "the text");
        }
        const std::string out = d.format(0);
        check(out.find("X-KEEP:this\r\n") != std::string::npos && out.find("LOCATION:Here\r\n") != std::string::npos, "what it doesn't understand is kept");
    }
    // Alarms, against looking at every minute of a month or two.
    {
        Diary a;
        auto add = [&](int day, int from, Repeat r, int alarm) { Entry e; e.text = "x"; e.uid = std::to_string(a.entries.size()); e.day = day; e.from = from; e.repeat = r; e.alarm = alarm; a.entries.push_back(e); };
        const int one = dayOf(2026, 11, 20);
        add(one, 600, WEEKLY, 15); add(one + 2, 0, DAILY, 1440); add(one + 10, -1, MONTHLY, -540); add(one + 5, -1, ONCE, 360); add(one + 5, 1430, ONCE, 0); add(one - 700, 60, YEARLY, 120);
        a.entries[1].until = one + 20;
        Diary b;
        check(b.parse(a.format(0)) && b.entries.size() == a.entries.size(), "alarms kept");
        std::vector<int> which, on;
        int64_t at = int64_t(one - 2) * 1440;
        const int64_t end = int64_t(one + 45) * 1440;
        for (int64_t t = at + 1; t < end; t++) {
            bool rings = false;
            for (const Entry& e : b.entries) { const int64_t start = t + e.alarm - std::max(e.from, 0); if (start % 1440 == 0 && e.startsOn(int(start / 1440))) rings = true; }
            if (rings) { check(b.nextAlarm(at, which, on) == t, "when the next alarm is"); at = t; }
        }
        check(b.nextAlarm(at, which, on) >= end, "no more alarms");
        const std::string apple = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:1\r\nDTSTART;VALUE=DATE:20260101\r\nSUMMARY:x\r\nBEGIN:VALARM\r\nX-WR-ALARMUID:9\r\nTRIGGER;RELATED=START:-PT1H30M\r\nACTION:AUDIO\r\nATTACH;VALUE=URI:Chord\r\nEND:VALARM\r\nBEGIN:VALARM\r\nTRIGGER:-P1D\r\nACTION:DISPLAY\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        b.parse(apple);
        const std::string out = b.format(0);
        check(b.entries[0].alarm == 90 && out.find("TRIGGER:-PT1H30M") != std::string::npos && out.find("URI:Chord") != std::string::npos && out.find("TRIGGER:-P1D") != std::string::npos, "alarms from elsewhere");
    }
    Diary d;
    d.parse("BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART:20260701T093000Z\nDTEND:20260701T100000Z\nSUMMARY:x\nEND:VEVENT\nEND:VCALENDAR\n");
    check(d.entries.size() == 1 && d.entries[0].from == 10 * 60 + 30 && d.entries[0].fixed, "summer time");
    check(!d.parse("Dear diary"), "not a calendar");
    check(readTime("9.30pm") == 1290 && readTime("0915") == 555 && readTime("25") < 0 && readTime("9:3") < 0 && readTime("12am") == 0, "times");
    check(weekOf(dayOf(2027, 0, 1)) == 53 && weekday(dayOf(2026, 11, 25)) == 4, "weeks");
    if (!wrong) puts("the calendar's right");
    return wrong != 0;
}
