// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "spell.h"
#include "fat.h"
#include "ui.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "dict.inc"

namespace spell {
namespace {
constexpr const char* FOLDER = "WORDS";
constexpr const char* FILE_ = "MY WORDS.TXT";
std::vector<std::string> own, ignored;               // in Latin 1, as everything here is, and in order

bool letter(uint8_t c) { return uint8_t((c | 32) - 'a') < 26 || (c >= 0xC0 && c != 0xD7 && c != 0xF7); }
bool capital(uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c < 0xDF && c != 0xD7); }
uint8_t small(uint8_t c) { return capital(c) ? uint8_t(c + 32) : c; }
uint8_t big(uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c != 0xF7 && c != 0xFF) ? uint8_t(c - 32) : c; }

// "" if it has a letter that no word here has.
std::string plain(std::string_view s) {
    std::string o;
    for (size_t i = 0; i < s.size();) { uint32_t c = ui::next(s, i); if (c == 0x2019) c = '\''; if (c > 255) return ""; o += char(c); }
    return o;
}
std::string utf(const std::string& s) { std::string o; for (char c : s) o += ui::utf8(uint8_t(c)); return o; }

bool listed(const std::vector<std::string>& l, const std::string& w) { return std::binary_search(l.begin(), l.end(), w); }
void put(std::vector<std::string>& l, const std::string& w) { const auto i = std::lower_bound(l.begin(), l.end(), w); if (i == l.end() || *i != w) l.insert(i, w); }

bool inNet(const char* s, size_t n) {
    uint32_t at = 1, e = 0;
    for (size_t i = 0; i < n; i++) {
        if (!at) return false;
        for (;; at++) { e = NET[at]; if ((e & 255) == uint8_t(s[i])) break; if (e & 256) return false; }
        at = e >> 11;
    }
    return n && e & 512;
}
bool exactly(const std::string& w) { return inNet(w.data(), w.size()) || listed(own, w) || listed(ignored, w); }
// With its capitals as they are, or as they'd be if it weren't at the start of a sentence or in a heading.
bool any(const std::string& w) {
    if (exactly(w)) return true;
    if (w.empty() || !capital(uint8_t(w[0]))) return false;
    std::string l = w;
    l[0] = char(small(uint8_t(w[0])));
    if (exactly(l)) return true;
    if (w.size() < 2 || std::none_of(w.begin() + 1, w.end(), [](char c) { return capital(uint8_t(c)); }) || std::any_of(w.begin(), w.end(), [](char c) { return letter(uint8_t(c)) && !capital(uint8_t(c)); })) return false;
    for (char& c : l) c = char(small(uint8_t(c)));
    if (exactly(l)) return true;
    l[0] = w[0];
    return exactly(l);
}
// The letters without their accents, which is how the dictionary has caf\u00E9 and the like.
char bare(uint8_t c) {
    static const char OF[] = "AAAAAA\0CEEEEIIII\0NOOOOO\0OUUUUY\0\0aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0y";
    return c >= 0xC0 && OF[c - 0xC0] ? OF[c - 0xC0] : char(c);
}
bool good(const std::string& s) {
    std::string w = s;
    if (any(w)) return true;
    for (char& c : w) c = bare(uint8_t(c));
    if (any(w)) return true;
    const size_t n = w.size();
    if (n > 2 && w[n - 2] == '\'' && (w[n - 1] | 32) == 's') return any(w.substr(0, n - 2));
    return n > 2 && w[n - 1] == '\'' && (w[n - 2] | 32) == 's' && any(w.substr(0, n - 1));           // the dogs' dinner
}

// Goes through every word that's near one. What each kind of slip costs, in 10ths:
constexpr int SWAPPED = 7, DOUBLED = 6, LEFT_OUT = 9, PUT_IN = 10, WRONG = 11, VOWEL = 8, FIRST = 5;     // FIRST: more, for the first letter
struct Near {
    std::string w;
    int most;
    struct Found { std::string s; int cost; };
    std::vector<Found> found;
    std::string now;
    int looked = 0;

    static bool vowel(char c) { return strchr("aeiouy", c) != nullptr; }
    void got(int cost) {
        for (auto& f : found) if (f.s == now) { f.cost = std::min(f.cost, cost); return; }
        found.push_back({now, cost});
    }
    // node: what can come next. i: how much of the word's been used.
    void go(uint32_t node, size_t i, int cost) {
        if (!node || ++looked > 60000) return;
        const int first = i ? 0 : FIRST;
        for (uint32_t at = node;; at++) {
            const uint32_t e = NET[at];
            const char c = char(e & 255), l = char(small(uint8_t(c)));
            now += c;
            auto step = [&](size_t j, int k) {
                if (k > most) return;
                if (e & 512 && !(e & 1024)) { const int end = k + (j < w.size() ? int(w.size() - j) * PUT_IN : 0); if (end <= most) got(end); }
                go(e >> 11, j, k);
            };
            if (i < w.size()) {
                if (l == w[i]) step(i + 1, cost);
                else {
                    step(i + 1, cost + first + (vowel(l) && vowel(w[i]) ? VOWEL : WRONG));
                    if (i + 1 < w.size() && l == w[i + 1]) {
                        step(i + 2, cost + first + PUT_IN);          // one too many before it
                        // The two the other way round.
                        if (cost + (i ? 0 : 1) + SWAPPED <= most) for (uint32_t b = e >> 11; b; b++) {
                            const uint32_t f = NET[b];
                            if (char(small(uint8_t(f & 255))) == w[i]) { now += char(f & 255); const int k = cost + (i ? 0 : 1) + SWAPPED; if (f & 512 && !(f & 1024) && k + int(w.size() - i - 2) * PUT_IN <= most) got(k + int(w.size() - i - 2) * PUT_IN); go(f >> 11, i + 2, k); now.pop_back(); }
                            if (f & 256) break;
                        }
                    }
                }
            }
            // One that was left out. It's easily done if there should have been two of it.
            step(i, cost + first + (now.size() > 1 && now[now.size() - 2] == c ? DOUBLED : LEFT_OUT));
            // And one put in twice.
            if (i + 1 < w.size() && l == w[i] && w[i + 1] == w[i]) step(i + 2, cost + DOUBLED);
            now.pop_back();
            if (e & 256) return;
        }
    }
};
}

bool right(std::string_view word) {
    if (word.size() > 60) return true;
    const std::string w = plain(word);
    if (w.empty() || w.size() < 2 || w.size() > 40) return true;             // it isn't for this to say
    if (good(w)) return true;
    // Each half of what has a hyphen in it.
    const size_t h = w.find('-');
    if (h == w.npos) return false;
    for (size_t i = 0; i <= w.size();) { const size_t e = std::min(w.find('-', i), w.size()); if (e - i > 1 && !good(w.substr(i, e - i))) return false; i = e + 1; }
    return true;
}

std::vector<std::string> ideas(std::string_view word) {
    std::string w = plain(word), tail;
    if (w.empty() || w.size() > 30) return {};
    if (w.size() > 3 && w[w.size() - 2] == '\'' && (w.back() | 32) == 's') { tail = w.substr(w.size() - 2); w.resize(w.size() - 2); }
    const bool first = capital(uint8_t(w[0])), all = w.size() > 1 && std::none_of(w.begin(), w.end(), [](char c) { return letter(uint8_t(c)) && !capital(uint8_t(c)); });
    for (char& c : w) c = char(small(uint8_t(c)));
    Near n{w, 11 + FIRST, {}, {}};
    n.go(1, 0, 0);
    if (n.found.size() < 3 && w.size() > 3) { n.most = 22; n.looked = 0; n.go(1, 0, 0); }
    // Two words with the space left out.
    for (size_t i = 1; i < w.size(); i++) if ((i > 1 || w[0] == 'a' || w[0] == 'i') && (w.size() - i > 1) && any(w.substr(0, i)) && any(w.substr(i))) { n.now = (w[0] == 'i' && i == 1 ? "I" : w.substr(0, i)) + " " + w.substr(i); n.got(i > 1 && w.size() - i > 2 ? 10 : w[0] == 'a' && w.size() > 3 ? 8 : 14); }
    for (auto& o : own) if (o.size() > 2 && w.size() > 2 && std::abs(int(o.size()) - int(w.size())) < 2 && small(uint8_t(o[0])) == uint8_t(w[0])) { size_t same = 0; while (same < o.size() && same < w.size() && small(uint8_t(o[same])) == uint8_t(w[same])) same++; if (same + 2 >= std::max(o.size(), w.size())) { n.now = o; n.got(9); } }
    std::stable_sort(n.found.begin(), n.found.end(), [&](const Near::Found& a, const Near::Found& b) {
        // A name's less likely, unless that's how it was written.
auto extra = [&](const std::string& s) { return (capital(uint8_t(s[0])) ? first ? 3 : 5 : 0) + (s.size() < 3 ? 2 : 0); };
        const int x = a.cost + extra(a.s), y = b.cost + extra(b.s);
        return x != y ? x < y : a.s.size() < b.s.size();
    });
    std::vector<std::string> r;
    for (auto& f : n.found) {
        std::string s = f.s;
        if (first) s[0] = char(big(uint8_t(s[0])));
        if (all) for (char& c : s) c = char(big(uint8_t(c)));
        s = utf(s + tail);
        if (std::find(r.begin(), r.end(), s) == r.end()) r.push_back(s);
        if (r.size() == 8) break;
    }
    return r;
}

void ignore(const std::string& word) { put(ignored, plain(word)); }
void forget() { ignored = {}; own = {}; }
void load(Fat& card) {
    own.clear();
    std::string s;
    if (!card.read(FOLDER, FILE_, s) || s.size() > 60000) return;
    for (size_t i = 0; i < s.size();) { const size_t e = std::min(s.find('\n', i), s.size()); std::string w = s.substr(i, e - i); while (!w.empty() && (w.back() == '\r' || w.back() == ' ')) w.pop_back(); w = plain(w); if (!w.empty()) own.push_back(w); i = e + 1; }
    std::sort(own.begin(), own.end());
}
bool add(Fat& card, const std::string& word) {
    put(own, plain(word));
    std::string s;
    for (auto& w : own) s += utf(w) + "\r\n";
    card.makeFolder(FOLDER, ui::now().dos);
    return card.write(FOLDER, FILE_, s, ui::now().dos);
}

bool next(std::string_view t, size_t& i, Bit& b) {
    while (i < t.size()) {
        while (i < t.size() && uint8_t(t[i]) <= ' ') i++;
        size_t e = i;
        bool skip = false;
        // All that there is up to the next space, first: a page's address, somebody's, or a sum isn't words.
        for (size_t k = e; k < t.size() && uint8_t(t[k]) > ' '; k++) {
            const char c = t[k];
            if (c == '@' || c == '\\' || (c >= '0' && c <= '9')) skip = true;
            if ((c == '.' || c == ':') && k > i && k + 1 < t.size() && letter(uint8_t(t[k - 1])) && (letter(uint8_t(t[k + 1])) || t[k + 1] == '/')) skip = true;
        }
        if (skip) { while (i < t.size() && uint8_t(t[i]) > ' ') i++; continue; }
        for (;;) {                                   // and then each of the words in it
            auto part = [&](size_t k, size_t& after) { after = k; const uint32_t c = ui::next(t, after); return c < 256 ? letter(uint8_t(c)) : c > 0xFF && c != 0x2019 && !(c >= 0x2010 && c <= 0x206F) && c != 0x20AC; };
            size_t a = 0;
            while (i < t.size() && uint8_t(t[i]) > ' ' && !part(i, a)) i = a;
            if (i >= t.size() || uint8_t(t[i]) <= ' ') break;
            b.from = i;
            while (i < t.size()) {
                if (part(i, a)) { i = a; continue; }
                // An apostrophe or a hyphen's in a word if there's more of it after.
                size_t z = i, y = 0;
                const uint32_t c = ui::next(t, z);
                if ((c == '\'' || c == 0x2019 || c == '-') && z < t.size() && uint8_t(t[z]) > ' ' && part(z, y)) { i = z; continue; }
                break;
            }
            b.to = i;
            return true;
        }
    }
    return false;
}
}
