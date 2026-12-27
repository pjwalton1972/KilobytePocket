// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "post.h"
#include "fat.h"
#include "hardware.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
constexpr const char *FOLDER = "MAIL", *LIST = "MAIL.TXT";
constexpr uint32_t SINCE = 946684800;                // 2000
void put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; i++) s += char(v >> i * 8); }
uint32_t get32(std::string_view s, size_t at) { uint32_t v = 0; for (size_t i = 0; i < 4; i++) v |= uint32_t(uint8_t(s[at + i])) << i * 8; return v; }
bool take(std::string_view s, size_t& at, std::string& out) { const size_t e = s.find('\0', at); if (e == s.npos) return false; out = std::string(s.substr(at, e - at)); at = e + 1; return true; }
std::string oneLine(std::string s) { for (char& c : s) if (uint8_t(c) < 32) c = ' '; return s; }
bool sameAddress(const std::string& a, const std::string& b) { auto low = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }; return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return low(x) == low(y); }); }
bool upperIs(const std::string& s, const char* w) { size_t i = 0; for (; w[i]; i++) if (i >= s.size() || (s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]) != w[i]) return false; return i == s.size(); }
}

int Post::Box::unread() const { int n = 0; for (auto& m : messages) n += !(m.flags & SEEN) && !m.hidden(); return n; }
bool Post::Box::inbox() const { return upperIs(folder, "INBOX"); }
int Post::Box::find(uint32_t uid) const { for (size_t i = 0; i < messages.size(); i++) if (messages[i].uid == uid) return int(i); return -1; }
uint32_t Post::clock() { return hw::clock() + SINCE; }

std::string Post::ranges(const std::vector<uint32_t>& l) {
    std::string s;
    for (size_t i = 0; i < l.size();) {
        size_t k = i;
        while (k + 1 < l.size() && l[k + 1] == l[k] + 1) k++;
        if (!s.empty()) s += ',';
        s += std::to_string(l[i]);
        if (k > i) s += ":" + std::to_string(l[k]);
        i = k + 1;
    }
    return s;
}
std::vector<std::pair<uint32_t, uint32_t>> Post::unranges(std::string_view s) {
    std::vector<std::pair<uint32_t, uint32_t>> l;
    for (size_t i = 0; i < s.size();) {
        uint32_t v[2] = {0, 0}; int n = 0;
        for (; i < s.size() && s[i] != ','; i++) { if (s[i] == ':') n = 1; else if (s[i] >= '0' && s[i] <= '9') v[n] = v[n] * 10 + uint32_t(s[i] - '0'); }
        i++;
        l.push_back({v[0], n ? v[1] : v[0]});
    }
    return l;
}

std::string Post::day(uint32_t date, uint32_t now, bool full) {
    // Days since 1970 to a date, without a calendar.
    auto split = [](uint32_t t, int& y, int& m, int& d) { const int z = int(t / 86400) + 719468, era = z / 146097, doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153; d = doy - (153 * mp + 2) / 5 + 1; m = mp < 10 ? mp + 3 : mp - 9; y = yoe + era * 400 + (m <= 2); };
    int y, m, d, ny, nm, nd;
    split(date, y, m, d); split(now, ny, nm, nd);
    const int hour = int(date / 3600 % 24), minute = int(date / 60 % 60);
    const char clock[6] = {char('0' + hour / 10), char('0' + hour % 10), ':', char('0' + minute / 10), char('0' + minute % 10), 0};
    const std::string month(ui::MONTHS[m - 1]);
    if (full) return std::to_string(d) + " " + month + " " + std::to_string(y) + ", " + clock;
    if (date / 86400 == now / 86400) return clock;
    if (y == ny || now - date < 86400 * 180) return std::to_string(d) + " " + month.substr(0, 3);
    return std::to_string(d) + " " + month.substr(0, 3) + " " + std::to_string(y % 100 + 100).substr(1);
}

// ------------------------------------------------------------ the card

std::string Post::fileOf(const Box& b, uint32_t uid) const {
    std::string s(8, b.letter);
    for (int i = 7; i > 0; i--, uid /= 36) s[size_t(i)] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[uid % 36];
    return s + ".KPM";
}

void Post::load() {
    accounts.clear(); boxes.clear();
    std::string s;
    card.read(FOLDER, LIST, s, 60000);
    for (size_t i = 0; i < s.size();) {
        const size_t e = std::min(s.find('\n', i), s.size());
        std::vector<std::string> p(1);
        for (char c : std::string_view(s).substr(i, e - i)) if (c == '\t') p.emplace_back(); else if (c != '\r') p.back() += c == 1 ? '\n' : c;
        i = e + 1;
        if (p[0] == "keep" && p.size() > 1) keep = std::clamp(atoi(p[1].c_str()), 10, 300);
        else if (p[0] == "every" && p.size() > 1) every = std::clamp(atoi(p[1].c_str()), 0, 1440);
        else if (p[0] == "account" && p.size() > 4) accounts.push_back({p[1], p[2], p[3], p[4]});
        else if (p[0] == "box" && p.size() > 5 && p[3].size() == 1) { boxes.emplace_back(); Box& b = boxes.back(); b.account = p[1]; b.folder = p[2]; b.letter = p[3][0]; b.valid = uint32_t(strtoul(p[4].c_str(), nullptr, 10)); b.total = uint32_t(strtoul(p[5].c_str(), nullptr, 10)); }
    }
    for (auto& b : boxes) loadBox(b);
    loadShelves();
}

void Post::loadBox(Box& b) {
    std::string s;
    if (!card.read(FOLDER, std::string(1, b.letter) + "_BOX.KPX", s, 400000) || s.compare(0, 4, "KPX1") != 0) return;
    for (size_t at = 4; at + 15 <= s.size();) {
        Message m;
        m.uid = get32(s, at); m.date = get32(s, at + 4); m.size = get32(s, at + 8);
        m.flags = uint8_t(s[at + 12]); m.files = uint8_t(s[at + 13]); m.todo = uint8_t(s[at + 14]);
        at += 15;
        if (!::take(s, at, m.who) || !::take(s, at, m.address) || !::take(s, at, m.subject) || !::take(s, at, m.to)) break;
        b.messages.push_back(std::move(m));
    }
}
bool Post::saveBox(Box& b) {
    std::string s = "KPX1";
    size_t n = 4;
    for (auto& m : b.messages) n += 19 + m.who.size() + m.address.size() + m.subject.size() + m.to.size();
    s.reserve(n);
    for (auto& m : b.messages) { put32(s, m.uid); put32(s, m.date); put32(s, m.size); s += char(m.flags); s += char(m.files); s += char(m.todo); for (auto* w : {&m.who, &m.address, &m.subject, &m.to}) { s += *w; s += '\0'; } }
    if (!card.write(FOLDER, std::string(1, b.letter) + "_BOX.KPX", s, ui::now().dos)) return false;
    b.changed = false;
    return true;
}
bool Post::save() {
    const uint32_t when = ui::now().dos;
    bool any = listChanged, good = true;
    for (auto& b : boxes) any |= b.changed;
    if (!any) return true;
    card.makeFolder(FOLDER, when);                   // if there isn't one
    for (auto& b : boxes) if (b.changed) good &= saveBox(b);
    std::string s = "keep\t" + std::to_string(keep) + "\r\nevery\t" + std::to_string(every) + "\r\n";
    auto one = [](std::string v) { for (char& c : v) { if (c == '\n') c = 1; if (c == '\t' || c == '\r') c = ' '; } return v; };
    for (auto& a : accounts) s += "account\t" + one(a.id) + "\t" + one(a.address) + "\t" + one(a.name) + "\t" + one(a.sign) + "\r\n";
    int unread = 0;
    for (auto& b : boxes) { s += "box\t" + one(b.account) + "\t" + one(b.folder) + "\t" + b.letter + "\t" + std::to_string(b.valid) + "\t" + std::to_string(b.total) + "\r\n"; if (b.inbox()) unread += b.unread(); }
    s += "unread\t" + std::to_string(unread) + "\r\n";
    good &= card.write(FOLDER, LIST, s, when);
    if (good) listChanged = false;
    failed = !good;
    return good;
}
std::string Post::summary(Fat& card) {
    std::string s;
    if (!card.read(FOLDER, LIST, s, 60000)) return "By cable or WiFi";
    const size_t i = s.rfind("unread\t");
    const int n = i == std::string::npos ? 0 : atoi(s.c_str() + i + 7);
    return n ? std::to_string(n) + " not read yet" : "Nothing new";
}

Post::Box& Post::box(const std::string& account, const std::string& folder) {
    for (auto& b : boxes) if (b.account == account && b.folder == folder) return b;
    boxes.emplace_back();
    Box& b = boxes.back();
    b.account = account; b.folder = folder;
    for (char c = 'A'; c <= 'Z'; c++) if (std::none_of(boxes.begin(), boxes.end() - 1, [&](const Box& x) { return x.letter == c; })) { b.letter = c; break; }
    listChanged = b.changed = true;
    return b;
}
void Post::dropBox(size_t n) {
    Box& b = boxes[n];
    while (!b.messages.empty()) { forget(b, b.messages.size() - 1); ui::poll(); }
    card.remove(FOLDER, std::string(1, b.letter) + "_BOX.KPX");
    boxes.erase(boxes.begin() + long(n));
    listChanged = true;
}
std::string Post::without(const std::vector<Account>& l) const {
    for (auto& a : accounts) if (std::none_of(l.begin(), l.end(), [&](const Account& b) { return a.id == b.id || sameAddress(a.address, b.address); }))
        for (auto& b : boxes) if (b.account == a.id && !b.messages.empty()) return a.address;
    return "";
}
void Post::nowHas(const std::vector<Account>& l) {
    card.makeFolder(FOLDER, ui::now().dos);          // if there isn't one
    auto has = [&](const std::string& id) { return std::any_of(l.begin(), l.end(), [&](const Account& a) { return a.id == id; }); };
    // One that's come by way of another computer has another ID there, and it's the same mail.
    for (auto& a : accounts) if (!has(a.id)) for (auto& b : l) if (sameAddress(a.address, b.address)) {
        for (auto& x : boxes) if (x.account == a.id) x.account = b.id;
        for (Shelf s : {DRAFTS, WAITING}) { const auto all = shelf[s]; for (auto& k : all) { Letter t; std::string name = k.name; if (take(s, name, t) && t.account == a.id) { t.account = b.id; put(s, t, name); } } }
        break;
    }
    for (size_t i = boxes.size(); i--;) if (!has(boxes[i].account)) dropBox(i);
    accounts = l;
    for (auto& a : l) box(a.id, "INBOX");
    listChanged = true;
}
const Post::Account* Post::account(const std::string& id) const { for (auto& a : accounts) if (a.id == id) return &a; return nullptr; }
void Post::forget(Box& b, size_t n) { card.remove(FOLDER, fileOf(b, b.messages[n].uid)); b.messages.erase(b.messages.begin() + long(n)); b.changed = true; }

bool Post::read(const Box& b, uint32_t uid, Whole& w) {
    std::string s;
    size_t at = 0;
    if (!card.read(FOLDER, fileOf(b, uid), s, 300000)) return false;
    if (!::take(s, at, w.to) || !::take(s, at, w.cc) || !::take(s, at, w.subject) || !::take(s, at, w.id) || !::take(s, at, w.reply)) return false;
    w.page = s.substr(at);
    return true;
}

// ------------------------------------------------------------ what comes, and what's asked

bool Post::arrived(const std::string& s, std::vector<size_t>& asked, bool& fresh) {
    fresh = false;
    if (s.size() < 22 || uint8_t(s[0]) >= asked.size() || asked[uint8_t(s[0])] >= boxes.size()) return false;
    Box& b = boxes[asked[uint8_t(s[0])]];
    Message m;
    m.uid = get32(s, 1); m.date = get32(s, 5); m.flags = uint8_t(s[9]); m.files = uint8_t(s[10]); m.size = get32(s, 11);
    size_t at = 15;
    if (!::take(s, at, m.who) || !::take(s, at, m.address)) return false;
    const size_t rest = at;
    std::string to, cc;
    if (!::take(s, at, to) || !::take(s, at, cc) || !::take(s, at, m.subject)) return false;
    if (!card.write(FOLDER, fileOf(b, m.uid), s.substr(rest), ui::now().dos)) { failed = true; return false; }
    if (const int n = b.find(m.uid); n >= 0) b.messages.erase(b.messages.begin() + n);
    fresh = !(m.flags & SEEN);
    auto i = std::lower_bound(b.messages.begin(), b.messages.end(), m, [](const Message& x, const Message& y) { return x.date != y.date ? x.date > y.date : x.uid > y.uid; });
    b.messages.insert(i, std::move(m));
    b.changed = true;
    return true;
}

bool Post::updated(const std::string& s, std::vector<size_t>& asked) {
    if (s.size() < 18 || uint8_t(s[0]) >= asked.size() || asked[uint8_t(s[0])] >= boxes.size()) return false;
    Box& b = boxes[asked[uint8_t(s[0])]];
    if (s[5] & 1) while (!b.messages.empty()) { forget(b, b.messages.size() - 1); ui::poll(); }              // they aren't the ones they were
    b.valid = get32(s, 1); b.total = get32(s, 6);
    size_t at = 14;
    std::string l[4];
    for (auto& w : l) if (!::take(s, at, w)) return false;
    auto in = [](const std::vector<std::pair<uint32_t, uint32_t>>& r, uint32_t u) { for (auto& [x, y] : r) if (u >= x && u <= y) return true; return false; };
    const auto lost = unranges(l[0]), seen = unranges(l[1]), star = unranges(l[2]), answered = unranges(l[3]);
    for (size_t i = b.messages.size(); i--;) {
        Message& m = b.messages[i];
        if (in(lost, m.uid)) { forget(b, i); ui::poll(); continue; }
        // It's been told of these, so what it says now is how they are.
        if (m.told & DO_SEEN) m.todo &= uint8_t(~DO_SEEN);
        if (m.told & DO_STAR) m.todo &= uint8_t(~DO_STAR);
        m.told = 0;
        uint8_t f = 0;
        f |= m.todo & DO_SEEN ? m.flags & SEEN : in(seen, m.uid) ? SEEN : 0;
        f |= m.todo & DO_STAR ? m.flags & STAR : in(star, m.uid) ? STAR : 0;
        f |= in(answered, m.uid) ? ANSWERED : 0;
        m.flags = f;
    }
    b.changed = listChanged = true;
    return true;
}

std::string Post::request(std::vector<size_t>& asked) {
    std::string s = "K\t" + std::to_string(keep) + "\n";
    asked.clear();
    for (size_t i = 0; i < boxes.size(); i++) {
        Box& b = boxes[i];
        std::vector<uint32_t> held;
        const std::string what = b.account + "\t" + b.folder + "\t" + std::to_string(b.valid) + "\t";
        for (auto& m : b.messages) {
            held.push_back(m.uid);
            m.told = m.todo;
            auto say = [&](char c, const std::string& to = "") { s += "C\t" + what + std::to_string(m.uid) + "\t" + c + "\t" + to + "\n"; };
            if (m.todo & DO_SEEN) say(m.flags & SEEN ? 'S' : 's');
            if (m.todo & DO_STAR) say(m.flags & STAR ? 'F' : 'f');
            if (m.todo & GONE) say('D'); else if (m.todo & FILED) say('A'); else if (m.todo & MOVED) say('V', m.to);
        }
        std::sort(held.begin(), held.end());
        s += "B\t" + what + ranges(held) + "\n";
        asked.push_back(i);
    }
    return s;
}

// ------------------------------------------------------------ what's written here

std::string Post::Letter::format() const {
    std::string s;
    auto line = [&](const char* k, const std::string& v) { if (!v.empty()) s += std::string(k) + "\t" + oneLine(v) + "\n"; };
    line("Id", id); line("From", account); line("To", to); line("Cc", cc); line("Bcc", bcc); line("Subject", subject); line("Reply", answersId); line("Answers", answers);
    for (auto& f : files) line("File", f);
    return s + "\n" + text;
}
bool Post::Letter::parse(const std::string& s) {
    *this = {};
    for (size_t i = 0; i < s.size();) {
        const size_t e = std::min(s.find('\n', i), s.size()), t = s.find('\t', i);
        if (e == i) { text = s.substr(e + 1); return true; }
        if (t < e) {
            const std::string k = s.substr(i, t - i), v = s.substr(t + 1, e - t - 1);
            if (k == "Id") id = v; else if (k == "From") account = v; else if (k == "To") to = v; else if (k == "Cc") cc = v; else if (k == "Bcc") bcc = v; else if (k == "Subject") subject = v;
            else if (k == "Reply") answersId = v; else if (k == "Answers") answers = v; else if (k == "File") files.push_back(v);
        }
        i = e + 1;
    }
    return false;
}

void Post::loadShelves() {
    std::vector<Fat::Entry> files;
    card.list(FOLDER, files);
    for (int k = 0; k < SHELVES; k++) {
        shelf[k].clear();
        for (auto& f : files) if (f.name.size() == 12 && f.name.substr(8) == endOf(Shelf(k))) {
            std::string s;
            card.read(FOLDER, f.name, s, 2000);
            Letter l;
            if (s.find("\n\n") == std::string::npos && s[0] != '\n') s += "\n\n";
            l.parse(s);
            shelf[k].push_back({f.name, l.to.empty() ? l.cc : l.to, l.subject, "", f.when});
        }
        std::stable_sort(shelf[k].begin(), shelf[k].end(), [](const Kept& a, const Kept& b) { return a.when != b.when ? a.when > b.when : a.name > b.name; });
    }
}
bool Post::put(Shelf s, Letter& l, std::string& name) {
    const ui::Now t = ui::now();
    card.makeFolder(FOLDER, t.dos);
    if (name.empty()) {
        uint32_t n = hw::clock();
        auto called = [&] { std::string w(8, '0'); uint32_t v = n; for (int i = 7; i >= 0; i--, v >>= 4) w[size_t(i)] = "0123456789ABCDEF"[v & 15]; return w; };
        for (bool used = true; used; n++) { used = false; name = called(); for (auto& k : shelf) for (auto& x : k) used |= x.name.compare(0, 8, name) == 0; }
        name += endOf(s);
    }
    if (!card.write(FOLDER, name, l.format(), t.dos)) { failed = true; return false; }
    auto& v = shelf[s];
    std::erase_if(v, [&](const Kept& k) { return k.name == name; });
    v.insert(v.begin(), {name, l.to.empty() ? l.cc : l.to, l.subject, "", t.dos});
    return true;
}
bool Post::take(Shelf, const std::string& name, Letter& l) { std::string s; return card.read(FOLDER, name, s, 200000) && l.parse(s); }
void Post::bin(Shelf s, const std::string& name) { const std::string n = name; card.remove(FOLDER, n); std::erase_if(shelf[s], [&](const Kept& k) { return k.name == n; }); }
void Post::move(Shelf from, const std::string& name, Shelf to) {
    const std::string was = name;
    Letter l;
    if (!take(from, was, l)) return;
    std::string n = was.substr(0, 8) + endOf(to);
    if (put(to, l, n)) bin(from, was);
    // What's been sent is on the server too.
    while (to == SENT && shelf[SENT].size() > 50) bin(SENT, shelf[SENT].back().name);
}
void Post::wrong(const std::string& name, const std::string& why) { for (auto& k : shelf[WAITING]) if (k.name == name) k.wrong = why; }
