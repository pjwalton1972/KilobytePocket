// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a 200LX with no window. Arguments are done in order:
//   card FILE, files DIR (makes a card), run FRAMES, type TEXT (\n is Enter), key CODE, speed N,
//   want TEXT (fails unless it's on the screen), text (prints it), ppm FILE
#include "../core/drives.h"
#include "../core/lx200.h"
#include "../core/modem.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <thread>

static std::vector<uint8_t> slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

int main(int argc, char** argv) {
    std::string err;
    auto lx = std::make_unique<Lx200>();
    if (!lx->setDisk(Lx200::INTERNAL, drives::internal(slurp(FREEDOS), err))) { fprintf(stderr, "no internal drive: %s\n", err.c_str()); return 1; }
    std::vector<int16_t> audio;
    WifiModem modem;
    bool real = false;                               // no faster than twice a real one, for the internet's sake
    auto insert = [&](std::vector<uint8_t> d) { return Lx200::isHardDisk(d) ? lx->setDisk(Lx200::BIGCARD, d) : lx->setDisk(Lx200::CARD, d); };
    for (int i = 1; i < argc; i++) {
        const std::string c = argv[i], a = i + 1 < argc ? argv[i + 1] : "";
        if (c == "modem") { lx->plug(&modem); real = true; continue; }
        if (c == "text") { fputs(lx->text().c_str(), stdout); continue; }
        i++;
        if (c == "card") { if (!insert(slurp(a))) { puts("bad card"); return 1; } }
        else if (c == "files") {
            std::vector<pcdisk::File> f;
            for (auto& e : std::filesystem::recursive_directory_iterator(a)) if (e.is_regular_file()) f.push_back({std::filesystem::relative(e.path(), a).generic_string(), slurp(e.path().string())});
            if (!insert(drives::card(f, err))) { puts(err.c_str()); return 1; }
        }
        else if (c == "run") for (int n = atoi(a.c_str()); n > 0; n--) { lx->runFrame(audio); if (real) std::this_thread::sleep_for(std::chrono::milliseconds(8)); }
        else if (c == "speed") lx->setSpeed(atoi(a.c_str()));
        else if (c == "key") { const int k = int(strtol(a.c_str(), nullptr, 0)); lx->key(k, true); lx->runFrame(audio); lx->key(k, false); lx->runFrame(audio); }
        else if (c == "type") for (size_t k = 0; k < a.size(); k++) {
            char ch = a[k];
            if (ch == '\\' && k + 1 < a.size() && a[k + 1] == 'n') { ch = '\r'; k++; }
            lx->type(ch); for (int n = 0; n < 3; n++) lx->runFrame(audio);
        }
        else if (c == "want") { if (lx->text().find(a) == std::string::npos) { printf("Not on the screen: %s\n%s", a.c_str(), lx->text().c_str()); return 1; } }
        else if (c == "ppm") {
            FILE* f = fopen(a.c_str(), "wb");
            fprintf(f, "P6 %d %d 255\n", Lx200::WIDTH, Lx200::HEIGHT);
            for (int p = 0; p < Lx200::WIDTH * Lx200::HEIGHT; p++) { const uint32_t v = lx->frame()[p]; fputc(int(v >> 16 & 255), f); fputc(int(v >> 8 & 255), f); fputc(int(v & 255), f); }
            fclose(f);
        }
        else { printf("what is %s?\n", c.c_str()); return 1; }
    }
    return 0;
}
