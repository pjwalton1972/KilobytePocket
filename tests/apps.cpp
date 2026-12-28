// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Presses keys and taps at random in the bare 5mx's own programs, and then looks at the card: apps CARD.img TICKS [SEED].
// Best with -fsanitize=address,undefined.
#include "../pocket5mx/alarms.h"
#include "../pocket5mx/buttons.h"
#include "../pocket5mx/contacts.h"
#include "../pocket5mx/diary.h"
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/linked.h"
#include "../pocket5mx/mail.h"
#include "../pocket5mx/micro.h"
#include "../pocket5mx/notes.h"
#include "../pocket5mx/pascal.h"
#include "../pocket5mx/pascal/runtime.h"
#include "../pocket5mx/sheet.h"
#include "../pocket5mx/sums.h"
#include "../pocket5mx/tales.h"
#include "../pocket5mx/term.h"
#include "../pocket5mx/ui.h"
#include "../pocket5mx/web.h"
#include "../pocket5mx/words.h"
#include "webserver.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

static uint32_t seed = 5;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::vector<uint8_t> disk;
static bool sector(uint32_t n, uint8_t* p, bool write) {
    if ((uint64_t(n) + 1) * 512 > disk.size()) return false;
    if (write) memcpy(&disk[n * 512], p, 512); else memcpy(p, &disk[n * 512], 512);
    return true;
}
struct Over {};
static long gone = 0, most = 0;
static bool penIs = false;

namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {}
bool tick() { if (pretend::real >= 0) usleep(300); if (++gone > most) throw Over(); return true; }
uint32_t clock() { return 851537200 + uint32_t(gone * 3); }
void setClock(uint32_t) {}
void keys(uint8_t c[8]) {
    memset(c, 0, 8);
    if (gone & 1 || (pretend::real >= 0 && pretend::came < 5000)) return;        // it has to get in first
    const uint32_t r = rnd() % 100;
    auto press = [&](int code) { c[code >> 4] |= uint8_t(1 << (code & 7)); };
    static const int MOVES[] = {0x73, 0x50, 0x71, 0x70, 0x30, 0x11, 0x45, 0x30, 0x50};
    if (r < 40) press(MOVES[rnd() % 9]);
    else if (r < 42) press(0x26);
    else if (r < 90) press(int(rnd() % 8 << 4 | rnd() % 6));
    if (rnd() % 8 == 0) press(0x76);
    if (rnd() % 16 == 0) press(0x46);
    if (rnd() % 16 == 0 && !(c[2] & 0x40)) press(0x56);
}
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
void beats(bool) {}
uint32_t ticks() { return uint32_t(gone) * 8000; }
bool charging() { return true; }
bool penDown() { if (rnd() % 12 == 0) penIs = !penIs && rnd() % 3 == 0; return penIs; }
bool pen(int& x, int& y) { x = int(rnd() % 4096); y = int(rnd() % 4096); return true; }
}

// There's no ARM here to run them, so what a Pascal program does is anything at all.
extern "C" { void pascalOn(void (*f)(void*), void* what, void*) { f(what); } void basicFlush() {} }
namespace pascal {
Ending run(const Program&, const std::vector<std::string>&, const std::string&, Host& h, uint32_t) {
    Ending e;
    for (int i = 0; i < 200 && !h.leaving(); i++) switch (rnd() % 6) {
        case 0: if (h.key() < 0) i = 200; break;
        case 1: h.pressed(); break;
        case 2: h.pause(rnd() % 300); break;
        case 3: h.screen.attr = uint8_t(rnd()); break;
        default: for (int k = 0; k < 60; k++) h.screen.put(uint8_t(rnd())); h.breathe();
    }
    if (h.leaving()) e.left = true; else if (rnd() & 1) { e.why = "It divided by nothing"; e.line = int(rnd() % 30); }
    return e;
}
}

int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    disk.assign(std::istreambuf_iterator<char>(f), {});
    most = atol(argv[2]);
    if (const char* p = getenv("PAGES")) pretend::load(p);
    if (argc > 3) seed = uint32_t(atoi(argv[3]));
    Fat card;
    if (!card.mount(sector)) { puts("can't read the card"); return 1; }
    card.makeFolder("WEB", 0);
    if (argc < 4 || atoi(argv[3]) & 1) { pretend::knows = {"12345678", std::string(32, 9)}; card.write("WEB", "KEY.DAT", "KPW1" + pretend::knows.id + pretend::knows.key, 0); }        // paired, or not yet
    card.write("WEB", "WEB.TXT", "server\t10.0.0.1\nmark\tSomewhere\thttp://a.example/\n", 0);
    card.makeFolder("SSH", 0);
    card.write("SSH", "SSH.TXT", std::string("letters\t1\r\nserver\ttester\t10.0.0.1:22\tkey\r\nserver\tx\t10.0.0.2:23\r\ntelnet\t10.0.0.3:23\r\nserial\t9600\r\nserial\t115200\r\n") + (getenv("KNOWN") ? std::string("known\t10.0.0.1:22\t") + getenv("KNOWN") + "\r\n" : ""), 0);
    card.write("SSH", "SEED.DAT", std::string(32, 's'), 0);
    card.write("SSH", "KEY.DAT", "KPK1" + std::string(32, 5), 0);
    card.makeFolder("PASCAL", 0);
    card.write("PASCAL", "one.pas", "program One;\r\nuses Two;\r\n{ a comment\r\n  that goes on }\r\nvar i: Integer;\r\nbegin\r\n  for i := 1 to 10 do\r\n    WriteLn(Twice(i), '\x9C')\r\nend.\r\n", 0);
    card.write("PASCAL", "two.pas", "unit Two;\ninterface\nfunction Twice(n: Integer): Integer;\nimplementation\nfunction Twice;\nbegin Twice := n * 2 end;\nend.\n", 0);
    { std::string d(4096, char(0)); d[262] = 3; d[263] = 0x20; card.makeFolder("BEEB", 0); card.write("BEEB", "a.ssd", d, 0); card.write("BEEB", "_SETUP", "A.SSD\tZ X : /\nB.SSD\tnonsense\n", 0); }
    if (const char* p = getenv("STORY")) { std::ifstream i(p, std::ios::binary); card.makeFolder("STORIES", 0); card.write("STORIES", "A.Z3", std::string(std::istreambuf_iterator<char>(i), {}), 0); if (const char* q = getenv("STORY2")) { std::ifstream j(q, std::ios::binary); card.write("STORIES", "B.Z5", std::string(std::istreambuf_iterator<char>(j), {}), 0); } if (const char* q = getenv("PICTURES")) { std::ifstream j(q, std::ios::binary); const std::string x{std::istreambuf_iterator<char>(j), {}}; card.write("STORIES", x.compare(0, 4, "MaPi") && x.compare(0, 4, "MaP2") ? "A.PIC" : "A.GFX", x, 0); } }
    Linked::own = Linked::files = &card;
    if (argc < 4 || atoi(argv[3]) & 1) { Linked l; l.load(); if (l.all.size() != 1 || !l.use(Linked::WEB) || l.use(Linked::MAIL)->server() != "10.0.0.1" || l.use(Linked::WEB)->pass.key != pretend::knows.key) { puts("the web server that there was isn't among the connections"); return 1; } }
    DiaryFile dates(card);
    memcpy(ui::settings.icon, ui::USUAL, ui::ICONS);
    ui::settings.size = 1;
    int visits = 0;
    try {
        for (;; visits++) {
            dates.load();
            if (dates.locked) { puts("the diary can't be read back"); return 1; }
            alarms::plan(dates.diary);
            (void)dates.coming();
            int go = 0;
            switch (visits % 15) { case 14: go = tales(card); break; case 13: go = micro(card); break; case 12: go = pascalHere(card); break; case 11: if (!(go = connections(Linked::For(visits / 15 % 3)))) go = ui::GO_HOME; break; case 8: case 9: go = mail(card); break; case 0: go = diary(dates); break; case 1: go = notes(card); break; case 2: go = contacts(card); break; case 3: go = sums(); break; case 4: go = web(card); break; case 6: go = words(card); break; case 7: go = sheet(card); break; case 5: go = terminal(card); break; default: go = buttons(); }
            if (!ui::isGo(go)) { puts("it doesn't say where to go"); return 1; }
        }
    } catch (Over) {}
    for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); return 1; }
    Fat again;
    std::vector<Fat::Entry> l;
    if (!again.mount(sector) || !again.list("NOTES", l)) { puts("the card's damaged"); return 1; }
    // Nothing that was downloaded may be anywhere or anything that it shouldn't.
    if (again.list("DOWNLOAD", l)) for (auto& e : l) if (e.name == "WRONG.SUM" || e.name.find('/') != std::string::npos) { puts("a damaged download was kept"); return 1; }
    DiaryFile now(again);
    now.load();
    if (now.locked) { puts("the diary can't be read back"); return 1; }
    printf("%d visits, %zu notes and %zu entries\n", visits, l.size(), now.diary.entries.size());
    if (argc > 4) std::ofstream(argv[4], std::ios::binary).write(reinterpret_cast<char*>(disk.data()), long(disk.size()));
}
