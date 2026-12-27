// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What the computer can ask for, each with a letter: I, how things are. L, what's in a folder. G, a file. P, to put one there: D is some
// of it and Z its check. M, a new folder. R, another name. X, to delete. T, the time. C, to stop. W, who it is. The answers are
// K for done, E for why not, and L, D and Z again.
#include "share.h"
#include "alarms.h"
#include "fat.h"
#include "forms.h"
#include "hardware.h"
#include "secrets.h"
#include "stream.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace ui;
constexpr int TOP = 24, FOOT = 220;
constexpr const char *KEPT = "POCKET.LNK", *HALF = "LINK$$$.TMP";

uint32_t check(uint32_t c, const char* p, size_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320 : v >> 1; t[i] = v; }
    while (n--) c = c >> 8 ^ t[(c ^ uint8_t(*p++)) & 255];
    return c;
}
std::string hex(const std::string& s) { std::string o; for (char c : s) { o += "0123456789ABCDEF"[uint8_t(c) >> 4]; o += "0123456789ABCDEF"[c & 15]; } return o; }
std::string unhex(const std::string& s) { std::string o; for (size_t i = 0; i + 1 < s.size(); i += 2) o += char(strtoul(s.substr(i, 2).c_str(), nullptr, 16)); return o; }
std::vector<std::string> parts(const std::string& s, char between) {
    std::vector<std::string> o{""};
    for (char c : s) if (c == between) o.push_back(""); else o.back() += c;
    return o;
}
uint32_t number(const std::string& s) { return uint32_t(strtoul(s.c_str(), nullptr, 10)); }

class Share {
public:
    Share(Fat& o, Fat& f) : own(o), files(f) {
        std::string s;
        if (own.read("", KEPT, s, 2000)) if (const auto l = parts(s, '\n'); l.size() > 4) { wifi = l[0] == "wifi"; address = l[1]; pass = {unhex(l[2]), unhex(l[3])}; computer = l[4]; }
        if (pass.id.size() != 8 || pass.key.size() != 32) pass = {};
    }
    ~Share() { watch = nullptr; stop(); stream.close(); }

    int run() {
        self = this;
        draw();
        watch = [] { return self->pump(); };
        if (!wifi || (!address.empty() && !pass.id.empty())) begin();
        for (;;) {
            const Event e = wait();
            if (e.kind == Event::TICK || e.kind == Event::DATA) { show(); continue; }
            if (e.kind == Event::PEN) {
                if (e.y >= 34 && e.y < 62 && e.x >= 24 && e.x < 264) choose(e.x >= 144);
                else if (e.y >= FOOT && e.x > W - 140 && !stream.on()) begin();
                continue;
            }
            if (e.kind != Event::KEY) continue;
            int k = e.key;
            if (k == DO_MENU) {
                static const Item I[] = {{"The computer's address\u2026", 1}, {"Pair with a code\u2026", 2}, {"Connect again", 3}, {"Home", GO_HOME}};
                k = menu(I, 4).key;
                if (k == 1 || k == 2) { settings(k == 2); continue; }
                if (k == 3) { begin(); continue; }
            }
            if (k == ESC) return GO_HOME;
            if (isGo(k)) return k;
            if (k == LEFT || k == RIGHT || k == TAB) choose(!wifi);
            else if (k == ENTER && !stream.on()) begin();
        }
    }

private:
    static Share* self;
    Fat &own, &files;
    Stream stream;
    Pass pass, code;
    std::string address, computer, state = "", about;
    bool wifi = false, changed = true, met = false;
    // What's being sent or put, and how much of it has been.
    enum { NOTHING, SENDING, PUTTING, IGNORING } busy = NOTHING;
    Fat::Whole file;
    std::string folder, name, rest;
    uint32_t done = 0, sum = 0;
    int sent = 0, put = 0, shown = -1;

    void keep() { own.write("", KEPT, std::string(wifi ? "wifi" : "cable") + "\n" + address + "\n" + hex(pass.id) + "\n" + hex(pass.key) + "\n" + computer + "\n", now().dos); }
    void say(const std::string& s, const std::string& more = "") { state = s; about = more; changed = true; }

    void choose(bool w) {
        if (w == wifi) return;
        stop(); stream.close();
        wifi = w; met = false;
        keep(); draw();
        begin();
    }
    void begin() {
        stop();
        met = false;
        if (wifi && (address.empty() || (pass.id.empty() && code.id.empty()))) { settings(pass.id.empty()); return; }
        if (wifi) { stream.wifi(address, code.id.empty() ? pass : code); say("Calling " + (computer.empty() ? address : computer)); }
        else { stream.cable(); say("Waiting for the computer", "Start Kilobyte Pocket Link there, and choose the cable that this is on."); }
    }
    void settings(bool pair) {
        watch = nullptr;
        stop(); stream.close();
        std::string a = address, c;
        bool good = askWords("Link by WiFi", "The computer's address", a, false, "Kilobyte Pocket Link shows it, such as 192.168.1.20");
        if (good && (pair || pass.id.empty())) {
            good = askWords("Link by WiFi", "The pairing code", c, false, "Kilobyte Pocket Link has one under Pair by WiFi. Connecting by the cable once does it too.");
            if (good) { code = pairing(c); if (code.id.empty()) { ask("That isn't a code", "It's twelve letters and numbers.", "OK"); good = false; } }
        }
        if (good) { address = a; wifi = true; keep(); }
        settle(); draw();
        say(good ? "" : "Not connected", good ? "" : wifi ? "Enter tries again." : "");
        watch = [] { return self->pump(); };
        if (good) begin();
    }

    // ---- what's asked for

    void answer(char kind, const std::string& s = "") { stream.send(kind + s); }
    void no(const std::string& why) { answer('E', why); }
    bool split(const std::string& path) {
        const size_t cut = path.rfind('/');
        folder = cut == std::string::npos ? "" : path.substr(0, cut);
        name = path.substr(cut + 1);
        std::string up = name;
        for (char& c : up) if (c >= 'a' && c <= 'z') c = char(c - 32);
        return !name.empty() && !(folder.empty() && &own == &files && (up.compare(0, 7, "POCKET.") == 0 || up == "KERNEL.SYS"));      // those are us
    }
    void stop() {
        if (busy == PUTTING) files.remove(folder, HALF);
        busy = NOTHING; rest = std::string(); file.runs = {};
        shown = -1; changed = true;
    }

    void act(const std::string& m) {
        active();
        const std::string s = m.substr(1);
        switch (m[0]) {
            case 'W': {                              // its name, its address, and whether we've met
                const auto p = parts(s, '\n');
                computer = p[0];
                if (p.size() > 1 && !p[1].empty() && !wifi) address = p[1];
                if ((p.size() > 2 && p[2] == "new") || !code.id.empty()) pass = stream.own();
                code = {};
                met = true;
                keep();
                say("Connected to " + computer, "Look after the files from there. Esc finishes.");
                return;
            }
            case 'I': {
                char b[200];
                snprintf(b, sizeof b, "size=%lu\nfree=%lu\nclock=%lu\npower=%s\n", static_cast<unsigned long>(hw::cardSectors() / 2), static_cast<unsigned long>(files.freeKB()), static_cast<unsigned long>(hw::clock()), hw::charging() ? "mains" : "batteries");
                answer('K', b);
                return;
            }
            case 'L': {
                std::vector<Fat::Entry> l;
                if (!files.list(s, l)) { no("That folder isn't there"); return; }
                std::string o;
                for (const Fat::Entry& f : l) {
                    if (s.empty() && !split(f.name)) continue;
                    if (f.name == HALF) continue;
                    o += (f.folder ? "D\t" : "F\t") + std::to_string(f.size) + "\t" + std::to_string(f.when) + "\t" + f.name + "\n";
                    if (o.size() > 8000) { answer('L', o); o.clear(); }
                }
                answer('L', o); answer('K');
                return;
            }
            case 'G':
                stop();
                if (!split(s) || !files.open(folder, name, file)) { no("That file isn't there, or it's damaged"); return; }
                answer('K', std::to_string(file.size));
                busy = SENDING; done = 0; sum = ~0u; changed = true;
                return;
            case 'P': {
                const auto p = parts(s, '\n');
                stop();
                busy = IGNORING;                     // what's coming, if this can't be done
                if (p.size() < 3 || !split(p[0])) { no("It can't have that name"); return; }
                const uint32_t size = number(p[1]);
                if (files.freeKB() < size / 1024 + 64) { no("There isn't room on the card"); return; }
                if (!files.create(folder, HALF, size, number(p[2]), file)) { no("It can't go there"); return; }
                busy = PUTTING; done = 0; sum = ~0u; rest.clear(); changed = true;
                answer('K');
                return;
            }
            case 'D':
                if (busy != PUTTING) return;
                sum = check(sum, s.data(), s.size());
                rest += s;
                if (!flush(false)) { stop(); busy = IGNORING; no("The card couldn't be written to"); }
                return;
            case 'Z': {
                if (busy != PUTTING) { busy = NOTHING; return; }
                const bool good = done + rest.size() == file.size && flush(true) && number(s) == ~sum;
                if (!good) { stop(); no("It was damaged on the way"); return; }
                busy = NOTHING;
                if (!files.move(folder, HALF, folder, name)) { files.remove(folder, HALF); stop(); no("It can't have that name, or the one there can't be changed"); return; }
                put++;
                stop(); answer('K');
                return;
            }
            case 'M': if (split(s) && files.makeFolder(s, now().dos)) answer('K'); else no("That folder can't be made"); return;
            case 'R': {
                const auto p = parts(s, '\n');
                if (p.size() < 2 || !split(p[1])) { no("It can't have that name"); return; }
                const std::string f = folder, n = name;
                if (split(p[0]) && files.move(folder, name, f, n)) answer('K'); else no("It can't have that name");
                return;
            }
            case 'X': if (split(s) && (files.remove(folder, name) || files.removeFolder(s))) answer('K'); else no("That can't be deleted"); return;
            case 'T': alarms::forget(); hw::setClock(number(s)); answer('K'); changed = true; return;
            case 'C': if (busy == SENDING || busy == PUTTING) { stop(); no("Stopped"); } else busy = NOTHING; return;
            default: no("This Pocket is too old for that");
        }
    }
    bool flush(bool all) {
        size_t at = 0;
        for (; at < rest.size() && (all || rest.size() - at >= 512); at += 512) {
            uint8_t b[512] = {};
            const size_t n = std::min<size_t>(512, rest.size() - at);
            memcpy(b, rest.data() + at, n);
            const uint32_t to = file.at(done / 512);
            if (!to || !files.raw(to, b, true)) return false;
            done += uint32_t(n);
        }
        rest.erase(0, at);
        return true;
    }
    void more() {
        std::string s = "D";
        for (int i = 0; i < 7 && done < file.size; i++) {
            uint8_t b[512];
            const uint32_t from = file.at(done / 512), n = std::min<uint32_t>(512, file.size - done);
            if (!from || !files.raw(from, b, false)) { stop(); no("The card couldn't be read"); return; }
            s.append(reinterpret_cast<const char*>(b), n);
            done += n;
        }
        sum = check(sum, s.data() + 1, s.size() - 1);
        if (s.size() > 1) stream.send(s);
        if (done >= file.size) { answer('Z', std::to_string(uint32_t(~sum))); sent++; stop(); }
    }

    // Everything that happens. True if there's something new to show.
    bool pump() {
        switch (stream.poll()) {
            case Stream::SAID: say(stream.text); break;
            case Stream::THROUGH: answer('H', "1\n" + (pass.id.empty() ? "" : hex(pass.id)) + "\n"); say("Connected"); break;
            case Stream::LOST: stop(); code = {}; say(met ? "It's finished" : "Not connected", stream.text + ". Enter tries again."); met = false; break;
            default: break;
        }
        std::string m;
        while (stream.take(m)) if (!m.empty()) act(m);
        if (busy == SENDING && stream.room()) { more(); active(); }
        if (busy == SENDING || busy == PUTTING) { const int p = file.size ? int(uint64_t(done) * 100 / file.size) : 100; if (p != shown) { shown = p; changed = true; } }
        return changed;
    }

    // ---- what there is to see

    void draw() {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, "Link", BOLD);
        invert(0, 0, W, TOP - 1);
        for (int i = 0; i < 2; i++) {
            const char* s = i ? "WiFi" : "Cable";
            frame(24 + i * 120, 34, 121, 28, 3);
            ui::text(24 + i * 120 + (121 - width(s, BOLD)) / 2, 36, s, BOLD);
            if (wifi == bool(i)) invert(25 + i * 120, 35, 119, 26);
        }
        fill(0, FOOT, W, 1, 2);
        changed = true;
        show();
    }
    void show() {
        if (!changed) return;
        changed = false;
        fill(0, 66, W, FOOT - 66, 0);
        ui::text(24, 78, fitted(state, W - 48, BOLD), BOLD);
        ui::text(24, 104, fitted(about, W - 48, SMALL), SMALL, 2);
        if (busy == SENDING || busy == PUTTING) {
            ui::text(24, 134, fitted((busy == SENDING ? "Sending " : "Getting ") + name, W - 120));
            char b[8]; snprintf(b, sizeof b, "%d%%", std::max(shown, 0));
            ui::text(W - 24 - width(b), 134, b);
            frame(24, 162, W - 48, 14, 3); fill(26, 164, (W - 52) * std::max(shown, 0) / 100, 10, 3);
        }
        if (sent || put) {
            std::string s;
            if (put) s = std::to_string(put) + (put == 1 ? " file has come here" : " files have come here");
            if (sent) s += (put ? ", and " : "") + std::to_string(sent) + (sent == 1 ? " has" : " have") + " been sent";
            ui::text(24, 188, s, SMALL);
        }
        fill(0, FOOT + 1, W, H - FOOT - 1, 0);
        ui::text(10, FOOT + 1, "Tab: cable or WiFi    Menu: its address, and pairing    Esc: home", SMALL, 2);
        if (!stream.on()) ui::text(W - 14 - width("Connect", SMALL), FOOT + 1, "Connect", SMALL);
    }
};
Share* Share::self = nullptr;
}

int share(Fat& own, Fat& files) {
    if (!secrets(files)) return GO_HOME;
    auto s = new Share(own, files);
    const int go = s->run();
    delete s;
    keepSecrets(files);
    return go;
}
