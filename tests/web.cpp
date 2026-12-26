// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The 5mx's web pages: fetching them down a line that spoils some of what it carries, unpacking them, and setting them out.
#include "../pocket5mx/call.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/link.h"
#include "../pocket5mx/page.h"
#include "webserver.h"
#include <cstdio>
#include <cstring>

static uint32_t t = 0;
namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
uint32_t clock() { return 1; }
uint32_t ticks() { return t += TIMER / 64; }
void keys(uint8_t c[8]) { memset(c, 0, 8); }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static void need(bool ok, const char* what) { if (!ok) { printf("wrong: %s\n", what); exit(1); } }

int main(int argc, char** argv) {
    need(argc > 1, "no pages");
    pretend::load(argv[1]);
    need(pretend::pages.size() > 4, "too few pages");
    Link link;
    Pass pass = pairing("abcd-efgh-jkm2");
    std::vector<std::string> good;
    for (int noise : {0, 20000, 1500}) {
        pretend::noise = noise;
        pretend::asked = 0;
        for (size_t n = 0; n < pretend::pages.size(); n++) {
            std::string got;
            Link::Message m;
            link.ask("10.0.0.1", pass, "POCKET1\nme\np\nO somewhere");
            for (int i = 0; link.busy(); i++) { need(i < 200000, "it never finished"); if (link.poll()) while (link.take(m)) if (m.kind != 'S') { got += m.kind; for (int k = 0; k < 4; k++) got += char(m.data.size() >> k * 8); got += m.data; } }
            while (link.take(m)) if (m.kind != 'S') { got += m.kind; for (int k = 0; k < 4; k++) got += char(m.data.size() >> k * 8); got += m.data; }
            if (!link.paired.id.empty()) { pass = link.paired; link.paired = {}; }
            need(got == pretend::pages[n], "what came isn't what was sent");
        }
    }
    pretend::noise = 0;
    auto go = [&](const char* what) { link.close(); link.ask("10.0.0.1", pass, "x"); std::string last; Link::Message m; for (int i = 0; link.busy() && i < 100000; i++) if (link.poll()) while (link.take(m)) if (m.kind != 'S') last = m.kind + m.data; while (link.take(m)) last = m.kind + m.data; pretend::asked = 0; if (last.compare(0, strlen(what), what)) { printf("it said %s\n", last.c_str()); need(false, what); } };
    pretend::asked = 0;
    pretend::inCall = true; go("D"); need(!pretend::inCall, "ending the call it was in");
    pretend::speed = 9600; go("D"); need(pretend::speed == 115200, "setting its speed");
    pretend::speed = 1200; pretend::ignores = true; go("EThe WiFi modem is set to 1200");
    pretend::speed = 600; go("EThe WiFi modem isn't answering");
    pretend::ignores = false;
    for (int f : {0, 1, 2}) for (uint32_t at : {115200u, 300u, 1200u}) { pretend::family = f; pretend::speed = at; go("D"); need(pretend::speed == 115200, "setting the speed of another sort of modem"); }
    link.close();
    auto join = [&](int f, const char* n, const char* p, const char* says, const char* told, Call::Step end) {
        Call c;
        pretend::family = f; pretend::wifi.clear(); pretend::speed = 1200;
        c.join(n, p);
        Call::Step k = Call::NOTHING;
        for (int i = 0; i < 100000 && k != Call::DONE && k != Call::FAILED; i++) k = c.poll();
        if (k != end || c.text.find(says) == c.text.npos || pretend::wifi != told) { printf("%s, having been told %s\n", c.text.c_str(), pretend::wifi.c_str()); need(false, "setting up a modem"); }
        need(!hw::serialLive(), "the port should be off after that");
    };
    join(0, "My OK Network", "pass word", "has joined My OK Network", "My OK Network|pass word", Call::DONE);
    join(0, "Net", "wrong", "is joining Net", "Net|wrong", Call::DONE);          // it says no too soon to have tried
    join(1, "Net", "abc", "has joined Net", "|\"Net,abc\"", Call::DONE);
    join(1, "Net, two", "abc", "can't be told", "", Call::FAILED);
    join(2, "Net", "abc", "is joining Net", "Net|abc", Call::DONE);
    pretend::family = 0;
    pretend::speed = 115200;
    { const Pass was = pass; pass.key[3] ^= 1; go("EThe web server doesn't know this Psion"); pass = pairing("ABCDEFGHJKM2"); go("EThe web server doesn't know this Psion"); pass = was; }
    go("D");
    for (int i = 0; i < 3000; i++) link.poll();
    need(!link.on(), "the port should have gone off");

    size_t lines = 0;
    for (const std::string& a : pretend::pages) {
        if (a[0] != 'P') continue;
        Page p;
        for (size_t at = 0; at + 5 <= a.size();) {
            uint32_t n = 0;
            for (size_t i = 0; i < 4; i++) n |= uint32_t(uint8_t(a[at + 1 + i])) << i * 8;
            const std::string d = a.substr(at + 5, n);
            std::string s;
            if (a[at] == 'P') {
                need(unpack(d, 0, 1 << 20, s) && p.parse(s), "unpacking a page");
                good.push_back(d);
                need(p.number && !p.title.empty(), "its number and title");
            } else if (a[at] == 'I') { need(unpack(d, 6, 60000, s), "unpacking a picture"); p.picture(size_t(uint8_t(d[0])), uint8_t(d[2]) | uint8_t(d[3]) << 8, uint8_t(d[4]) | uint8_t(d[5]) << 8, s); }
            at += 5 + n;
        }
        for (int size = 0; size < 4; size++) {
            p.setOut(size);
            for (auto& r : p.runs) need(r.x >= Page::LEFT && r.x + r.w <= ui::W, "something goes off the side");
            for (auto& l : p.lines) { need(l.h <= 196, "a line that's too tall"); p.draw(l, 24, 1, 1); }
            lines += p.lines.size();
            // Every letter's there, in order.
            uint32_t at = 0;
            for (auto& r : p.runs) if (r.size) { need(r.at >= at, "the order"); at = r.at + r.size; }
        }
    }
    // Damage: it has to be noticed, or at least do no harm.
    int kept = 0;
    for (int i = 0; i < 4000; i++) {
        std::string d = good[pretend::chance() % good.size()];
        if (d.size() > 4000) d.resize(4000);
        for (int k = 0; k < 3; k++) d[pretend::chance() % d.size()] = char(pretend::chance());
        std::string s;
        kept += unpack(d, 0, 1 << 20, s);
        // And a page that's wrong before it's packed.
        std::string raw;
        if (!unpack(good[i % 2], 0, 1 << 20, raw)) continue;
        for (int k = 0; k < 4; k++) raw[pretend::chance() % raw.size()] = char(pretend::chance());
        Page p;
        if (p.parse(raw)) { p.setOut(i % 4); for (auto& l : p.lines) if (l.h <= 196) p.draw(l, 24, 0, 0); }
    }
    need(!kept, "damage that wasn't noticed");
    for (int i = 0; i < 64; i++) need(!hw::dots[hw::LINE * hw::HEIGHT + i], "it drew off the screen");
    printf("%zu pages, %zu lines\n", good.size(), lines);
}
