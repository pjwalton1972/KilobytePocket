// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Scott Adams's adventures, and others made the same way, in the form that Alan Cox's ScottFree reads. What each number means was
// learnt from ScottFree (GPL v2 or later), and saved games are the same as its.
#include "story.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace story {
namespace {
enum { CARRIED = 255, LAMP = 9, DARK = 15, LAMP_OUT = 16, BACKS = 40 };

// What's in the file, in order: numbers, and words in quotes.
class Reader {
public:
    explicit Reader(const std::string& f) : s(f) {}
    bool good = true;
    int number() {
        space();
        const size_t from = at;
        if (at < s.size() && (s[at] == '-' || s[at] == '+')) at++;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9' && at < from + 8) at++;
        if (at == from) { good = false; return 0; }
        return atoi(s.substr(from, at - from).c_str());
    }
    std::string words() {
        space();
        std::string w;
        if (at >= s.size() || s[at] != '"') { good = false; return w; }
        for (at++; at < s.size(); at++) {
            if (s[at] == '"') { if (at + 1 < s.size() && s[at + 1] == '"') { w += '"'; at++; continue; } at++; return w; }
            if (s[at] == '`') w += '"'; else if (s[at] == '\n' || uint8_t(s[at]) >= 32) w += s[at];
        }
        good = false;
        return w;
    }
private:
    const std::string& s;
    size_t at = 0;
    void space() { while (at < s.size() && (uint8_t(s[at]) <= 32 || s[at] == 0x1A)) at++; }
};

char big(char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; }

class Scott : public Teller {
public:
    explicit Scott(Stage& s) : out(s) {}

    // 0: it isn't one. 1: it's damaged. 2: it's fine.
    int load(const std::string& f) {
        size_t i = 0;
        while (i < f.size() && uint8_t(f[i]) <= 32) i++;
        if (i == f.size() || f[i] < '0' || f[i] > '9') return 0;
        Reader r(f);
        r.number();
        const int ni = r.number(), na = r.number(), nw = r.number(), nr = r.number();
        most = r.number(); start = r.number(); treasures = r.number(); length = r.number(); refill = r.number();
        const int nm = r.number(); hoard = r.number();
        if (!r.good) return 0;
        for (int n : {ni, na, nw, nr, nm}) if (n < 0 || n > 4000) return 0;
        if (length < 1 || length > 20 || start < 0 || start > nr) return 0;
        lines.resize(size_t(na) + 1);
        for (auto& l : lines) for (int& v : l) { v = r.number(); if (v < 0) r.good = false; }
        if (!r.good) return 0;
        for (int k = 0; k <= nw; k++) { verbs.push_back(r.words()); nouns.push_back(r.words()); }
        for (int k = 0; k <= nr; k++) { Room x; for (int& e : x.exits) { e = r.number(); if (e < 0 || e > nr) e = 0; } x.words = r.words(); rooms.push_back(x); }
        for (int k = 0; k <= nm; k++) messages.push_back(r.words());
        for (int k = 0; k <= ni; k++) {
            Item x;
            x.words = r.words();
            if (const size_t a = x.words.find('/'); a != std::string::npos && x.words != "//" && x.words.compare(a, 2, "/*")) { const size_t b = x.words.find('/', a + 1); x.name = x.words.substr(a + 1, b == std::string::npos ? b : b - a - 1); x.words.erase(a); }
            x.first = uint8_t(r.number());
            items.push_back(x);
        }
        if (!r.good) return 1;
        luck = out.chance();
        afresh();
        return 2;
    }

    bool over() const override { return ended; }
    void afresh() override {
        room = start; other = 0; count = 0; flags = 0; lamp = refill;
        std::fill(counts, counts + 16, 0); std::fill(places, places + 16, 0);
        for (auto& i : items) i.at = i.first;
        backs.clear(); shown.clear(); ended = false; waiting = false;
    }

    void tell() override {
        while (!ended) {
            if (!waiting) { perform(0, 0); if (ended) break; }
            waiting = false;
            look();
            std::string s;
            say("\n>");
            backs.push_back(keep());
            if (backs.size() > BACKS) backs.erase(backs.begin());
            const int k = out.line(s, 100, 0, "");
            if (k == ELSEWHERE) { waiting = true; shown.clear(); continue; }
            if (k == LEFT || k == TOOK_BACK) backs.pop_back();
            if (k == LEFT) { waiting = true; asked = true; return; }
            if (k == TOOK_BACK) { if (!backs.empty()) { take(backs.back()); backs.pop_back(); shown.clear(); } waiting = true; quietly = true; continue; }
            turn(s);
        }
    }

    // ScottFree's own.
    std::string keep() const override {
        std::string s;
        auto n = [&](long v, char e) { s += std::to_string(v); s += e; };
        for (int i = 0; i < 16; i++) { n(counts[i], ' '); n(places[i], '\n'); }
        n(long(flags), ' '); n(flags >> DARK & 1, ' '); n(room, ' '); n(count, ' '); n(other, ' '); n(lamp, '\n');
        for (auto& i : items) n(i.at, '\n');
        return s;
    }
    bool resume(const std::string& s) override { if (!take(s)) return false; ended = false; waiting = true; quietly = true; shown = looks(); return true; }

private:
    struct Room { int exits[6]; std::string words; };
    struct Item { std::string words, name; int at = 0, first = 0; };
    Stage& out;
    std::vector<std::array<int, 8>> lines;           // verb and noun, five conditions, and four things to do in twos
    std::vector<std::string> verbs, nouns, messages, backs;
    std::vector<Room> rooms;
    std::vector<Item> items;
    int most = 0, start = 0, treasures = 0, length = 3, refill = 0, hoard = 0;
    int room = 0, other = 0, count = 0, lamp = 0, counts[16] = {}, places[16] = {};
    uint32_t flags = 0, luck = 1;
    bool ended = false, waiting = false, asked = false, quietly = false, inAll = false;
    std::string typed_, shown;                       // the noun as it was typed; and how the room looked when it was last said

    void say(const std::string& s) { for (char c : s) out.print(uint8_t(c)); }
    bool take(const std::string& s) {
        std::vector<long> v;
        for (size_t i = 0; i < s.size();) { while (i < s.size() && uint8_t(s[i]) <= 32) i++; if (i == s.size()) break; char* e; const long n = strtol(s.c_str() + i, &e, 10); if (e == s.c_str() + i) return false; v.push_back(n); i = size_t(e - s.c_str()); }
        if (v.size() != 38 + items.size() || v[34] < 0 || size_t(v[34]) >= rooms.size() || v[36] < 0 || size_t(v[36]) >= rooms.size()) return false;
        for (size_t i = 0; i < 16; i++) if (v[i * 2 + 1] < 0 || size_t(v[i * 2 + 1]) >= rooms.size()) return false;
        for (size_t i = 0; i < 16; i++) { counts[i] = int(v[i * 2]); places[i] = int(v[i * 2 + 1]); }
        flags = uint32_t(v[32]); if (v[33]) flags |= 1u << DARK;
        room = int(v[34]); count = int(v[35]); other = int(v[36]); lamp = int(v[37]);
        for (size_t i = 0; i < items.size(); i++) items[i].at = uint8_t(v[38 + i]);
        return true;
    }
    int percent() { luck = 0x015A4E35u * luck + 1; return int((luck >> 16 & 0x7FFF) % 100); }
    bool same(const std::string& a, const std::string& b) const {           // as far as the game looks
        for (size_t i = 0; i < size_t(length); i++) { const char x = i < a.size() ? big(a[i]) : char(0), y = i < b.size() ? big(b[i]) : char(0); if (x != y) return false; if (!x) return true; }
        return true;
    }
    int find(const std::string& w, const std::vector<std::string>& l) const {
        int n = 1;
        for (size_t i = 1; i < l.size(); i++) { const bool like = !l[i].empty() && l[i][0] == '*'; if (!like) n = int(i); if (same(w, like ? l[i].substr(1) : l[i])) return n; }
        return -1;
    }
    int itemCalled(const std::string& w, int at) const {
        const int n = find(w, nouns);
        const std::string& m = n > 0 ? nouns[size_t(n)] : w;
        for (size_t i = 0; i < items.size(); i++) if (!items[i].name.empty() && items[i].at == at && same(items[i].name, m)) return int(i);
        return -1;
    }
    int carried() const { int n = 0; for (auto& i : items) n += i.at == CARRIED; return n; }
    bool lampHere() const { return items.size() > LAMP && (items[LAMP].at == CARRIED || items[LAMP].at == room); }
    bool dark() const { return flags >> DARK & 1 && !lampHere(); }

    std::string looks() const {
        if (dark()) return "I can't see. It is too dark!\n";
        const Room& r = rooms[size_t(room)];
        std::string s = !r.words.empty() && r.words[0] == '*' ? r.words.substr(1) : "I'm in a " + r.words;
        s += "\n";
        static const char* const NAMES[6] = {"North", "South", "East", "West", "Up", "Down"};
        std::string e, i;
        for (int k = 0; k < 6; k++) if (r.exits[k]) e += (e.empty() ? "" : ", ") + std::string(NAMES[k]);
        s += "Obvious exits: " + (e.empty() ? "none" : e) + ".\n";
        for (auto& x : items) if (x.at == room) i += (i.empty() ? "" : ". ") + x.words;
        if (!i.empty()) s += "I can also see: " + i + ".\n";
        return s;
    }
    void look() {
        std::string place = dark() ? "in the dark" : rooms[size_t(room)].words;
        if (!place.empty() && place[0] == '*') place.erase(0, 1);
        place = place.substr(0, place.find('\n'));
        if (place.compare(0, 6, "I'm in") == 0) { place.erase(0, 6); while (!place.empty() && place[0] == ' ') place.erase(0, 1); }
        if (!place.empty()) place[0] = big(place[0]);
        out.status(place, "Carrying " + std::to_string(carried()) + " of " + std::to_string(most));
        const std::string s = looks();
        if (quietly) { quietly = false; shown = s; if (!asked) say(s); asked = false; return; }
        asked = false;
        if (s == shown) return;
        shown = s;
        say("\n" + s);
    }

    void turn(const std::string& s) {
        std::string w[2];
        size_t i = 0;
        for (auto& x : w) { while (i < s.size() && s[i] == ' ') i++; while (i < s.size() && s[i] != ' ') x += s[i++]; }
        if (w[0].empty()) { waiting = true; return; }
        typed_ = w[1];
        if (same(w[0], "RESTORE") && w[0].size() > 3 && find(w[0], verbs) < 0) { std::string f; if (out.restore(f) && take(f)) { say("Restored.\n"); shown.clear(); } waiting = true; return; }
        if (w[1].empty() && w[0].size() == 1) {
            static const char* const SHORT[7] = {"NORTH", "SOUTH", "EAST", "WEST", "UP", "DOWN", "INVENTORY"};
            for (const char* x : SHORT) if (big(w[0][0]) == x[0]) w[0] = x;
        }
        int verb, noun = find(w[0], nouns);
        // GO is taken for granted.
        if (noun >= 1 && noun <= 6) verb = 1; else { verb = find(w[0], verbs); noun = w[1].empty() ? 0 : find(w[1], nouns); }
        if (verb < 0) {
            if (same(w[0], "LOOK")) { shown.clear(); waiting = true; return; }
            say("I don't know how to \"" + w[0] + "\" something.\n"); waiting = true; return;
        }
        const int k = perform(verb, noun);
        if (k == -1) say("I don't understand your command.\n");
        else if (k == -2) say("I can't do that yet.\n");
        if (ended) return;
        // The lamp burns while there is one.
        if (items.size() > LAMP && items[LAMP].at && lamp != -1) {
            if (--lamp < 1) { flags |= 1u << LAMP_OUT; if (lampHere()) say("Your light has run out.\n"); if (lamp < 0) lamp = 0; }
            else if (lamp < 25 && lampHere() && lamp % 5 == 0) say("Your light is growing dim.\n");
        }
    }

    void end() { say("The game is now over.\n"); ended = true; }

    // One line of the game. 0: its conditions weren't met. 2: there's more of it on the next.
    int line(const std::array<int, 8>& l) {
        int given[5] = {}, n = 0, used = 0;
        const int M = int(items.size());
        for (int c = 1; c <= 5; c++) {
            const int k = l[size_t(c)] % 20, v = l[size_t(c)] / 20;
            const int at = v < M ? items[size_t(v)].at : 0, first = v < M ? items[size_t(v)].first : 0;
            bool ok = true;
            switch (k) {
                case 0: given[n++] = v; break;
                case 1: ok = at == CARRIED; break;
                case 2: ok = at == room; break;
                case 3: ok = at == CARRIED || at == room; break;
                case 4: ok = room == v; break;
                case 5: ok = at != room; break;
                case 6: ok = at != CARRIED; break;
                case 7: ok = room != v; break;
                case 8: ok = v < 32 && flags >> v & 1; break;
                case 9: ok = !(v < 32 && flags >> v & 1); break;
                case 10: ok = carried(); break;
                case 11: ok = !carried(); break;
                case 12: ok = at != CARRIED && at != room; break;
                case 13: ok = at; break;
                case 14: ok = !at; break;
                case 15: ok = count <= v; break;
                case 16: ok = count > v; break;
                case 17: ok = at == first; break;
                case 18: ok = at != first; break;
                case 19: ok = count == v; break;
            }
            if (!ok) return 0;
        }
        auto next = [&] { return used < 5 ? given[used++] : 0; };
        Item none;
        auto item = [&]() -> Item& { const int i = next(); return i < M ? items[size_t(i)] : none; };
        auto to = [&](int r) { room = r >= 0 && size_t(r) < rooms.size() ? r : room; };
        bool more = false;
        for (int a : {l[6] / 150, l[6] % 150, l[7] / 150, l[7] % 150}) {
            if ((a >= 1 && a < 52) || a > 101) { const size_t m = size_t(a > 101 ? a - 50 : a); if (m < messages.size()) say(messages[m] + "\n"); continue; }
            switch (a) {
                case 52: if (carried() >= most) { say("I've too much to carry!\n"); break; } item().at = CARRIED; break;
                case 53: item().at = room; break;
                case 54: to(next()); break;
                case 55: case 59: item().at = 0; break;
                case 56: flags |= 1u << DARK; break;
                case 57: flags &= ~(1u << DARK); break;
                case 58: flags |= 1u << (next() & 31); break;
                case 60: flags &= ~(1u << (next() & 31)); break;
                case 61: say("I am dead.\n"); flags &= ~(1u << DARK); room = int(rooms.size()) - 1; break;
                case 62: { Item& i = item(); i.at = uint8_t(next()); break; }
                case 63: end(); return 0;
                case 64: case 76: shown.clear(); break;
                case 65: {
                    int k = 0;
                    for (auto& i : items) k += i.at == hoard && !i.words.empty() && i.words[0] == '*';
                    say("I've stored " + std::to_string(k) + (k == 1 ? " treasure" : " treasures") + ". On a scale of 0 to 100, that rates " + std::to_string(treasures ? k * 100 / treasures : 0) + ".\n");
                    if (k == treasures) { say("Well done.\n"); end(); return 0; }
                    break;
                }
                case 66: { std::string s; for (auto& i : items) if (i.at == CARRIED) s += (s.empty() ? "" : ". ") + i.words; say("I'm carrying:\n" + (s.empty() ? "Nothing" : s) + ".\n"); break; }
                case 67: flags |= 1; break;
                case 68: flags &= ~1u; break;
                case 69: lamp = refill; if (M > LAMP) items[LAMP].at = CARRIED; flags &= ~(1u << LAMP_OUT); break;
                case 71: say(out.save(keep()) ? "Saved.\n" : "It wasn't saved.\n"); break;
                case 72: { Item &x = item(), &y = item(); std::swap(x.at, y.at); break; }
                case 73: more = true; break;
                case 74: item().at = CARRIED; break;
                case 75: { Item& x = item(); x.at = item().at; break; }
                case 77: if (count >= 0) count--; break;
                case 78: say(std::to_string(count) + " "); break;
                case 79: count = next(); break;
                case 80: std::swap(room, other); break;
                case 81: std::swap(count, counts[next() & 15]); break;
                case 82: count += next(); break;
                case 83: count = std::max(-1, count - next()); break;
                case 84: say(typed_); break;
                case 85: say(typed_ + "\n"); break;
                case 86: say("\n"); break;
                case 87: std::swap(room, places[next() & 15]); break;
                case 89: next(); break;
                default: break;                      // clearing the screen, and waiting, aren't wanted here
            }
        }
        return more ? 2 : 1;
    }

    // What there is to do for that, or if the verb's 0 whatever happens by itself. 0: something was done. -1: nothing's about it. -2: not as things are.
    int perform(int verb, int noun) {
        if (verb == 1 && noun <= 0) { say("Give me a direction too.\n"); return 0; }
        if (verb == 1 && noun <= 6) {
            const bool d = dark();
            if (d) say("Dangerous to move in the dark!\n");
            if (const int to = rooms[size_t(room)].exits[noun - 1]) { room = to; return 0; }
            if (d) { say("I fell down and broke my neck.\n"); end(); return 0; }
            say("I can't go in that direction.\n");
            return 0;
        }
        int found = -1;
        bool again = false;
        for (size_t i = 0; i < lines.size(); i++) {
            const int v = lines[i][0] / 150, n = lines[i][0] % 150;
            if (lines[i][0]) again = false;
            if (verb && found == 0 && !again) break;
            if (v != verb && !(again && !lines[i][0])) continue;
            const bool lucky = !v && percent() < n;
            if (!lucky && !again && !(v && (n == noun || !n))) continue;
            if (found == -1) found = -2;
            if (const int k = line(lines[i])) {
                found = 0;
                if (k == 2) again = true;            // and so are all that follow with nothing to say what they're for
                if (verb && !again) return 0;
            }
            if (ended) return 0;
        }
        if (!found || inAll || (verb != 10 && verb != 18)) return found;
        // Taking and dropping need no lines of their own.
        const bool take_ = verb == 10;
        if (typed_.size() == 3 && big(typed_[0]) == 'A' && big(typed_[1]) == 'L' && big(typed_[2]) == 'L') {
            if (take_ && dark()) { say("It is dark.\n"); return 0; }
            bool any = false;
            const std::string was = typed_;
            for (size_t i = 0; i < items.size() && !ended; i++) if (items[i].at == (take_ ? room : int(CARRIED)) && !items[i].name.empty() && items[i].name[0] != '*') {
                typed_ = items[i].name;
                inAll = true; perform(verb, find(items[i].name, nouns)); inAll = false;
                if (take_ && carried() >= most) { say("I've too much to carry.\n"); typed_ = was; return 0; }
                items[i].at = take_ ? int(CARRIED) : room; say(items[i].words + ": O.K.\n"); any = true;
            }
            typed_ = was;
            if (!any) say(take_ ? "Nothing taken.\n" : "Nothing dropped.\n");
            return 0;
        }
        if (typed_.empty() || noun < 0) { say("What?\n"); return 0; }
        if (take_ && carried() >= most) { say("I've too much to carry.\n"); return 0; }
        const int i = itemCalled(typed_, take_ ? room : int(CARRIED));
        if (i < 0) { say("It's beyond my power to do that.\n"); return 0; }
        items[size_t(i)].at = take_ ? int(CARRIED) : room;
        say("O.K.\n");
        return 0;
    }
};
}

std::unique_ptr<Teller> openScott(const std::string& file, Stage& s, std::string& why) {
    auto t = std::make_unique<Scott>(s);
    const int k = t->load(file);
    if (k == 1) why = "It's like one of Scott Adams's, but it's damaged.";
    if (k == 2) return t;
    return nullptr;
}
}
