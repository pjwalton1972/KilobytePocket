// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs Pascal programs in a pretend ARM, and checks what they say: pascal IMAGE FOLDER, for each NAME.pas and NAME.out there (and
// NAME.in, which is typed). Or pascal IMAGE FILE.pas, for only that, showing what it says.
#include "../core/arm.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace fs = std::filesystem;

static std::string slurp(const fs::path& p, bool* there = nullptr) { std::ifstream f(p, std::ios::binary); if (there) *there = bool(f); return {std::istreambuf_iterator<char>(f), {}}; }
static std::string upper(std::string s) { for (char& c : s) c = char(toupper(uint8_t(c))); return s; }

struct Machine : arm::Bus {
    std::vector<uint8_t> b = std::vector<uint8_t>(8 << 20);
    std::string said, typed, sizes, code, drawn;
    size_t at = 0;
    std::map<std::string, std::string> files;
    fs::path folder;
    bool over = false, wild = false;
    std::unique_ptr<arm::Arm> cpu;
    uint64_t compiled = 0;
    uint32_t get(uint32_t a) { uint32_t v = 0; if (a + 4 <= b.size()) memcpy(&v, &b[a], 4); return v; }
    std::string text(uint32_t a) { return a < b.size() ? std::string(reinterpret_cast<char*>(&b[a])) : ""; }
    std::string* file(const std::string& n) {
        const std::string u = upper(n);
        if (auto i = files.find(u); i != files.end()) return &i->second;
        // Anything else that the test has with it.
        for (auto& e : fs::directory_iterator(folder)) if (upper(e.path().filename().string()) == u) return &(files[u] = slurp(e.path()));
        return nullptr;
    }
    uint32_t read(uint32_t a, int n) override { uint32_t v = 0; if (a + 4 <= b.size() && a >= 0x1000) memcpy(&v, &b[a], size_t(n)); else { wild = true; cpu->stop(); } return v; }
    void write(uint32_t a, uint32_t v, int n) override {
        if (a + 4 <= b.size() && a >= 0x1000) { memcpy(&b[a], &v, size_t(n)); return; }
        if (a != 0xF0000000 || v + 20 > b.size()) { wild = true; cpu->stop(); return; }
        const uint32_t what = get(v), p = get(v + 4), q = get(v + 8), r = get(v + 12), s = get(v + 16);
        uint32_t back = 0;
        switch (what) {
            case 1: said.append(reinterpret_cast<char*>(&b[p]), q); if (said.size() > 2000000) { over = true; cpu->stop(); } break;
            case 2: back = at < typed.size() ? uint8_t(typed[at++]) : ~0u; break;
            case 3: { const std::string* f = file(text(p)); back = f ? uint32_t(f->size()) : ~0u; break; }
            case 4: if (const std::string* f = file(text(p))) memcpy(&b[r], f->data(), std::min<size_t>(s, f->size())); break;
            case 5: files[upper(text(p))] = std::string(reinterpret_cast<char*>(&b[r]), s); back = 1; break;
            case 6: back = files.erase(upper(text(p))) != 0; break;
            case 7: if (std::string* f = file(text(p))) { const std::string t = *f; files.erase(upper(text(p))); files[upper(text(r))] = t; back = 1; } break;
            case 8: { uint32_t i = 0; for (auto& f : files) if (f.first != "TEST.PAS" && i++ == q) { strncpy(reinterpret_cast<char*>(&b[p]), f.first.c_str(), 63); back = 1; } break; }
            case 9: back = at < typed.size(); break;
            case 10: back = uint32_t(cpu->cycles() / 36864); break;
            case 11: over = true; cpu->stop(); break;
            case 12: compiled = cpu->cycles(); break;
            case 13: sizes = text(p); break;
            case 15: drawn.assign(reinterpret_cast<char*>(&b[p]), 76800); break;
            case 14: code.assign(reinterpret_cast<char*>(&b[p]), q); break;
        }
        memcpy(&b[v], &back, 4);
    }
    uint8_t* hostPage(uint32_t a, bool) override { return a >= 0x1000 && a + 1024 <= b.size() ? &b[a & ~1023u] : nullptr; }
    // False if it went somewhere that it shouldn't have, or never ended.
    bool go(const std::string& image, uint64_t most) {
        memcpy(&b[0x8000], image.data(), image.size());
        cpu = std::make_unique<arm::Arm>(*this, arm::Arm::Model::ARM710T);
        cpu->reset(); cpu->setCpsr(0xD3); cpu->setReg(15, 0x8000);
        while (!over && !wild && cpu->cycles() < most) cpu->run(1000000);
        if (wild) said += "WILD at " + std::to_string(cpu->reg(15)) + "\n"; else if (!over) said += "NEVER ENDED\n";
        return over;
    }
};
static std::string plain(const std::string& s) { std::string t; for (char c : s) if (c != '\r') t += c; return t; }

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string image = slurp(argv[1]);
    if (image.empty()) { puts("There's no image"); return 1; }
    std::vector<fs::path> l;
    const bool all = fs::is_directory(argv[2]);
    if (all) { for (auto& e : fs::directory_iterator(argv[2])) if (e.path().extension() == ".pas" && fs::exists(fs::path(e.path()).replace_extension(".out"))) l.push_back(e.path()); std::sort(l.begin(), l.end()); } else l.push_back(argv[2]);
    int wrong = 0;
    for (auto& p : l) {
        auto m = std::make_unique<Machine>();
        m->folder = p.parent_path().empty() ? fs::path(".") : p.parent_path();
        m->files["TEST.PAS"] = slurp(p);
        m->typed = slurp(fs::path(p).replace_extension(".in"));
        std::replace(m->typed.begin(), m->typed.end(), '\n', '\r');
        m->go(image, uint64_t(argc > 3 ? atoi(argv[3]) : 200) * 36864000);
        const std::string got = plain(m->said);
        const double ms = 36864.0;
        if (!all) { fwrite(got.data(), 1, got.size(), stdout); fprintf(stderr, "[%.0f ms to compile, %.0f to run; %s bytes]\n", double(m->compiled) / ms, double(m->cpu->cycles() - m->compiled) / ms, m->sizes.c_str()); std::ofstream("code.bin", std::ios::binary) << m->code; if (!m->drawn.empty()) { std::ofstream f("drawn.pgm", std::ios::binary); f << "P5 640 240 15\n"; for (char c : m->drawn) f << char(15 - (c & 15)) << char(15 - (c >> 4 & 15)); } return 0; }
        const std::string want = plain(slurp(fs::path(p).replace_extension(".out")));
        if (got == want) { printf("%-24s fine: %.0f ms, %.0f ms\n", p.stem().string().c_str(), double(m->compiled) / ms, double(m->cpu->cycles() - m->compiled) / ms); continue; }
        wrong++;
        size_t i = 0; int line = 1;
        while (i < got.size() && i < want.size() && got[i] == want[i]) if (got[i++] == '\n') line++;
        const size_t s = got.rfind('\n', i ? i - 1 : 0) == got.npos ? 0 : got.rfind('\n', i ? i - 1 : 0) + 1, t = want.rfind('\n', i ? i - 1 : 0) == want.npos ? 0 : want.rfind('\n', i ? i - 1 : 0) + 1;
        printf("%s: WRONG at line %d\n  it said: %s\n  not:     %s\n", p.stem().string().c_str(), line, got.substr(s, 100).substr(0, got.substr(s).find('\n')).c_str(), want.substr(t, 100).substr(0, want.substr(t).find('\n')).c_str());
    }
    // And errors.txt: a program on a line, and then what's to be said about it.
    int others = 0;
    if (std::ifstream f(fs::path(argv[2]) / "errors.txt"); all && f) for (std::string p, w; std::getline(f, p) && std::getline(f, w); others++) {
        auto m = std::make_unique<Machine>();
        m->folder = argv[2]; m->files["TEST.PAS"] = p + "\n";
        m->go(image, uint64_t(10) * 36864000);
        std::string got = plain(m->said);
        while (!got.empty() && got.back() == '\n') got.pop_back();
        std::replace(got.begin(), got.end(), '\n', '|');
        if (got != w) { wrong++; printf("%s\n  it said: %s\n  not:     %s\n", p.c_str(), got.c_str(), w.c_str()); }
    }
    printf("%d lines from errors.txt, and %zu programs, %d wrong\n", others, l.size(), wrong);
    return wrong != 0;
}
