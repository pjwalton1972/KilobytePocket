// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "calendar.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace calendar {

int daysIn(int year, int month) {
    static const uint8_t LONG[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return LONG[month] + (month == 1 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}

int dayOf(int year, int month, int day) {
    // From 1 March, so that the odd day comes last.
    const int y = year - (month < 2), m = (month + 10) % 12;
    const int era = (y >= 0 ? y : y - 399) / 400, in = y - era * 400;
    return era * 146097 + in * 365 + in / 4 - in / 100 + (153 * m + 2) / 5 + day - 1 - 730425;
}

Date dateOf(int day) {
    const int z = day + 730425, era = (z >= 0 ? z : z - 146096) / 146097, d = z - era * 146097;
    const int in = (d - d / 1460 + d / 36524 - d / 146096) / 365, left = d - (365 * in + in / 4 - in / 100), m = (5 * left + 2) / 153;
    const int month = (m + 2) % 12;
    return {in + era * 400 + (month < 2), month, left - (153 * m + 2) / 5 + 1};
}

int weekOf(int day) {
    const int thursday = day - weekday(day) + 3;
    return (thursday - dayOf(dateOf(thursday).year, 0, 1)) / 7 + 1;
}

namespace {
int nthOf(int day) { return (dateOf(day).day - 1) / 7 + 1; }
bool lastOf(int day) { const Date d = dateOf(day); return d.day + 7 > daysIn(d.year, d.month); }
}

bool Entry::startsOn(int d) const {
    if (d < day) return false;
    if (std::find(except.begin(), except.end(), d) != except.end()) return false;
    if (d == day) return true;
    if (repeat == ONCE || vague || d > until) return false;
    int n = 0;                                       // how many there have been before this one
    if (repeat == DAILY) {
        if ((d - day) % every) return false;
        n = (d - day) / every;
    } else if (repeat == WEEKLY) {
        const uint8_t which = on ? on : uint8_t(1 << weekday(day));
        const int first = day - weekday(day), weeks = (d - weekday(d) - first) / 7;
        if (weeks % every || !(which >> weekday(d) & 1)) return false;
        if (count) {
            auto bits = [](unsigned v) { int c = 0; for (; v; v &= v - 1) c++; return c; };
            // (The first day counts even if it isn't one of the days.)
            n = weeks / every * bits(which) + bits(which & ((1u << weekday(d)) - 1)) - bits(which & ((1u << weekday(day)) - 1)) + !(which >> weekday(day) & 1);
        }
    } else {
        const Date a = dateOf(day), b = dateOf(d);
        const int months = (b.year - a.year) * 12 + b.month - a.month, step = repeat == YEARLY ? every * 12 : every;
        if (months % step) return false;
        if (nth) {
            if (weekday(d) != weekday(day) || (nth > 0 ? nthOf(d) != nth : !lastOf(d))) return false;
        } else if (a.day != b.day) return false;
        if (count) for (int m = 0; m < months; m += step) {     // some months have no 31st, or no fifth Friday
            const int y = a.year + (a.month + m) / 12, k = (a.month + m) % 12;
            if (!nth) n += a.day <= daysIn(y, k);
            else if (nth < 5) n++;
            else { const int one = dayOf(y, k, 1); n += (weekday(day) - weekday(one) + 7) % 7 + 1 + 28 <= daysIn(y, k); }
        }
    }
    return !count || n < count;
}

bool Entry::isOn(int d) const {
    for (int k = 0; k < days; k++) if (startsOn(d - k)) return true;
    return false;
}

std::vector<int> Diary::on(int day) const {
    std::vector<int> r;
    for (size_t i = 0; i < entries.size(); i++) if (entries[i].day <= day && entries[i].isOn(day)) r.push_back(int(i));
    std::stable_sort(r.begin(), r.end(), [&](int a, int b) { return entries[size_t(a)].from < entries[size_t(b)].from; });
    return r;
}

int64_t Diary::nextAlarm(int64_t after, std::vector<int>& which, std::vector<int>& on) const {
    int64_t best = -1;
    which.clear(); on.clear();
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        if (e.alarm == Entry::NONE) continue;
        const int64_t in = std::max(e.from, 0) - e.alarm;      // into its day
        const int64_t past = after - in;
        int64_t d = (past >= 0 ? past / 1440 : -((-past + 1439) / 1440)) + 1;
        d = std::max<int64_t>(d, e.day);
        int64_t last = std::min<int64_t>(d + 1500, e.repeat == ONCE ? e.day : e.until);
        if (best >= 0) last = std::min(last, (best - in) / 1440 + 1);
        for (; d <= last; d++) if (e.startsOn(int(d))) {
            const int64_t t = d * 1440 + in;
            if (t < 0 || (best >= 0 && t > best)) break;
            if (t != best) { which.clear(); on.clear(); }
            best = t;
            which.push_back(int(i)); on.push_back(int(d));
            break;
        }
    }
    return best;
}

// ------------------------------------------------------------ times as they're typed

int readTime(std::string_view s, size_t* used) {
    size_t i = 0;
    int v = 0, digits = 0, h, m = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 5) { v = v * 10 + s[i++] - '0'; digits++; }
    if (!digits || digits > 4) return -1;
    if (digits > 2) { h = v / 100; m = v % 100; }
    else {
        h = v;
        if (i + 2 < s.size() && (s[i] == ':' || s[i] == '.') && s[i + 1] >= '0' && s[i + 1] <= '5' && s[i + 2] >= '0' && s[i + 2] <= '9') { m = (s[i + 1] - '0') * 10 + s[i + 2] - '0'; i += 3; }
        else if (i < s.size() && (s[i] == ':' || s[i] == '.')) return -1;
        else if (i < s.size() && (s[i] | 32) == 'h') i++;
    }
    if (i + 1 < s.size() && (s[i + 1] | 32) == 'm' && ((s[i] | 32) == 'a' || (s[i] | 32) == 'p')) {
        if (h < 1 || h > 12) return -1;
        h = h % 12 + ((s[i] | 32) == 'p' ? 12 : 0);
        i += 2;
    }
    if (h > 23 || m > 59 || (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z')))) return -1;
    if (used) *used = i;
    return h * 60 + m;
}

std::string showTime(int t) {
    return {char('0' + t / 600), char('0' + t / 60 % 10), ':', char('0' + t % 60 / 10), char('0' + t % 10)};
}

// ------------------------------------------------------------ the file

namespace {
struct Line { std::string_view name, extra, value; };

Line split(std::string_view s) {
    bool quoted = false;
    size_t name = std::string_view::npos;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '"') quoted = !quoted;
        if (quoted) continue;
        if (s[i] == ';' && name == std::string_view::npos) name = i;
        if (s[i] == ':') { if (name == std::string_view::npos) name = i; return {s.substr(0, name), s.substr(name, i - name), s.substr(i + 1)}; }
    }
    return {s, {}, {}};
}
bool same(std::string_view a, std::string_view b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return (x >= 'a' && x <= 'z' ? x - 32 : x) == y; }); }
bool has(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }
int number(std::string_view s) { int v = 0; for (char c : s) { if (c < '0' || c > '9' || v > 100000000) return -1; v = v * 10 + c - '0'; } return s.empty() ? -1 : v; }

// Is this moment (UTC) in European summer time?
bool summer(int day, int minutes) {
    const int y = dateOf(day).year;
    auto lastSunday = [&](int month) { const int d = dayOf(y, month, 31); return d - (weekday(d) + 1) % 7; };
    const int64_t t = int64_t(day) * 1440 + minutes;
    return t >= int64_t(lastSunday(2)) * 1440 + 60 && t < int64_t(lastSunday(9)) * 1440 + 60;
}

// 20261225 or 20261225T103000, with Z for UTC, which is shown as the time in Britain.
bool readWhen(std::string_view v, int& day, int& minutes, bool& utc) {
    utc = false; minutes = -1;
    if (v.size() < 8) return false;
    const int y = number(v.substr(0, 4)), m = number(v.substr(4, 2)), d = number(v.substr(6, 2));
    if (y < 1600 || y > 9999 || m < 1 || m > 12 || d < 1 || d > daysIn(y, m - 1)) return false;
    day = dayOf(y, m - 1, d);
    if (v.size() == 8) return true;
    if (v.size() < 13 || v[8] != 'T') return false;
    const int h = number(v.substr(9, 2)), n = number(v.substr(11, 2));
    if (h < 0 || h > 23 || n < 0 || n > 59) return false;
    minutes = h * 60 + n;
    utc = v.back() == 'Z';
    if (utc && summer(day, minutes)) { minutes += 60; if (minutes >= 1440) { minutes -= 1440; day++; } }
    return true;
}

std::string unescape(std::string_view s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) { i++; r += s[i] == 'n' || s[i] == 'N' ? ' ' : s[i]; }
        else r += s[i];
    }
    return r;
}

// True if it's one that can be changed here.
bool readRule(std::string_view v, Entry& e) {
    bool simple = true;
    while (!v.empty()) {
        const size_t end = std::min(v.find(';'), v.size()), eq = v.find('=');
        const std::string_view part = v.substr(0, end);
        v.remove_prefix(std::min(end + 1, v.size()));
        if (eq == std::string_view::npos || eq >= part.size()) { e.vague = true; continue; }
        const std::string_view k = part.substr(0, eq), x = part.substr(eq + 1);
        if (k == "FREQ") {
            if (x == "DAILY") e.repeat = DAILY; else if (x == "WEEKLY") e.repeat = WEEKLY; else if (x == "MONTHLY") e.repeat = MONTHLY; else if (x == "YEARLY") e.repeat = YEARLY;
            else e.vague = true;
        } else if (k == "INTERVAL") { e.every = number(x); if (e.every < 1) { e.every = 1; e.vague = true; } if (e.every > 1) simple = false; }
        else if (k == "COUNT") { e.count = number(x); if (e.count < 1) { e.count = 0; e.vague = true; } simple = false; }
        else if (k == "UNTIL") { int t; bool z; if (!readWhen(x, e.until, t, z)) e.vague = true; simple = false; }
        else if (k == "WKST") { if (x != "MO") simple = false; if (x != "MO" && e.every > 1) e.vague = true; }
        else if (k == "BYDAY") {
            static const char* const D[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
            std::string_view l = x;
            while (!l.empty()) {
                const size_t c = std::min(l.find(','), l.size());
                std::string_view d = l.substr(0, c);
                l.remove_prefix(std::min(c + 1, l.size()));
                int n = 0;
                if (d.size() > 2) { std::string_view w = d.substr(0, d.size() - 2); const bool minus = w[0] == '-'; if (minus || w[0] == '+') w.remove_prefix(1); n = number(w); if (n < 1 || n > 5 || (minus && n > 1)) e.vague = true; if (minus) n = -n; d = d.substr(d.size() - 2); }
                int w = 0;
                while (w < 7 && d != D[w]) w++;
                if (w == 7) { e.vague = true; continue; }
                if (n) { if (e.nth) e.vague = true; e.nth = n; }
                e.on |= uint8_t(1 << w);
            }
        } else if (k == "BYMONTHDAY" || k == "BYMONTH") {                     // fine if they only say what the date does already
            const Date d = dateOf(e.day);
            if (number(x) != (k == "BYMONTH" ? d.month + 1 : d.day)) e.vague = true;
        } else e.vague = true;
    }
    const uint8_t own = uint8_t(1 << weekday(e.day));
    if (e.on) {
        if (e.repeat == WEEKLY && !e.nth) { if (e.on == own) e.on = 0; else simple = false; }
        else if (e.repeat == MONTHLY && e.nth && e.on == own && (e.nth < 0 ? lastOf(e.day) : e.nth == nthOf(e.day))) { e.on = 0; simple = false; }
        else e.vague = true;
    }
    if (e.repeat == ONCE) e.vague = true;
    return simple && !e.vague;
}

// -PT15M, -P1D, PT9H: how many minutes before
bool readTrigger(std::string_view v, int& before) {
    bool minus = false;
    if (!v.empty() && (v[0] == '-' || v[0] == '+')) { minus = v[0] == '-'; v.remove_prefix(1); }
    if (v.empty() || v[0] != 'P') return false;
    int n = 0, total = 0;
    for (char c : v.substr(1)) {
        if (c >= '0' && c <= '9') n = std::min(n * 10 + c - '0', 9999);
        else { total += c == 'W' ? n * 10080 : c == 'D' ? n * 1440 : c == 'H' ? n * 60 : c == 'M' ? n : 0; n = 0; if (total > 600000) return false; }
    }
    before = minus ? total : -total;
    return true;
}
std::string trigger(int before) {
    const int m = std::abs(before);
    std::string s = before > 0 ? "-P" : "P";
    if (m && m % 1440 == 0) return s + std::to_string(m / 1440) + "D";
    s += 'T';
    if (m >= 60) s += std::to_string(m / 60) + "H";
    if (m % 60 || !m) s += std::to_string(m % 60) + "M";
    return s;
}

void fold(std::string& out, std::string_view line) {
    size_t room = 74;
    while (line.size() > room) {
        size_t n = room;
        while (n && (uint8_t(line[n]) & 0xC0) == 0x80) n--;
        if (!n) n = room;
        out.append(line.substr(0, n)); out += "\r\n ";
        line.remove_prefix(n);
        room = 73;
    }
    out.append(line); out += "\r\n";
}
std::string stamp(int day, int minutes) {
    const Date d = dateOf(day);
    char s[32];
    if (minutes < 0) snprintf(s, sizeof s, "%04d%02d%02d", d.year, d.month + 1, d.day);
    else snprintf(s, sizeof s, "%04d%02d%02dT%02d%02d00", d.year, d.month + 1, d.day, minutes / 60, minutes % 60);
    return s;
}
}

bool Diary::parse(std::string_view f) {
    entries.clear();
    outside.clear();
    if (f.substr(0, 3) == "\xEF\xBB\xBF") f.remove_prefix(3);
    bool calendarFound = false, inside = false, bad = false;
    int nested = 0, length = -1;                     // length: from DURATION, in minutes
    int endDay = 0, endAt = -1; bool ended = false;
    std::string whole, more, alarm;                  // alarm: what's in the one being read
    int inAlarm = 0, before = 0; bool timed = false;
    Entry e;
    struct Moved { std::string uid; int day; };
    std::vector<Moved> moved;
    for (size_t at = 0; at < f.size();) {
        std::string line;                            // put back together, if it was folded
        for (;;) {
            size_t n = std::min(f.find('\n', at), f.size());
            std::string_view part = f.substr(at, n - at);
            if (!part.empty() && part.back() == '\r') part.remove_suffix(1);
            line.append(part);
            at = n + 1;
            if (at < f.size() && (f[at] == ' ' || f[at] == '\t')) { at++; continue; }
            break;
        }
        if (line.empty()) continue;
        const Line l = split(line);
        if (!inside) {
            if (same(l.name, "BEGIN") && same(l.value, "VCALENDAR")) { if (!calendarFound) outside.insert(0, line + '\n'); calendarFound = true; continue; }
            if (same(l.name, "END") && same(l.value, "VCALENDAR")) continue;
            if (same(l.name, "BEGIN") && same(l.value, "VEVENT")) { inside = true; nested = inAlarm = 0; e = Entry(); whole.clear(); more.clear(); bad = true; ended = false; length = -1; continue; }
            if (same(l.name, "BEGIN")) nested++;
            if (same(l.name, "END") && nested) nested--;
            outside += line + '\n';
            continue;
        }
        if (same(l.name, "END") && same(l.value, "VEVENT")) {
            inside = false;
            if (nested) { nested = inAlarm = 0; e.fixed = true; }         // something in it never ended
            if (bad) { outside += "BEGIN:VEVENT\n" + whole + "END:VEVENT\n"; continue; }
            if (length >= 0 && !ended) { const int64_t t = int64_t(e.day) * 1440 + std::max(e.from, 0) + length; endDay = int(t / 1440); endAt = e.from < 0 ? -1 : int(t % 1440); ended = true; }
            if (ended) {
                if (e.from < 0) e.days = std::clamp(endDay - e.day, 1, 400);
                else if (endDay == e.day && endAt >= e.from) e.to = endAt == e.from ? -1 : endAt;
                else { e.fixed = true; e.days = std::clamp(endDay - e.day + (endAt > 0), 1, 400); if (e.days == 1) e.to = 1439; }
            }
            e.more = e.fixed ? whole : more;
            entries.push_back(std::move(e));
            continue;
        }
        whole += line + '\n';
        if (same(l.name, "BEGIN")) nested++;
        if (inAlarm || (nested == 1 && same(l.name, "BEGIN") && same(l.value, "VALARM") && e.alarm == Entry::NONE)) {
            if (!inAlarm) { inAlarm = 1; alarm.clear(); timed = false; continue; }
            if (same(l.name, "END") && nested == 1) {          // the first one that's so long before is ours to change; others are left alone
                nested = inAlarm = 0;
                if (timed) { e.alarm = before; e.alarmMore = alarm; }
                else more += "BEGIN:VALARM\n" + alarm + "END:VALARM\n";
                continue;
            }
            if (same(l.name, "END")) nested--;
            if (nested == 1 && !timed && same(l.name, "TRIGGER") && !has(l.extra, "END") && readTrigger(l.value, before)) { timed = true; continue; }
            alarm += line + '\n';
            continue;
        }
        if (nested) { if (same(l.name, "END")) nested--; more += line + '\n'; continue; }
        bool utc;
        if (same(l.name, "SUMMARY")) e.text = unescape(l.value);
        else if (same(l.name, "UID")) e.uid = l.value;
        else if (same(l.name, "DTSTAMP")) ;
        else if (same(l.name, "DTSTART")) { bad = !readWhen(l.value, e.day, e.from, utc); if (utc || has(l.extra, "TZID")) e.fixed = true; }
        else if (same(l.name, "DTEND")) ended = readWhen(l.value, endDay, endAt, utc);
        else if (same(l.name, "DURATION")) {
            int v = 0; length = 0; e.fixed = true;
            for (char c : l.value) { if (c >= '0' && c <= '9') v = std::min(v * 10 + c - '0', 99999); else { length = std::min(length, 500000);  length += c == 'W' ? v * 10080 : c == 'D' ? v * 1440 : c == 'H' ? v * 60 : c == 'M' ? v : 0; v = 0; } }
        } else if (same(l.name, "RRULE")) { if (bad || e.repeat != ONCE || !readRule(l.value, e)) e.fixed = true; if (bad) e.vague = true; }
        else if (same(l.name, "EXDATE")) {
            if (has(l.extra, "TZID")) e.fixed = true;
            std::string_view v = l.value;
            while (!v.empty()) { const size_t c = std::min(v.find(','), v.size()); int d, t; if (readWhen(v.substr(0, c), d, t, utc)) { e.except.push_back(d); e.fixed |= utc; } v.remove_prefix(std::min(c + 1, v.size())); }
        } else if (same(l.name, "RECURRENCE-ID")) { int d, t; if (readWhen(l.value, d, t, utc)) moved.push_back({e.uid, d}); e.fixed = true; }
        else if (same(l.name, "RDATE")) { e.fixed = e.vague = true; }
        else if (same(l.name, "STATUS") && same(l.value, "CANCELLED")) { e.fixed = true; e.except.push_back(e.day); more += line + '\n'; }
        else more += line + '\n';
    }
    // One of a set that's been moved isn't where it would have been.
    for (const Moved& m : moved) for (Entry& x : entries) if (!m.uid.empty() && x.uid == m.uid && x.repeat != ONCE) x.except.push_back(m.day);
    return calendarFound;
}

std::string Diary::freshId(uint32_t now) const {
    char s[48];
    for (unsigned n = unsigned(entries.size());; n++) {
        snprintf(s, sizeof s, "%08lx-%x@kilobyte-pocket", static_cast<unsigned long>(now), n);
        if (std::none_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.uid == s; })) return s;
    }
}

std::string Diary::format(uint32_t now) const {
    std::string out;
    out.reserve(entries.size() * 200 + outside.size() + 200);
    auto lines = [&](std::string_view s) {
        while (!s.empty()) { const size_t n = std::min(s.find('\n'), s.size()); fold(out, s.substr(0, n)); s.remove_prefix(std::min(n + 1, s.size())); }
    };
    if (outside.empty()) lines("BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Kilobyte Pocket//Diary//EN\n"); else lines(outside);
    const std::string made = stamp(int(now / 86400), int(now % 86400 / 60)) + "Z";
    for (const Entry& e : entries) {
        lines("BEGIN:VEVENT");
        if (e.fixed) { lines(e.more); lines("END:VEVENT"); continue; }
        lines("UID:" + e.uid);
        lines("DTSTAMP:" + made);
        const bool all = e.from < 0;
        lines((all ? "DTSTART;VALUE=DATE:" : "DTSTART:") + stamp(e.day, e.from));
        if (all) lines("DTEND;VALUE=DATE:" + stamp(e.day + e.days, -1)); else if (e.to >= 0) lines("DTEND:" + stamp(e.day, e.to));
        if (e.repeat != ONCE) { static const char* const R[] = {"", "DAILY", "WEEKLY", "MONTHLY", "YEARLY"}; lines(std::string("RRULE:FREQ=") + R[e.repeat]); }
        for (int d : e.except) lines((all ? "EXDATE;VALUE=DATE:" : "EXDATE:") + stamp(d, e.from));
        std::string s = "SUMMARY:";
        for (char c : e.text) { if (c == '\\' || c == ',' || c == ';') s += '\\'; s += c; }
        fold(out, s);
        if (e.alarm != Entry::NONE) { lines("BEGIN:VALARM\nTRIGGER:" + trigger(e.alarm)); lines(e.alarmMore.empty() ? "ACTION:DISPLAY\nDESCRIPTION:Reminder\n" : e.alarmMore); lines("END:VALARM"); }
        lines(e.more);
        lines("END:VEVENT");
    }
    lines("END:VCALENDAR");
    return out;
}
}
