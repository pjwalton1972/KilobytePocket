// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "linked.h"
#include "fat.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>

namespace {
constexpr const char *KEPT = "POCKET.LNK", *MARK = "connections";
std::string hex(const std::string& s) { std::string o; for (char c : s) { o += "0123456789ABCDEF"[uint8_t(c) >> 4]; o += "0123456789ABCDEF"[c & 15]; } return o; }
std::string unhex(const std::string& s) { std::string o; for (size_t i = 0; i + 1 < s.size(); i += 2) o += char(strtoul(s.substr(i, 2).c_str(), nullptr, 16)); return o; }
std::string plain(std::string s) { for (char& c : s) if (uint8_t(c) < 32) c = ' '; return s; }
std::vector<std::string> parts(const std::string& s, char between) {
    std::vector<std::string> o{""};
    for (char c : s) if (c == between) o.push_back(""); else if (c != '\r') o.back() += c;
    return o;
}
Pass pass(const std::string& id, const std::string& key) { Pass p{unhex(id), unhex(key)}; return p.id.size() == 8 && p.key.size() == 32 ? p : Pass{}; }
}

Fat *Linked::own = nullptr, *Linked::files = nullptr;

void Linked::load() {
    *this = {};
    std::string s;
    if (!own) return;
    own->read("", KEPT, s, 20000);
    const auto l = parts(s, '\n');
    if (parts(l[0], '\t')[0] == MARK) {
        const auto h = parts(l[0], '\t');
        for (size_t i = 0; i < 3 && i + 1 < h.size(); i++) chosen[i] = atoi(h[i + 1].c_str());
        for (size_t i = 1; i < l.size(); i++) {
            const auto p = parts(l[i], '\t');
            if (p.size() < 7 || atoi(p[0].c_str()) <= 0) continue;
            Computer c;
            c.n = atoi(p[0].c_str());
            for (char k : p[1]) { if (k == 'c') c.wifi = false; if (k == 'f') c.fresh = true; if (k == 'l') c.link = true; }
            c.address = p[2]; c.name = p[3]; c.itself = p[4]; c.pass = pass(p[5], p[6]);
            all.push_back(std::move(c));
        }
        return;
    }
    // There used to be only one that Link had joined, and one that Web had to itself.
    if (l.size() >= 5) {
        Computer c;
        c.wifi = l[0] == "wifi"; c.address = l[1]; c.pass = pass(l[2], l[3]); c.itself = l[4]; c.link = true;
        if (c.ready()) chosen[ALL] = add(std::move(c)).n;
    }
    if (files) {
        std::string w, k;
        Computer c;
        files->read("WEB", "WEB.TXT", w, 200000);
        for (auto& x : parts(w, '\n')) if (x.compare(0, 7, "server\t") == 0) c.address = x.substr(7);
        if (!c.address.empty() && files->read("WEB", "KEY.DAT", k, 44) && k.size() == 44 && k.compare(0, 4, "KPW1") == 0) {
            c.pass = {k.substr(4, 8), k.substr(12)};
            c.name = "Web server";
            const int n = add(std::move(c)).n;
            if (!chosen[ALL]) chosen[ALL] = n;
        }
        if (!all.empty() && keep()) files->remove("WEB", "KEY.DAT");
    }
}

bool Linked::keep() const {
    if (!own) return false;
    std::string s = MARK;
    for (int c : chosen) s += "\t" + std::to_string(c);
    s += "\n";
    for (auto& c : all) s += std::to_string(c.n) + "\t" + (c.wifi ? "w" : "c") + (c.fresh ? "f" : "") + (c.link ? "l" : "") + "\t" + plain(c.address) + "\t" + plain(c.name) + "\t" + plain(c.itself) + "\t" + hex(c.pass.id) + "\t" + hex(c.pass.key) + "\n";
    return own->write("", KEPT, s, ui::now().dos);
}

Computer* Linked::find(int n) { for (auto& c : all) if (n && c.n == n) return &c; return nullptr; }
Computer& Linked::add(Computer c) {
    c.n = 1;
    for (auto& x : all) c.n = std::max(c.n, x.n + 1);
    all.push_back(std::move(c));
    return all.back();
}
void Linked::remove(int n) {
    std::erase_if(all, [&](const Computer& c) { return c.n == n; });
    for (int& c : chosen) if (c == n) c = 0;
    if (!chosen[ALL] && !all.empty()) chosen[ALL] = all[0].n;
}
void Linked::met(int n, const Pass& p) {
    Linked l;
    l.load();
    Computer* c = l.find(n);
    if (!c) return;
    c->pass = p; c->fresh = false;
    if (!l.keep()) ui::ask("The pairing couldn't be saved", "The card may be full, locked or out of its slot.", "OK");
}
