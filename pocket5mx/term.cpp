// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Logs in to other computers with SSH, by way of a WiFi modem. The encryption is done here, so the modem and the network
// only see what they can't read. It does telnet too, and talks straight to whatever's on the serial cable. It starts with somewhere to type who and where, and under it the servers used before.
#include "term.h"
#include "call.h"
#include "fat.h"
#include "hardware.h"
#include "monocypher/monocypher-ed25519.h"
#include "monocypher/monocypher.h"
#include "random.h"
#include "screen.h"
#include "secrets.h"
#include "ssh.h"
#include "telnet.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {
using namespace ui;
constexpr const char *FOLDER = "SSH", *LIST = "SSH.TXT", *KEY = "KEY.DAT";
constexpr int TOP = 24, FOOT = 220, ROW = 21, FIRST = TOP + 38, ROWS = (FOOT - FIRST) / ROW, CHIP = 62;
constexpr uint32_t SECOND = hw::TIMER, STAYS = 600;             // on for ten minutes with no one touching it
constexpr uint32_t BLOCKS = 1024, PASSES = 3;                    // how hard the key's password is to try: a few seconds each, here

enum How { SSH, TELNET, CABLE, HOWS };
const char* const HOW[HOWS] = {"SSH", "Telnet", "Serial"};
struct Server { std::string who, host; bool key = false; How how = SSH; };     // host has its port, or is a speed. key: ours is there
struct Known { std::string host, key; };

void wipe(std::string& s) { crypto_wipe(s.data(), s.size()); s.clear(); }
std::string plain(std::string_view s) { std::string o; for (char c : s) if (uint8_t(c) >= 32 && c != 127) o += c; else if (c == '\t') o += ' '; return o; }

std::string trimmed(std::string s) { while (!s.empty() && s.back() == ' ') s.pop_back(); while (!s.empty() && s[0] == ' ') s.erase(0, 1); return s; }
std::string hex(std::string_view s) { std::string o; for (char c : s) { o += "0123456789abcdef"[uint8_t(c) >> 4]; o += "0123456789abcdef"[c & 15]; } return o; }
std::string unhex(std::string_view s) {
    std::string o;
    auto n = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) o += char(n(s[i]) << 4 | (n(s[i + 1]) & 15));
    return o;
}

// The speeds that the port can do, or 0.
uint32_t speedOf(const std::string& s) {
    static const uint32_t CAN[] = {300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
    for (uint32_t n : CAN) if (s == std::to_string(n)) return n;
    return 0;
}

struct Book {
    std::vector<Server> servers;
    std::vector<Known> known;
    int size = 1;

    void load(Fat& card) {
        std::string s;
        card.read(FOLDER, LIST, s, 100000);
        for (size_t i = 0; i < s.size();) {
            const size_t e = std::min(s.find('\n', i), s.size());
            std::string l = s.substr(i, e - i);
            i = e + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            std::vector<std::string> w{""};
            for (char c : l) if (c == '\t') w.push_back(""); else w.back() += c;
            if (w[0] == "server" && w.size() > 2) servers.push_back({w[1], w[2], w.size() > 3 && w[3] == "key", SSH});
            else if (w[0] == "telnet" && w.size() > 1) servers.push_back({"", w[1], false, TELNET});
            else if (w[0] == "serial" && w.size() > 1 && speedOf(w[1])) servers.push_back({"", w[1], false, CABLE});
            else if (w[0] == "known" && w.size() > 2) known.push_back({w[1], unhex(w[2])});
            else if (w[0] == "letters" && w.size() > 1) size = std::clamp(atoi(w[1].c_str()), 0, Screen::SIZES - 1);
        }
    }
    bool save(Fat& card) const {
        std::string s = "letters\t" + std::to_string(size) + "\r\n";
        for (auto& v : servers) s += v.how == SSH ? "server\t" + v.who + "\t" + v.host + (v.key ? "\tkey" : "") + "\r\n" : (v.how == TELNET ? "telnet\t" : "serial\t") + v.host + "\r\n";
        for (auto& k : known) s += "known\t" + k.host + "\t" + hex(k.key) + "\r\n";
        const Now t = now();
        card.makeFolder(FOLDER, t.dos);
        return card.write(FOLDER, LIST, s, t.dos);
    }
};

// A page with a question, and two answers at the bottom of it.
bool question(const char* title, const std::vector<std::string>& lines, const char* yes, const char* no, bool grave) {
    bool on = false;                                 // whether it's yes that's chosen
    auto draw = [&] {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, title, BOLD);
        invert(0, 0, W, TOP - 1);
        if (grave) for (int i = 0; i < 34; i++) { fill(30 - i / 2, 36 + i, i + 1, 1, 3); if ((i > 11 && i < 24) || (i > 26 && i < 30)) fill(29, 36 + i, 3, 1, 0); }
        int y = 32;
        for (auto& l : lines) { ui::text(grave ? 62 : 24, y, l, &l == &lines[0] ? BOLD : TEXT); y += 24; }
        for (int i = 0; i < 2; i++) {
            const char* s = i ? yes : no;
            const int x = i ? 40 : W - 280;
            frame(x, 184, 240, 28, 3);
            ui::text(x + (240 - width(s)) / 2, 187, s);
            if (on == bool(i)) invert(x + 2, 186, 236, 24);
        }
        const char* f = "Left and right choose    Enter does it    Esc stops";
        fill(0, FOOT, W, 1, 2);
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
    };
    draw();
    for (;;) {
        const Event e = wait();
        if (e.kind == Event::PEN && e.y >= 180 && e.y < 216) { if (e.x >= 40 && e.x < 280) return true; if (e.x >= W - 280 && e.x < W - 40) return false; }
        if (e.kind != Event::KEY) continue;
        if (e.key == ESC || isGo(e.key)) return false;
        if (e.key == ENTER) return on;
        if (e.key == LEFT || e.key == RIGHT || e.key == TAB) { on = !on; draw(); }
    }
}

// Something to type, with a line or two about it. False for Esc.
bool enter(const char* title, const std::string& what, const std::vector<std::string>& about, bool secret, std::string& out, const char* does = "Enter goes on    Esc stops") {
    Field f;
    f.secret = secret; f.most = 200;
    fill(0, 0, W, H, 0);
    ui::text(10, 0, fitted(title, W - 20, BOLD), BOLD);
    invert(0, 0, W, TOP - 1);
    ui::text(24, 40, fitted(what, W - 48, BOLD), BOLD);
    int y = 106;
    for (auto& l : about) { ui::text(24, y, l, SMALL, 2); y += 18; }
    fill(0, FOOT, W, 1, 2);
    ui::text(W - 14 - width(does, SMALL), FOOT + 1, does, SMALL, 2);
    f.draw(24, 68, 400, true);
    f.text.reserve(1000);                            // so that it isn't left about in memory as it grows
    for (;;) {
        Event e = wait();
        if (e.kind != Event::KEY) continue;
        if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
        if (e.key == ESC || isGo(e.key)) { wipe(f.text); return false; }
        if (e.key == ENTER) { out = f.text; wipe(f.text); return true; }
        if (e.key && f.key(e)) f.draw(24, 68, 400, true);
    }
}

// ------------------------------------------------------------ our own key: KEY.DAT is "KPK1" and the key, or "KPK2", salt, nonce, check and the key locked

void lockWith(const std::string& password, const uint8_t salt[16], uint8_t key[32]) {
    void* work = malloc(BLOCKS * 1024);
    crypto_argon2_config c{CRYPTO_ARGON2_ID, BLOCKS, PASSES, 1};
    crypto_argon2_inputs i{reinterpret_cast<const uint8_t*>(password.data()), salt, uint32_t(password.size()), 16};
    if (work) crypto_argon2(key, 32, work, c, i, crypto_argon2_no_extras); else rnd::bytes(key, 32);
    free(work);
}
std::string sealKey(const uint8_t seed[32], const std::string& password) {
    if (password.empty()) return "KPK1" + std::string(reinterpret_cast<const char*>(seed), 32);
    uint8_t s[16 + 24 + 16 + 32], key[32];
    rnd::bytes(s, 40);
    lockWith(password, s, key);
    crypto_aead_lock(s + 56, s + 40, key, s + 16, nullptr, 0, seed, 32);
    crypto_wipe(key, 32);
    return "KPK2" + std::string(reinterpret_cast<const char*>(s), sizeof s);
}
bool openKey(const std::string& file, const std::string& password, uint8_t secret[64]) {
    uint8_t seed[32], key[32], open[32];
    const uint8_t* s = reinterpret_cast<const uint8_t*>(file.data()) + 4;
    if (file.size() == 36) memcpy(seed, s, 32);
    else {
        lockWith(password, s, key);
        const bool good = crypto_aead_unlock(seed, s + 40, key, s + 16, nullptr, 0, s + 56, 32) == 0;
        crypto_wipe(key, 32);
        if (!good) return false;
    }
    crypto_ed25519_key_pair(secret, open, seed);
    return true;
}
bool keyIsFine(const std::string& f) { return (f.size() == 36 && f.compare(0, 4, "KPK1") == 0) || (f.size() == 92 && f.compare(0, 4, "KPK2") == 0); }

Call call;
Call::Step step = Call::NOTHING;
uint32_t told = 0;
bool wasLive = false, direct = false;                // direct: it's the cable itself, with no call
uint32_t lastWords = 0;                              // when the modem seemed to say that the call's over
// Whether something has happened. It's only said once: a menu that's open lets it wait, and the next tick finds it.
bool heard() {
    if (call.on() && !call.through()) { const Call::Step s = call.poll(); if (s != Call::NOTHING) step = s; return s != Call::NOTHING; }
    if (!call.through() && !direct) return false;
    const bool live = hw::serialLive(), change = live != wasLive;
    wasLive = live;
    const uint32_t n = hw::serialWaiting();
    const bool more = n > told;
    told = n;
    return more || change || (lastWords && hw::ticks() - lastWords > SECOND / 2);
}

class Terminal {
public:
    explicit Terminal(Fat& f) : card(f) { book.load(card); }
    ~Terminal() { watch = nullptr; hangUp(); crypto_wipe(secret, 64); }

    int run() {
        watch = heard;
        address.most = 120;
        if (!book.servers.empty()) chosen = 0;
        draw();
        while (!go) {
            Event e = wait();
            if (online) { terminalEvent(e); continue; }
            switch (e.kind) {
                case Event::TICK: case Event::DATA: header(); if (busy) coming(); break;
                case Event::PEN: note.clear(); if (!busy) tap(e); break;
                case Event::KEY:
                    if (!note.empty()) { note.clear(); foot(); }
                    if (busy) { if (e.key == ESC) { hangUp(); say("Stopped"); } else if (isGo(e.key) && e.key != GO_TERM) go = e.key; break; }
                    if (e.key == DO_MENU || (e.key == DO_CLIP && chosen >= 0)) { static const Item I[] = {{"Somewhere new", 'l', true}, {"Set up a WiFi modem\u2026", 'w', true}, {"Delete this one", 'd', true}, {"Home", GO_HOME}}; e = menu(I, 4); }
                    else if (e.key == DO_CLIP) e = clipMenu();
                    if (e.key == GO_TERM) break;
                    if (isGo(e.key)) go = e.key; else if (e.key) startKey(e);
                    break;
                default: break;
            }
        }
        return go;
    }

private:
    Fat& card;
    Book book;
    int go = 0;
    std::string head, note, status;
    Field address;
    int chosen = -1, first = 0;                      // -1: the address
    Server to;
    How how = SSH;                                   // what's being typed is for
    bool busy = false, joining = false;              // there's a call, or it's being made; the modem's being set up
    std::unique_ptr<Ssh> ssh;                        // while there's one of those
    Telnet telnet;
    bool echo = false;                               // what's typed to the cable is shown
    bool online = false;                             // and logged in
    bool dead = false;                               // the other end's gone
    Screen screen;
    uint8_t secret[64]; bool haveKey = false;
    uint32_t touched = 0, lastDraw = 0, lastHeard = 0;
    bool stale = false, putting = false;
    int penY = 0;

    void keep() { if (!book.save(card)) ask("That couldn't be saved", "The card may be full, locked or out of its slot.", "OK"); }

    // ------------------------------------------------ the start

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        if (head == c) return;
        head = c;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, "Terminal", BOLD);
        ui::text(W - 14 - width(c), 0, c);
        invert(0, 0, W, TOP - 1);
    }
    void foot() {
        fill(0, FOOT, W, H - FOOT, 0);
        fill(0, FOOT, W, 1, 2);
        if (!note.empty()) { const std::string s = fitted(note, W - 24, SMALL); ui::text(10, FOOT + 1, s, SMALL); ui::text(11, FOOT + 1, s, SMALL); return; }
        if (busy) { ui::text(10, FOOT + 1, fitted(status, 460, SMALL), SMALL); ui::text(W - 14 - width("Esc stops", SMALL), FOOT + 1, "Esc stops", SMALL, 2); return; }
        const char* f = chosen >= 0 ? "Enter connects    Ctrl+D deletes    Up to type a new one    Esc home" :
            how == SSH ? "Who and where, such as pete@192.168.1.50, then Enter    Tab: telnet or serial" :
            how == TELNET ? "Where, such as bbs.example.com, then Enter    Telnet isn't encrypted    Tab: serial" : "Its speed, such as 9600, then Enter. Empty is 115200, for a WiFi modem    Tab: SSH";
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
    }
    void say(const std::string& s) { note = s; foot(); }
    void draw() { head.clear(); fill(0, 0, W, H, 0); header(); list(); foot(); }
    static std::string shown(const Server& s) {
        if (s.how == CABLE) return "The serial cable, at " + s.host;
        if (s.how == TELNET) return s.host.size() > 3 && s.host.compare(s.host.size() - 3, 3, ":23") == 0 ? s.host.substr(0, s.host.size() - 3) : s.host;
        return s.who + "@" + (s.host.size() > 3 && s.host.compare(s.host.size() - 3, 3, ":22") == 0 ? s.host.substr(0, s.host.size() - 3) : s.host);
    }

    void list() {
        address.draw(10, TOP + 5, W - 30 - HOWS * CHIP, chosen < 0, how == SSH ? "who@where" : how == TELNET ? "where" : "115200");
        for (int i = 0; i < HOWS; i++) {
            const int x = W - 10 - (HOWS - i) * CHIP;
            fill(x, TOP + 5, CHIP, 26, 0);
            frame(x, TOP + 5, CHIP + (i < HOWS - 1), 26, 2);
            ui::text(x + (CHIP - width(HOW[i], SMALL)) / 2, TOP + 9, HOW[i], SMALL);
            if (i == how) invert(x + 2, TOP + 7, CHIP - 3, 22);
        }
        const int n = int(book.servers.size());
        if (chosen >= 0) { if (chosen < first) first = chosen; if (chosen >= first + ROWS) first = chosen - ROWS + 1; }
        for (int i = 0; i < ROWS; i++) {
            const int y = FIRST + i * ROW, k = first + i;
            fill(0, y, W, ROW, 0);
            if (k >= n) continue;
            const Server& s = book.servers[size_t(k)];
            frame(13, y + 3, 15, 12, 3); fill(16, y + 6, 4, 1, 3); fill(18, y + 11, 6, 1, 3); fill(15, y + 16, 11, 1, 3);
            ui::text(36, y - 1, fitted(shown(s), 400));
            const std::string about = std::string(s.key ? "No password needed    " : "") + HOW[s.how];
            ui::text(W - 24 - width(about, SMALL), y + 1, about, SMALL, 2);
            if (k == chosen) invert(6, y, W - 12, ROW);
        }
        if (n) return;
        ui::text(36, FIRST + 6, "What you've connected to will be here.", TEXT, 2);
        ui::text(36, FIRST + 42, "Once you're in: the Menu button has the letters' size, pasting and hanging up.", SMALL, 2);
        ui::text(36, FIRST + 60, "Shift with up and down looks back. Ctrl with 1 to 0 is F1 to F10.", SMALL, 2);
        ui::text(36, FIRST + 78, "A new WiFi modem? The Menu button has setting it up.", SMALL, 2);
        ui::text(36, FIRST + 96, "On a cable to a computer or a phone, Kilobyte Pocket Link does without one.", SMALL, 2);
    }

    void startKey(const Event& e) {
        const int n = int(book.servers.size());
        if (e.key == ESC) { if (!address.text.empty()) { address.set(""); chosen = -1; list(); foot(); } else go = GO_HOME; return; }
        if (e.ctrl && (e.key | 32) == 'd' && chosen >= 0) {
            const Server s = book.servers[size_t(chosen)];
            if (ask(s.how == SSH ? "Delete this server?" : "Delete this one?", fitted(shown(s), 420), "Delete", "Keep it") == 0) { book.servers.erase(book.servers.begin() + chosen); chosen = std::min(chosen, int(book.servers.size()) - 1); keep(); }
            draw();
            return;
        }
        if (e.ctrl && (e.key | 32) == 'l') { chosen = -1; list(); foot(); return; }
        if (e.ctrl && (e.key | 32) == 'w') { setUp(); return; }
        if (e.key == TAB && chosen < 0) { how = How((how + (e.shift ? HOWS - 1 : 1)) % HOWS); list(); foot(); return; }
        switch (e.key) {
            case UP: if (chosen >= 0) { chosen--; list(); foot(); } return;
            case DOWN: case TAB: if (chosen < n - 1) { chosen++; list(); foot(); } return;
            case PAGEDOWN: if (n) { chosen = std::min(n - 1, chosen + ROWS); list(); foot(); } return;
            case PAGEUP: chosen = std::max(-1, chosen - ROWS); list(); foot(); return;
            case ENTER: if (chosen >= 0) connect(book.servers[size_t(chosen)]); else typed(); return;
        }
        if (chosen >= 0 && e.key > ' ' && e.key < UP && !e.ctrl) { chosen = -1; address.set(""); }
        if (chosen < 0 && address.key(e)) { list(); foot(); }
    }
    void tap(const Event& e) {
        if (e.y >= TOP && e.y < FIRST) { chosen = -1; if (const int k = (e.x - (W - 10 - HOWS * CHIP)) / CHIP; e.x >= W - 10 - HOWS * CHIP && k < HOWS) how = How(k); list(); foot(); return; }
        const int k = first + (e.y - FIRST) / ROW;
        if (e.y >= FIRST && e.y < FIRST + ROWS * ROW && k < int(book.servers.size())) { chosen = k; list(); connect(book.servers[size_t(k)]); }
        else foot();
    }
    void typed() {
        std::string s = trimmed(address.text);
        for (int i = 0; i < HOWS; i++) {             // as it's typed on other computers
            std::string w = HOW[i];
            for (char& c : w) c = char(c | 32);
            if (s.compare(0, w.size() + 1, w + " ") == 0) { how = How(i); s.erase(0, w.size() + 1); }
            else if (s.compare(0, w.size() + 3, w + "://") == 0) { how = How(i); s.erase(0, w.size() + 3); }
        }
        if (how == TELNET) { s = trimmed(s); for (char& c : s) if (c == ' ') c = ':'; }          // telnet where 2323
        std::erase_if(s, [](char c) { return uint8_t(c) <= 32; });
        if (how == CABLE) {
            if (s.empty()) s = "115200";
            if (!speedOf(s)) { say("It can be 300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600 or 115200"); return; }
            connect({"", s, false, CABLE});
            return;
        }
        if (s.empty()) return;
        const size_t at = s.rfind('@');
        if (how == SSH && (at == std::string::npos || !at || at + 1 == s.size())) { say("Put who to log in as first, such as pete@" + (at == std::string::npos ? s : "192.168.1.50")); return; }
        std::string host = how == SSH ? s.substr(at + 1) : s;
        // Nothing goes to the modem that isn't an address.
        for (char c : host) if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:_", c)) { say("That isn't an address"); return; }
        if (host.find(':') == std::string::npos) host += how == SSH ? ":22" : ":23";
        for (char& c : host) if (c >= 'A' && c <= 'Z') c = char(c + 32);
        Server v{how == SSH ? s.substr(0, at) : "", host, false, how};
        for (auto& x : book.servers) if (x.who == v.who && x.host == v.host && x.how == v.how) v = x;
        connect(v);
    }

    // ------------------------------------------------ getting there

    // Tells a new modem about the WiFi. The password goes to it and nowhere else.
    void setUp() {
        std::string n, p;
        if (!enter("Set up a WiFi modem", "The name of your WiFi network", {"Capitals matter. Most of these modems only know about 2.4 GHz networks.", "", "This is for the WiRSa, The Old Net's and others that are like them, and those with Zimodem.", "If yours has a menu of its own, choose the modem in that first: Serial can do that."}, false, n) || n.empty()) { draw(); return; }
        if (!enter("Set up a WiFi modem", "The password for " + n, {"It's told to the modem, which keeps it. The Psion doesn't."}, true, p)) { draw(); return; }
        step = Call::NOTHING; told = 0; wasLive = true;
        busy = joining = true;
        status = "Finding the modem";
        call.join(n, p);
        wipe(p);
        draw();
    }

    void connect(const Server s) {
        if (s.how != SSH) {
            to = s;
            screen.reset(); screen.size(book.size);
            dead = putting = echo = false; step = Call::NOTHING; told = 0; wasLive = true; lastWords = 0;
            busy = true;
            if (s.how == CABLE) { hw::serialOn(speedOf(s.host)); direct = true; begun(); return; }
            status = "Finding the modem";
            call.to(to.host, to.host);
            draw();
            return;
        }
        if (!secrets(card)) { draw(); return; }
        std::string file;
        if (s.key && !haveKey && card.read(FOLDER, KEY, file, 200) && keyIsFine(file)) {
            std::string p;
            for (const char* what = "The password for this Psion's own key"; ; what = "That wasn't it. Try again") {
                if (file.size() > 36 && !enter(shown(s).c_str(), what, {"Leave it empty to use your password for the server instead."}, true, p)) { draw(); return; }
                if (file.size() > 36 && p.empty()) break;
                if (file.size() > 36) { fill(0, FOOT + 1, W, H - FOOT - 1, 0); ui::text(10, FOOT + 1, "Unlocking it takes a few seconds", SMALL); }
                haveKey = openKey(file, p, secret);
                wipe(p);
                if (haveKey) break;
            }
            wipe(file);
        }
        to = s;
        ssh = std::make_unique<Ssh>();
        busy = true;
        screen.reset(); screen.size(book.size);
        dead = putting = false; step = Call::NOTHING; told = 0; wasLive = true;
        status = "Finding the modem";
        call.to(to.host, to.host);
        draw();
    }

    void hangUp() {
        if (ssh && call.through() && !dead) { ssh->bye(); send(); }
        ssh.reset();
        call.hangUp();
        if (direct) hw::serialOff();
        online = busy = direct = joining = false; lastWords = 0;
    }
    void send() {
        std::string& s = ssh ? ssh->out : telnet.out;
        if (!s.empty()) { hw::serialWrite(reinterpret_cast<const uint8_t*>(s.data()), uint32_t(s.size())); s.clear(); }
    }

    void coming() {                                  // while it's calling, and then logging in
        active();
        if (step != Call::NOTHING) {
            const Call::Step s = step;
            step = Call::NOTHING;
            if (s == Call::FAILED || s == Call::DONE) {
                const std::string why = call.text;
                const bool was = joining;
                hangUp();
                draw();
                if (was) { ask(s == Call::DONE ? "That's done" : "That didn't work", fitted(why, 460), "OK"); draw(); } else say(why);
                return;
            }
            if (s == Call::THROUGH && to.how == TELNET) {
                telnet.begin(screen.columns(), screen.rows(), to.host.size() > 3 && to.host.compare(to.host.size() - 3, 3, ":23") == 0);
                told = 0; wasLive = true;
                begun();
                send();
                return;
            }
            if (s == Call::THROUGH) {
                status = "Agreeing on how to keep it private";
                if (to.key && haveKey) ssh->useKey(secret);
                ssh->begin(to.who, screen.columns(), screen.rows());
                told = 0; wasLive = true; lastHeard = hw::ticks();
                send();
            } else status = call.text;
            foot();
        }
        if (call.through()) pump();
        if (ssh && !online && call.through() && hw::ticks() - lastHeard > SECOND * 40) { hangUp(); draw(); say("It isn't answering. Is that an SSH server?"); }
    }

    // What's come, through the encryption and on to where it's for.
    void pump() {
        if (to.how != SSH) { plainly(); return; }
        uint8_t b[1024];
        size_t n = 0;
        for (int c; n < sizeof b && (c = hw::serialRead()) >= 0;) { b[n++] = uint8_t(c); if (call.gone(uint8_t(c))) dead = true; }
        told = 0;
        if (n) { lastHeard = hw::ticks(); rnd::stir(uint32_t(n), hw::ticks(), false); ssh->feed(b, n); }
        send();
        for (Ssh::Event e; ssh && ssh->take(e);) happened(e);
        if (!ssh) return;
        if (!hw::serialLive()) { ended("The Psion was switched off, and that ends it"); return; }
        if (dead && !hw::serialWaiting()) { ended(online ? "The connection was lost" : "The server hung up"); return; }
    }

    // Telnet, or the cable.
    void plainly() {
        uint8_t b[1024];
        size_t n = 0;
        for (int c; n < sizeof b && (c = hw::serialRead()) >= 0;) {
            b[n++] = uint8_t(c);
            // The modem says that the call's over among the text, where anyone could. If it's so, there's nothing after it.
            if (!direct) { if (call.gone(uint8_t(c))) lastWords = hw::ticks() | 1; else if (c != '\r' && c != '\n') lastWords = 0; }
        }
        told = 0;
        if (n) {
            const std::string_view s(reinterpret_cast<const char*>(b), n);
            screen.write(direct ? std::string(s) : telnet.feed(s));
            if (!screen.reply.empty()) { if (direct) hw::serialWrite(reinterpret_cast<const uint8_t*>(screen.reply.data()), uint32_t(screen.reply.size())); else (void)telnet.type(screen.reply); screen.reply.clear(); }
            if (!direct) send();
            stale = true;
        }
        if (!hw::serialLive()) { ended("The Psion was switched off, and that ends it"); return; }
        if (lastWords && hw::ticks() - lastWords > SECOND / 2) { lastWords = 0; dead = true; ended("The other end hung up"); }
    }

    void happened(Ssh::Event& e) {
        switch (e.kind) {
            case Ssh::Event::HOST: host(e.text); break;
            case Ssh::Event::ASK: {
                std::string s;
                const std::string what = plain(e.text);
                if (!enter(shown(to).c_str(), what.empty() ? "Password" : what, {"It's encrypted here before it goes, and it isn't kept."}, e.secret, s)) { hangUp(); draw(); say("Stopped"); return; }
                status = "Logging in";
                draw();
                ssh->answer(s);
                wipe(s);
                lastHeard = hw::ticks();
                send();
                break;
            }
            case Ssh::Event::NOTE: if (!e.text.empty()) note_ += e.text; break;
            case Ssh::Event::IN: {
                keepSecrets(card);
                begun();
                break;
            }
            case Ssh::Event::DATA: screen.write(e.text); if (!screen.reply.empty()) { ssh->type(screen.reply); screen.reply.clear(); send(); } stale = true; break;
            case Ssh::Event::EXTRA: put(e.text); break;
            case Ssh::Event::CLOSED:
                // If the line goes, what the modem says about it isn't something that a server would.
                if (!e.text.empty()) for (const uint32_t t = hw::ticks(); !dead && hw::ticks() - t < SECOND / 2; hw::rest()) for (int c; (c = hw::serialRead()) >= 0;) if (call.gone(uint8_t(c))) dead = true;
                ended(dead && e.text == "What came was damaged" ? online ? "The connection was lost" : "The server hung up" : e.text);
                break;
        }
    }
    void begun() {
        std::erase_if(book.servers, [&](const Server& s) { return s.who == to.who && s.host == to.host && s.how == to.how; });
        book.servers.insert(book.servers.begin(), to);
        book.save(card);
        online = true; chosen = 0; address.set("");
        touched = hw::clock();
        screen.redraw(); stale = true;
        if (to.how != SSH) show();
    }
    std::string note_;                               // what the server said before logging in, which isn't shown

    std::string over() const { return to.how == SSH ? "Logged out of " + shown(to) : to.how == TELNET ? "Hung up on " + shown(to) : "The port's off"; }
    void ended(const std::string& why) {
        const bool was = online;
        if (was && !why.empty()) { screen.draw(false); ask("That's the end of it", fitted(plain(why), 460), "OK"); }
        hangUp();
        draw();
        say(why.empty() ? over() : plain(why));
    }

    void host(const std::string& key) {
        const std::string print = Ssh::fingerprint(key);
        auto k = std::find_if(book.known.begin(), book.known.end(), [&](const Known& x) { return x.host == to.host; });
        if (k == book.known.end()) {
            if (!question("A server that's new here", {to.host + " says that it's this one:", print, "", "To be sure that it's yours, compare that with what this says, on the server:", "ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub"}, "Yes, it's mine", "Stop", false)) { hangUp(); draw(); say("Stopped"); return; }
            book.known.push_back({to.host, key});
            keep();
        } else if (k->key != key) {
            if (!question("This may not be your server", {to.host + " isn't the server that it was.", "If it's been installed afresh, that's why. If it hasn't, something may be", "pretending to be it, to find out your password. It's now:", print}, "It's been installed afresh", "Stop", true)) { hangUp(); draw(); say("Stopped. Nothing was sent"); return; }
            k->key = key;
            for (auto& s : book.servers) if (s.host == to.host) s.key = false;
            to.key = false;
            keep();
        }
        status = "Logging in";
        draw();
        lastHeard = hw::ticks();
        ssh->accept();
        send();
    }

    // ------------------------------------------------ logged in

    void show() { if (!stale || !online) return; screen.draw(true); stale = false; lastDraw = hw::ticks(); }

    void terminalEvent(Event e) {
        if (e.kind == Event::TICK || e.kind == Event::DATA) {
            if (hw::clock() - touched < STAYS) active();
            // Drawn when there's a pause, and otherwise a few times a second.
            do { pump(); if (stale && hw::ticks() - lastDraw > SECOND / 5) show(); } while (online && hw::serialWaiting() && !waitingFor());
            show();
            return;
        }
        touched = hw::clock();
        if (e.kind == Event::PEN) { penY = e.y; return; }
        if (e.kind == Event::MOVE) { const int each = H / screen.rows(), by = (e.y - penY) / each; if (by) { penY += by * each; if (screen.look(by)) { stale = true; show(); } } return; }
        if (e.kind != Event::KEY || !e.key) return;
        enum { PASTE = 0x120000, COPY, BIGGER, SMALLER, KEYS, END_IT, ECHO };
        if (e.key == DO_MENU) {
            std::vector<Item> I{{"Paste", PASTE}, {"Copy what's on the screen", COPY}, {"Bigger letters", BIGGER}, {"Smaller letters", SMALLER}};
            if (to.how == SSH) I.push_back({to.key ? "Make a new key" : "Log in without a password", KEYS});
            if (direct) I.push_back({echo ? "Don't show what I type" : "Show what I type", ECHO});
            I.push_back({direct ? "Turn the port off" : "Hang up", END_IT}); I.push_back({"Home", GO_HOME});
            e = menu(I.data(), int(I.size()));
        } else if (e.key == DO_CLIP) { static const Item I[] = {{"Paste", PASTE}, {"Copy what's on the screen", COPY}}; e = menu(I, 2); }
        if (isGo(e.key)) {
            if (e.key == GO_TERM) return;
            if (direct || ask("Hang up?", fitted("That ends the connection to " + shown(to), 420), "Hang up", "Stay") == 0) { hangUp(); go = e.key; return; }
            screen.redraw(); stale = true; show();
            return;
        }
        switch (e.key) {
            case NONE: return;
            case PASTE: {
                std::string s;
                for (size_t i = 0; i < clip.size(); i++) { const char c = clip[i]; if (c == '\r' && i + 1 < clip.size() && clip[i + 1] == '\n') continue; if (c == '\n') s += '\r'; else if (uint8_t(c) >= 32 || c == '\t' || c == '\r') s += c; }
                if (!s.empty()) type(screen.pasteIsMarked ? "\x1b[200~" + s + "\x1b[201~" : s);
                return;
            }
            case COPY: { std::string s = screen.text(); while (s.size() > 1 && s[s.size() - 2] == '\n') s.pop_back(); clip = s; return; }
            case BIGGER: case DO_BIGGER: size(1); return;
            case SMALLER: case DO_SMALLER: size(-1); return;
            case KEYS: ownKey(); return;
            case END_IT: hangUp(); draw(); say(over()); return;
            case ECHO: echo = !echo; return;
        }
        if (e.key >= GO_HOME && e.key < DO_END) return;
        if (e.shift && (e.key == UP || e.key == DOWN)) { if (screen.look(e.key == UP ? 1 : -1)) { stale = true; show(); } return; }
        if (e.shift && (e.key == PAGEUP || e.key == PAGEDOWN)) { if (screen.look(e.key == PAGEUP ? screen.rows() - 1 : 1 - screen.rows())) { stale = true; show(); } return; }
        type(meaning(e));
    }
    static bool waitingFor() { uint8_t k[8]; hw::keys(k); for (uint8_t c : k) if (c) return true; return hw::penDown(); }     // someone's pressing something

    std::string meaning(const Event& e) const {
        const std::string a = screen.arrowsAreApp && !e.ctrl ? "\x1bO" : e.ctrl ? "\x1b[1;5" : "\x1b[";
        switch (e.key) {
            case ENTER: return "\r";
            case BACK: return e.ctrl ? "\b" : "\x7f";
            case TAB: return e.shift ? "\x1b[Z" : "\t";
            case ESC: return "\x1b";
            case UP: return a + "A";
            case DOWN: return a + "B";
            case RIGHT: return a + "C";
            case LEFT: return a + "D";
            case ui::HOME: return a + "H";
            case END: return a + "F";
            case PAGEUP: return "\x1b[5~";
            case PAGEDOWN: return "\x1b[6~";
            case FORWARD: return "\x1b[3~";
        }
        if (e.ctrl && e.key < 128) {
            static const char* const F[10] = {"\x1b[21~", "\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS", "\x1b[15~", "\x1b[17~", "\x1b[18~", "\x1b[19~", "\x1b[20~"};
            if (e.key >= '0' && e.key <= '9') return F[e.key - '0'];
            if (e.key == ' ') return std::string(1, '\0');
            if (e.key == '/') return "\x1f";
            if (e.key == '?') return "\x7f";
            if (e.key >= '@') return std::string(1, char(e.key & 31));
        }
        return utf8(uint32_t(e.key));
    }
    void type(const std::string& s) {
        if (screen.looking()) { screen.now(); screen.redraw(); stale = true; show(); }
        if (ssh) { ssh->type(s); send(); return; }
        if (!direct) { const std::string mine = telnet.type(s); send(); if (!mine.empty()) { screen.write(mine); stale = true; show(); } return; }
        hw::serialWrite(reinterpret_cast<const uint8_t*>(s.data()), uint32_t(s.size()));
        if (echo) { for (char c : s) { if (c == 27) break; screen.write(c == '\r' ? "\r\n" : c == 127 ? "\b \b" : std::string(1, c)); } stale = true; show(); }
    }
    void size(int by) {
        const int n = std::clamp(screen.which() + by, 0, Screen::SIZES - 1);
        if (n == screen.which()) return;
        screen.size(n);
        book.size = n; book.save(card);
        if (ssh) ssh->resize(screen.columns(), screen.rows()); else if (!direct) telnet.resize(screen.columns(), screen.rows());
        if (!direct) send();
        stale = true; show();
    }

    // Makes this Psion a key, if it hasn't one, and tells the server that it's to be let in.
    void ownKey() {
        std::string file, p;
        const bool there = !to.key && card.read(FOLDER, KEY, file, 200) && keyIsFine(file);
        auto back = [&] { screen.redraw(); stale = true; show(); };
        if (there && !haveKey) {
            if (file.size() > 36 && !enter("Log in without a password", "The password for this Psion's own key", {"It has one from before."}, true, p)) { back(); return; }
            if (!openKey(file, p, secret)) { wipe(p); ask("That wasn't its password", "Nothing's been changed.", "OK"); back(); return; }
            haveKey = true; wipe(p);
        } else if (!there) {
            if (to.key && ask("Make a new key?", "Servers that have the old one will ask for a password again.", "Make it", "Leave it") != 0) { back(); return; }
            std::string q;
            for (;;) {
                if (!enter("Log in without a password", "A password for the key itself, if you like", {"This Psion gets a key of its own, which is kept on its card. Anyone who has the card could", "use it, unless it has a password too. That can be short: it never leaves the Psion.", "", "Empty is no password at all."}, true, p)) { back(); return; }
                if (p.empty()) break;
                if (!enter("Log in without a password", "The same again", {"To be sure of it."}, true, q)) { wipe(p); back(); return; }
                const bool same = p == q;
                wipe(q);
                if (same) break;
                wipe(p);
                ask("Those weren't the same", "Try them again.", "OK");
            }
            fill(0, FOOT + 1, W, H - FOOT - 1, 0);
            ui::text(10, FOOT + 1, "Making it", SMALL);
            uint8_t seed[32];
            rnd::bytes(seed, 32);
            const std::string f = sealKey(seed, p);
            wipe(p);
            const bool good = card.write(FOLDER, KEY, f, now().dos);
            if (good) { uint8_t open[32]; crypto_ed25519_key_pair(secret, open, seed); haveKey = true; }
            crypto_wipe(seed, 32);
            if (!good) { ask("That couldn't be saved", "The card may be full, locked or out of its slot.", "OK"); back(); return; }
            for (auto& s : book.servers) s.key = false;
            to.key = false;
            book.save(card);
        }
        wipe(file);
        const std::string line = Ssh::publicKey(secret);
        ssh->run("sh -c 'umask 077; mkdir -p ~/.ssh && cd ~/.ssh && { [ ! -s authorized_keys ] || [ -z \"$(tail -c 1 authorized_keys)\" ] || echo >> authorized_keys; grep -qF \"" + line + "\" authorized_keys 2>/dev/null || echo \"" + line + "\" >> authorized_keys; } && grep -qF \"" + line + "\" authorized_keys && echo POCKET-IS-IN'");
        putting = true;
        send();
        back();
    }
    void put(const std::string& said) {
        if (!putting) return;
        putting = false;
        const bool good = said.find("POCKET-IS-IN") != std::string::npos;
        if (good) { to.key = true; for (auto& s : book.servers) if (s.who == to.who && s.host == to.host) s.key = true; book.save(card); }
        screen.draw(false);
        ask(good ? "That's done" : "The server wouldn't take the key", good ? "Next time there'll be no password to type for this server." : "It may not let you change ~/.ssh/authorized_keys.", "OK");
        screen.redraw(); stale = true;
    }
};
}

int terminal(Fat& card) { auto t = std::make_unique<Terminal>(card); return t->run(); }
