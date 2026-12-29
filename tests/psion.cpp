// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a Psion Series 5mx with no window: psion ROM, then the same as tests/jornada.cpp.
#include "../core/drives.h"
#include "../core/modem.h"
#include "../core/psion5mx.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <thread>

// A WiFi modem, and what's said to it if that's wanted.
struct Modem : WifiModem {
    bool tell = false;
    int noise = 0;                                   // one byte in this many is spoilt or lost
    char last = 0;
    void say(char who, uint8_t b) { if (!tell) return; if (who != last) printf("\n%c ", last = who); if (b >= 32 && b < 127) putchar(b); else printf("[%02X]", b); }
    void take(uint8_t b) override { say('>', b); WifiModem::take(b); }
    uint8_t give() override { uint8_t b = WifiModem::give(); if (noise && rand() % noise == 0) { if (rand() & 1 && WifiModem::ready()) b = WifiModem::give(); else b ^= uint8_t(1 << rand() % 8); } say('<', b); return b; }
};

#ifdef __linux__
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
// The cable, with a computer's serial port at the other end: "cable LINK" makes LINK that port. As slow as the real thing.
struct Cable : SerialPlug {
    int fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK), noise = 0;
    uint8_t held[4096]; int have = 0, at = 0;
    explicit Cable(const char* where) {
        grantpt(fd); unlockpt(fd);
        termios t; const int other = open(ptsname(fd), O_RDWR | O_NOCTTY); tcgetattr(other, &t); cfmakeraw(&t); tcsetattr(other, TCSANOW, &t);        // (it's kept open, or there's no one there)
        unlink(where); if (symlink(ptsname(fd), where)) perror(where);
    }
    void frame(uint64_t) override { if (at == have) { const auto n = read(fd, held, sizeof held); have = n > 0 ? int(n) : 0; at = 0; } }
    void take(uint8_t b) override { if (noise && rand() % noise == 0) return; if (write(fd, &b, 1) != 1) {} }
    bool ready() const override { return at < have; }
    uint8_t give() override { uint8_t b = held[at++]; if (noise && rand() % noise == 0) b ^= 4; return b; }
    int lines() const override { return CTS | DSR | DCD; }
    void setLines(bool, bool) override {}
};
#endif

static std::vector<uint8_t> slurp(const char* p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    std::vector<uint8_t> d(f ? size_t(f.tellg()) : 0);
    f.seekg(0); f.read(reinterpret_cast<char*>(d.data()), long(d.size()));
    return d;
}

int main(int argc, char** argv) {
    auto j = std::make_unique<Psion5mx>();
    // "-" instead of a ROM: then use start FILE OFFSET.
    if (argc < 2 || (std::string(argv[1]) != "-" && !j->setRom(slurp(argv[1])))) { puts("That isn't a Series 5mx ROM"); return 1; }
    std::vector<int16_t> audio;
    Modem modem;
#ifdef __linux__
    std::unique_ptr<Cable> cable;
#endif
    int frames = 0;
    bool real = false;                               // no faster than a real one, for the internet's sake
    std::vector<int16_t> heard;
    auto run = [&](int n) { while (n-- > 0) { audio.clear(); j->runFrame(audio); heard.insert(heard.end(), audio.begin(), audio.end()); frames++; if (real) std::this_thread::sleep_for(std::chrono::milliseconds(8)); } };
    for (int i = 2; i < argc; i++) {
        const std::string c = argv[i];
        auto next = [&] { return i + 1 < argc ? argv[++i] : "0"; };
        if (c == "modem") { j->plug(&modem); real = true; }
#ifdef __linux__
        else if (c == "cable") { cable = std::make_unique<Cable>(next()); cable->noise = modem.noise; j->plug(cable.get()); real = true; }
#endif
        else if (c == "hear") modem.tell = true;
        else if (c == "noise") modem.noise = atoi(next());
        else if (c == "wires") printf("[%d] the serial port is %s\n", frames, j->serialOn() ? "on" : "off");
        else if (c == "log") j->log = [&](const std::string& s) { printf("[%d] %s\n", frames, s.c_str()); };
        else if (c == "run") run(atoi(next()));
        else if (c == "tap") { const int x = atoi(next()), y = atoi(next()); j->pen(x, y, true); run(8); j->pen(x, y, false); run(8); }
        else if (c == "drag") { // X Y X Y
            const int x = atoi(next()), y = atoi(next()), x2 = atoi(next()), y2 = atoi(next());
            for (int k = 0; k <= 8; k++) { j->pen(x + (x2 - x) * k / 8, y + (y2 - y) * k / 8, true); run(k ? 2 : 6); }
            j->pen(x2, y2, false); run(8);
        }
        else if (c == "type") for (const char* t = next(); *t; t++) { j->type(*t); run(7); }
        else if (c == "slotlog") j->slotLog = [&](uint32_t a, uint32_t v, bool w) { printf("[%d] %s %08X %X (%08X, lr %08X)\n", frames, w ? "W" : "r", a, v, j->cpu.current(), j->cpu.reg(14)); };
        else if (c == "start") { const char* f = next(); if (!j->startImage(slurp(f), uint32_t(strtoul(next(), nullptr, 0)))) { puts("can't start that"); return 1; } }
        else if (c == "card") { // FILES..., ending with "end": a card made of them
            std::vector<pcdisk::File> files; std::string err;
            for (std::string n = next(); n != "end" && n != "0"; n = next()) files.push_back({n.substr(n.find_first_not_of('/')), slurp(n.c_str())});
            auto d = drives::compactFlash(files, 4, err);
            if (d.empty() || !j->insertCard(d, 1)) { puts(("no card: " + err).c_str()); return 1; }
        }
        else if (c == "image") { if (!j->insertCard(slurp(next()), 2)) { puts("That isn't a card"); return 1; } }
        else if (c == "eject") { FILE* f = fopen("card.img", "wb"); fwrite(j->card.image.data(), 1, j->card.image.size(), f); fclose(f); printf("card %s\n", j->card.dirty ? "written to" : "unchanged"); j->removeCard(); }
        else if (c == "chord") { const int a = int(strtol(next(), nullptr, 0)), b = int(strtol(next(), nullptr, 0)); for (auto [k, d] : {std::pair{a, true}, {b, true}, {b, false}, {a, false}}) { j->key(k, d); run(4); } }
        else if (c == "files") { // lists the card's, and puts them in the folder "out"
            std::vector<pcdisk::File> files;
            if (!pcdisk::listFiles(j->card.image, files, true, true)) { puts("can't read the card"); return 1; }
            for (auto& f : files) {
                printf("%9zu  %s\n", f.data.size(), f.path.c_str());
                const std::filesystem::path to = "out/" + f.path;
                std::filesystem::create_directories(to.parent_path());
                std::ofstream(to, std::ios::binary).write(reinterpret_cast<const char*>(f.data.data()), long(f.data.size()));
            }
        }
        else if (c == "clock") j->setClock(uint32_t(atoll(next())));
        else if (c == "reset") j->reset();
        else if (c == "peek") { const uint32_t a = uint32_t(strtoul(next(), nullptr, 16)); uint32_t v; memcpy(&v, &j->ram[a & (Psion5mx::RAM_SIZE - 4)], 4); printf("[%d] %08X = %u\n", frames, a, v); }
        else if (c == "rest") { // how much of the time the processor is stopped
            const auto c0 = j->cpu.cycles(), r0 = j->cpu.rested();
            run(atoi(next()));
            printf("[%d] stopped for %.1f%% of the time\n", frames, 100.0 * double(j->cpu.rested() - r0) / double(j->cpu.cycles() - c0));
        }
        else if (c == "battery") j->unplug();
        else if (c == "prof") for (int n = atoi(next()); n > 0; n--) { run(1); fprintf(stderr, "%08X\n", j->cpu.current()); }
        else if (c == "restart") j->restart();
        else if (c == "swap") { // saves it, and carries on in another
            const auto t = std::chrono::steady_clock::now();
            const auto d = j->save();
            printf("saved %zu bytes in %.2f s\n", d.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
            FILE* f = fopen("psion.state", "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f);
            auto old = std::move(j);
            j = std::make_unique<Psion5mx>();
            j->setRom(slurp(argv[1]));
            const auto card = old->card.image; const auto id = old->card.id;
            if (!j->load(d, 3600)) { puts("wouldn't load"); return 1; }
            if (id) j->insertCard(card, id);
        }
        else if (c == "load") { if (!j->load(slurp(next()), 0)) { puts("wouldn't load"); return 1; } }
        else if (c == "colour") { // X Y RRGGBB: fails if that dot isn't
            const int x = atoi(next()), y = atoi(next()); const uint32_t want = uint32_t(strtoul(next(), nullptr, 16)), got = j->frame()[y * Psion5mx::WIDTH + x] & 0xFFFFFF;
            if (got != want) { printf("the dot at %d, %d is %06X, not %06X\n", x, y, got, want); return 1; }
        }
        else if (c == "quiet") heard.clear();
        else if (c == "wav") {
            FILE* f = fopen(next(), "wb");
            const uint32_t n = uint32_t(heard.size() * 2), h[] = {0x46464952, n + 36, 0x45564157, 0x20746D66, 16, 0x10001, 44100, 88200, 0x100002, 0x61746164, n};
            fwrite(h, 4, 11, f); fwrite(heard.data(), 2, heard.size(), f); fclose(f);
            int peak = 0; size_t loud = 0; for (int16_t v : heard) { peak = std::max(peak, abs(v)); loud += abs(v) > 200; }
            printf("sound: peak %d, %zu loud samples of %zu\n", peak, loud, heard.size());
        }
        else if (c == "hold") { const int x = atoi(next()), y = atoi(next()), n = atoi(next()); j->pen(x, y, true); run(n); j->pen(x, y, false); run(30); }
        else if (c == "key") { const int k = int(strtol(next(), nullptr, 0)); j->key(k, true); run(4); j->key(k, false); run(4); }
        else if (c == "where") printf("[%d] pc=%08X cpsr=%08X halted=%d idle=%d asleep=%d\n", frames, j->cpu.reg(15), j->cpu.cpsr(), j->cpu.halted(), j->idle(), j->asleep());
        else if (c == "speed") {
            const auto t = std::chrono::steady_clock::now(); const auto c0 = j->cpu.cycles();
            run(300);
            printf("5 seconds in %.2f, %.0f million clocks\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(), double(j->cpu.cycles() - c0) / 1e6);
        }
        else if (c == "ppm") {
            FILE* f = fopen(next(), "wb");
            fprintf(f, "P6 640 240 255\n");
            for (int p = 0; p < 640 * 240; p++) { const uint32_t v = j->frame()[p]; fputc(int(v >> 16 & 255), f); fputc(int(v >> 8 & 255), f); fputc(int(v & 255), f); }
            fclose(f);
        }
    }
    return 0;
}
