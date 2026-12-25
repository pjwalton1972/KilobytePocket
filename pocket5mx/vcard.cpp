// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "vcard.h"
#include <algorithm>
#include <cstdio>

namespace vcard {
namespace {
std::string capitals(std::string_view s) { std::string r(s); for (char& c : r) if (c >= 'a' && c <= 'z') c = char(c - 32); return r; }
bool in(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }

// TYPE=CELL,VOICE or CELL;VOICE, as whole words
bool type(std::string_view types, std::string_view what) {
    for (size_t i = types.find(what); i != std::string_view::npos; i = types.find(what, i + 1)) {
        auto edge = [&](size_t k) { return k >= types.size() || !((types[k] >= 'A' && types[k] <= 'Z') || types[k] == '-'); };
        if ((i == 0 || edge(i - 1)) && edge(i + what.size())) return true;
    }
    return false;
}

bool isUtf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const uint8_t a = uint8_t(s[i++]);
        int more = a < 0x80 ? 0 : a >= 0xC2 && a < 0xE0 ? 1 : a >= 0xE0 && a < 0xF0 ? 2 : a >= 0xF0 && a < 0xF5 ? 3 : -1;
        if (more < 0) return false;
        for (; more; more--) if (i >= s.size() || (uint8_t(s[i++]) & 0xC0) != 0x80) return false;
    }
    return true;
}
std::string fromLatin(std::string_view s) {
    std::string r;
    for (char c : s) if (const uint8_t a = uint8_t(c); a < 0x80) r += c; else { r += char(0xC0 | a >> 6); r += char(0x80 | (a & 63)); }
    return r;
}

std::string unquote(std::string_view s) {
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '=') { r += s[i]; continue; }
        if (i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) { r += char(hex(s[i + 1]) << 4 | hex(s[i + 2])); i += 2; }
        else if (i + 1 < s.size() && s[i + 1] == '\r') { i++; if (i + 1 < s.size() && s[i + 1] == '\n') i++; }
        else if (i + 1 < s.size() && s[i + 1] == '\n') i++;
        else if (i + 1 < s.size()) r += '=';
    }
    return r;
}

std::vector<std::string> parts(std::string_view s, bool split) {
    std::vector<std::string> r(1);
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) { i++; r.back() += s[i] == 'n' || s[i] == 'N' ? '\n' : s[i]; }
        else if (split && s[i] == ';') r.emplace_back();
        else if (s[i] != '\r') r.back() += s[i];
    }
    return r;
}
std::string trimmed(std::string s) {
    while (!s.empty() && uint8_t(s.back()) <= ' ') s.pop_back();
    size_t i = 0;
    while (i < s.size() && uint8_t(s[i]) <= ' ') i++;
    return s.substr(i);
}
std::string flat(std::string s) { for (char& c : s) if (c == '\n' || c == '\t') c = ' '; return s; }

std::string joined(const std::vector<std::string>& p) {
    std::string r;
    for (const std::string& x : p) { const std::string t = trimmed(x); if (t.empty()) continue; if (!r.empty()) r += ", "; for (char c : t) { if (c == '\n') r += ", "; else r += c; } }
    return r;
}

// 1970-12-25, 19701225, --12-25 or --1225, with perhaps a time after it
bool readDay(std::string_view s, int& y, int& m, int& d) {
    std::string n;
    y = 0;
    const bool noYear = s.substr(0, 2) == "--";
    for (char c : s) { if (c >= '0' && c <= '9') n += c; else if (c != '-') break; }
    if (n.size() != (noYear ? 4u : 8u)) return false;
    auto num = [&](size_t a, size_t k) { int v = 0; for (size_t i = a; i < a + k; i++) v = v * 10 + n[i] - '0'; return v; };
    if (!noYear) y = num(0, 4);
    if (y == 1604) y = 0;                            // how iPhones say that they don't know
    m = num(n.size() - 4, 2); d = num(n.size() - 2, 2);
    return m >= 1 && m <= 12 && d >= 1 && d <= 31;
}
}

std::string simple(std::string_view s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        const uint8_t a = uint8_t(s[i]);
        if (a == 0xC3 && i + 1 < s.size()) {
            static const char PLAIN[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            r += PLAIN[uint8_t(s[++i]) & 63];
        } else r += a >= 'A' && a <= 'Z' ? char(a + 32) : s[i];
    }
    return r;
}

int Card::version() const {
    for (const Line& l : lines) if (l.name == "VERSION") return in(l.raw, "2.1") ? 21 : in(l.raw, "4.0") ? 40 : 30;
    return 30;
}

int Card::find(Slot s) const {
    static const char* const N[SLOTS] = {"FN", "ORG", "TEL", "TEL", "TEL", "BDAY", "EMAIL", "ADR", "NOTE"};
    int spare = -1;
    for (size_t i = 0; i < lines.size(); i++) {
        const Line& l = lines[i];
        if (l.name != N[s]) continue;
        if (l.name != "TEL") return int(i);
        const bool cell = type(l.types, "CELL"), fax = type(l.types, "FAX"), home = type(l.types, "HOME"), work = type(l.types, "WORK"), pager = type(l.types, "PAGER");
        if (fax || pager) continue;
        if (s == MOBILE) { if (cell) return int(i); if (!home && !work && spare < 0) spare = int(i); }
        else if (!cell && (s == HOME ? home : work && !home)) return int(i);
    }
    return spare;                                    // a number that doesn't say what it is
}

std::string Card::get(Slot s) const {
    const int i = find(s);
    if (i < 0) return s == NAME && !shown.empty() && lines.size() > 1 ? shown : "";
    if (s != BIRTHDAY) return s == NAME && trimmed(lines[size_t(i)].value).empty() ? shown : lines[size_t(i)].value;
    int y, m, d;
    if (!readDay(lines[size_t(i)].value, y, m, d)) return lines[size_t(i)].value;
    return std::to_string(d) + "/" + std::to_string(m) + (y ? "/" + std::to_string(y) : "");
}

// Writes a line of our own, over one that's there if at isn't -1. Its group and types stay as they were.
void Card::put(int at, const char* name, const char* kind, const std::string& value, bool structured) {
    const int v = version();
    std::string head = name;
    if (at >= 0) {
        const std::string& old = lines[size_t(at)].raw;
        bool quoted = false;
        size_t end = 0;
        while (end < old.size() && (quoted || old[end] != ':')) { if (old[end] == '"') quoted = !quoted; end++; }
        head.clear();
        const std::string whole = old.substr(0, end);
        for (size_t a = 0; a <= whole.size();) {
            const size_t b = std::min(whole.find(';', a), whole.size());
            const std::string part = whole.substr(a, b - a), big = capitals(part);
            if (a == 0) head = part;
            else if (big.substr(0, 9) != "ENCODING=" && big.substr(0, 8) != "CHARSET=" && big != "QUOTED-PRINTABLE") head += ";" + part;
            a = b + 1;
        }
        for (size_t k; (k = head.find_first_of("\r\n")) != std::string::npos;) head.erase(k, 1);
    } else if (kind && *kind) head += std::string(v == 21 ? ";" : ";TYPE=") + kind;

    std::string text;
    bool special = false;
    for (char c : value) {
        if (uint8_t(c) >= 0x80 || c == '\n' || c == '=') special = true;
        if (v != 21 && !structured) { if (c == '\\' || c == ',' || c == ';') text += '\\'; if (c == '\n') { text += "\\n"; continue; } }
        text += c;
    }
    Line l;
    if (v == 21 && special) {
        std::string q;
        size_t col = 0;
        head += ";CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE";
        for (char c : text) {
            char s[4];
            const uint8_t a = uint8_t(c);
            if (a >= 0x80 || a < 32 || c == '=') snprintf(s, sizeof s, "=%02X", a); else { s[0] = c; s[1] = 0; }
            if (col > 68) { q += "=\r\n"; col = 0; }
            q += s; col += s[1] ? 3 : 1;
        }
        l.raw = head + ":" + q + "\r\n";
    } else {
        std::string whole = head + ":" + text;
        for (size_t room = 74; whole.size() > room; room = 73) {
            size_t n = room;
            while (n && (uint8_t(whole[n]) & 0xC0) == 0x80) n--;
            if (!n) n = room;
            l.raw += whole.substr(0, n) + "\r\n ";
            whole.erase(0, n);
        }
        l.raw += whole + "\r\n";
    }
    l.name = name;
    const size_t semi = head.find(';');
    l.types = semi == std::string::npos ? "" : capitals(head.substr(semi + 1));
    l.value = structured ? joined(parts(value, true)) : value;
    if (at >= 0) lines[size_t(at)] = l; else lines.push_back(l);
}

bool Card::set(Slot s, const std::string& typed) {
    const std::string text = trimmed(typed);
    if (text == flat(get(s))) return true;
    const int i = find(s);
    if (text.empty()) { if (s == NAME) return false; if (i >= 0) lines.erase(lines.begin() + i); return true; }
    const int v = version();
    auto safe = [&](const std::string& t) { std::string r; for (char c : t) { if (c == ';' || (v != 21 && (c == ',' || c == '\\'))) r += '\\'; r += c; } return r; };
    switch (s) {
        case NAME: {
            put(i, "FN", "", text, false);
            int n = -1;
            for (size_t k = 0; k < lines.size(); k++) if (lines[k].name == "N") n = int(k);
            const size_t space = text.rfind(' ');
            put(n, "N", "", space == std::string::npos ? ";" + safe(text) + ";;;" : safe(text.substr(space + 1)) + ";" + safe(text.substr(0, space)) + ";;;", true);
            break;
        }
        case COMPANY: put(i, "ORG", "", safe(text), true); break;
        case MOBILE: put(i, "TEL", "CELL", text, false); break;
        case HOME: put(i, "TEL", "HOME", text, false); break;
        case WORK: put(i, "TEL", "WORK", text, false); break;
        case EMAIL: put(i, "EMAIL", v == 21 ? "INTERNET" : v == 30 ? "INTERNET" : "", text, false); break;
        case ADDRESS: put(i, "ADR", "HOME", ";;" + safe(text) + ";;;;", true); break;
        case NOTE: put(i, "NOTE", "", text, false); break;
        case BIRTHDAY: {
            int n[3] = {0, 0, 0}, k = 0;
            bool digit = false;
            for (char c : text) {
                if (c >= '0' && c <= '9') { n[k] = std::min(n[k] * 10 + c - '0', 100000); digit = true; }
                else if ((c == '/' || c == '.' || c == '-' || c == ' ') && digit && k < 2) { k++; digit = false; }
                else return false;
            }
            if (!digit || k < 1) return false;
            static const uint8_t LONG[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            if (n[1] < 1 || n[1] > 12 || n[0] < 1 || n[0] > LONG[n[1] - 1] || (k == 2 && (n[2] < 1800 || n[2] > 2199))) return false;
            char b[48];
            if (k == 2) snprintf(b, sizeof b, "%04d-%02d-%02d", n[2], n[1], n[0]); else snprintf(b, sizeof b, v == 40 ? "--%02d%02d" : "--%02d-%02d", n[1], n[0]);
            put(i, "BDAY", "", b, false);
            break;
        }
        default: break;
    }
    return true;
}

std::vector<std::pair<std::string, std::string>> Card::all() const {
    std::vector<std::pair<std::string, std::string>> r;
    static const char* const ORDER[] = {"ORG", "TITLE", "TEL", "EMAIL", "ADR", "BDAY", "URL", "NOTE"};
    for (const char* n : ORDER) for (const Line& l : lines) {
        if (l.name != n || trimmed(l.value).empty()) continue;
        const std::string_view o = n;
        std::string label = o == "ORG" ? "Company" : o == "TITLE" ? "Job" : o == "EMAIL" ? "Email" : o == "ADR" ? "Address" : o == "BDAY" ? "Birthday" : o == "URL" ? "Web" : "Note", value = l.value;
        if (o == "TEL") label = type(l.types, "FAX") ? "Fax" : type(l.types, "CELL") ? "Mobile" : type(l.types, "HOME") ? "Home" : type(l.types, "WORK") ? "Work" : "Phone";
        else if (o == "BDAY") {
            static const char* const M[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
            int y, m, d;
            if (readDay(l.value, y, m, d)) value = std::to_string(d) + " " + M[m - 1] + (y ? " " + std::to_string(y) : "");
        }
        r.push_back({label, value});
    }
    return r;
}

bool Card::has(std::string_view what) const {
    if (what.empty()) return true;
    // At the start of any word.
    for (size_t i = sorted.find(what); i != std::string::npos; i = sorted.find(what, i + 1)) if (i == 0 || sorted[i - 1] == ' ' || sorted[i - 1] == '-' || sorted[i - 1] == '\'' || sorted[i - 1] == '(') return true;
    std::string digits;
    for (char c : what) if (c >= '0' && c <= '9') digits += c; else if (c != ' ' && c != '+') return false;
    if (digits.empty()) return false;
    for (const Line& l : lines) if (l.name == "TEL") { std::string n; for (char c : l.value) if (c >= '0' && c <= '9') n += c; if (in(n, digits)) return true; }
    return false;
}

void Card::tidy() {
    shown.clear();
    std::string company, mail;
    for (const Line& l : lines) {
        if (l.name == "FN" && shown.empty()) shown = flat(trimmed(l.value));
        if (l.name == "ORG" && company.empty()) company = l.value;
        if (l.name == "EMAIL" && mail.empty()) mail = l.value;
    }
    if (shown.empty()) for (const Line& l : lines) if (l.name == "N") shown = flat(trimmed(l.value));
    if (shown.empty()) shown = !company.empty() ? company : !mail.empty() ? mail : "No name";
    sorted = simple(shown + (company.empty() || company == shown ? "" : " " + company));
}

bool Book::parse(std::string_view f) {
    cards.clear();
    if (f.substr(0, 3) == "\xEF\xBB\xBF") f.remove_prefix(3);
    bool inside = false;
    int nested = 0;
    Card c;
    auto finish = [&] { if (inside && !c.lines.empty()) { c.tidy(); cards.push_back(std::move(c)); } c = Card(); inside = false; nested = 0; };
    for (size_t at = 0; at < f.size();) {
        // A line, with what it's folded onto. (Its bytes are kept just as they are.)
        const size_t start = at;
        size_t end = std::min(f.find('\n', at), f.size());
        const std::string head = capitals(f.substr(start, std::min(end - start, f.substr(start, end - start).find(':'))));
        const bool quoted = in(head, "QUOTED-PRINTABLE");
        for (;;) {
            size_t e = end;
            if (e > at && f[e - 1] == '\r') e--;
            const bool soft = quoted && e > at && f[e - 1] == '=';
            at = end + 1;
            if (at >= f.size()) break;
            if (!soft && f[at] != ' ' && f[at] != '\t') break;
            end = std::min(f.find('\n', at), f.size());
        }
        at = std::min(at, f.size());
        const std::string_view raw = f.substr(start, at - start);
        if (trimmed(std::string(raw.substr(0, 40))).empty() && raw.size() < 40) { if (inside && !c.lines.empty() && in(c.lines.back().types, "BASE64")) c.lines.back().raw += raw; continue; }
        if (head == "BEGIN" && in(capitals(raw), "VCARD") && !nested) {
            if (!inside) { inside = true; continue; }
            nested++;                                // 2.1 lets one have another in it
        } else if (head == "END" && in(capitals(raw), "VCARD")) {
            if (nested) nested--; else { finish(); continue; }
        }
        if (!inside) continue;
        Line l;
        l.raw = raw;
        if (l.raw.empty() || l.raw.back() != '\n') l.raw += "\r\n";
        if (nested || head == "BEGIN" || head == "END") { c.lines.push_back(std::move(l)); continue; }
        size_t semi = std::min(head.find(';'), head.size()), dot = head.find('.');
        if (dot == std::string::npos || dot > semi) dot = 0; else dot++;
        l.name = head.substr(dot, semi - dot);
        if (semi < head.size()) l.types = head.substr(semi + 1);
        const bool list = l.name == "N" || l.name == "ADR" || l.name == "ORG";
        if (list || l.name == "FN" || l.name == "TEL" || l.name == "EMAIL" || l.name == "NOTE" || l.name == "BDAY" || l.name == "URL" || l.name == "TITLE") {
            std::string v;
            const size_t colon = raw.find(':');
            if (colon != std::string_view::npos) {
                const std::string_view body = raw.substr(colon + 1);
                if (quoted) v = unquote(body);
                else for (size_t i = 0; i < body.size(); i++) { if (body[i] == '\n') { if (i + 1 < body.size() && (body[i + 1] == ' ' || body[i + 1] == '\t')) i++; } else if (body[i] != '\r') v += body[i]; }
            }
            if (!isUtf8(v)) v = fromLatin(v);
            while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
            auto p = parts(v, list);
            if (l.name == "N") {
                p.resize(5);
                for (int k : {3, 1, 2, 0, 4}) { const std::string t = trimmed(p[size_t(k)]); if (!t.empty()) l.value += (l.value.empty() ? "" : " ") + t; }
            } else l.value = list ? joined(p) : p[0];
            if (l.name == "TEL" && l.value.substr(0, 4) == "tel:") l.value.erase(0, 4);
        }
        c.lines.push_back(std::move(l));
    }
    finish();
    sort();
    return !cards.empty() || trimmed(std::string(f.substr(0, 100))).empty();
}

void Book::sort() { std::stable_sort(cards.begin(), cards.end(), [](const Card& a, const Card& b) { return a.sorted < b.sorted; }); }

std::string Book::format() const {
    size_t n = 0;
    for (const Card& c : cards) { n += 28; for (const Line& l : c.lines) n += l.raw.size(); }
    std::string out;
    out.reserve(n);
    for (const Card& c : cards) { out += "BEGIN:VCARD\r\n"; for (const Line& l : c.lines) out += l.raw; out += "END:VCARD\r\n"; }
    return out;
}
}
