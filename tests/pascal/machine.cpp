// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Goes in the pretend ARM that tests/pascal.cpp is: compiles what it's given, runs it, and asks that for everything else.
#include "../../pocket5mx/pascal/runtime.h"
#include <cstdlib>
#include <cstring>

namespace {
struct Ask { uint32_t what, a, b, c, d; };
uint32_t ask(uint32_t what, const void* a = nullptr, uint32_t b = 0, const void* c = nullptr, uint32_t d = 0) {
    volatile Ask q = {what, uint32_t(uintptr_t(a)), b, uint32_t(uintptr_t(c)), d};
    *reinterpret_cast<volatile uint32_t*>(0xF0000000u) = uint32_t(uintptr_t(&q));
    return q.what;
}
bool file(const std::string& n, std::string& t) {
    const uint32_t size = ask(3, n.c_str());
    if (size == ~0u) return false;
    t.resize(size);
    ask(4, n.c_str(), 0, t.data(), size);
    return true;
}
struct Host : pascal::Host {
    const pascal::Program* p = nullptr;
    bool line(const pascal::Place& at) override {
        int l = 0;
        for (auto& x : p->lines) if (x.at <= at.at) l = x.line;
        std::string w, s;
        for (auto& v : pascal::look(*p, at, w)) s += (v.own ? " " : " ~") + v.name + "=" + v.value;
        s = "@" + std::to_string(l) + " " + w + ":" + s + "\n";
        ask(1, s.data(), uint32_t(s.size()));
        return true;
    }
    int key() override { return int(ask(2)); }
    bool pressed() override { return ask(9) != 0; }
    void said(const char* s, size_t n) override { ask(1, s, uint32_t(n)); }
    uint32_t thousandths() override { return ask(10); }
    void pause(uint32_t) override {}
    void sound(uint32_t) override {}
    Time time() override { return {2026, 12, 27, 0, 21, 5, 30, 12}; }
    bool read(const std::string& n, std::string& t) override { return file(n, t); }
    bool write(const std::string& n, const std::string& t) override { return ask(5, n.c_str(), 0, t.data(), uint32_t(t.size())); }
    bool remove(const std::string& n) override { return ask(6, n.c_str()); }
    bool rename(const std::string& n, const std::string& t) override { return ask(7, n.c_str(), 0, t.c_str()); }
    bool folder(const std::string&, bool) override { return false; }
    bool list(const std::string& f, std::vector<Found>& l) override { if (!f.empty()) return false; char n[64]; for (uint32_t i = 0; ask(8, n, i); i++) { Found x; x.name = n; x.size = ask(3, n); x.when = 0x5D9BA8A5; l.push_back(x); } return true; }
};
}
extern "C" {
void* __dso_handle; void _init() {} void _fini() {}
int _write(int, char*, int) { return -1; } int _read(int, char*, int) { return -1; } int _close(int) { return -1; } int _fstat(int, void*) { return -1; } int _isatty(int) { return 0; } int _lseek(int, int, int) { return -1; } int _kill(int, int) { return -1; } int _getpid() { return 1; } void _exit(int) { for (;;) {} }
extern char end[];
void* _sbrk(int n) { static char* at = end; char* p = at; at += n; return p; }
void pascalFlush() {}
void pascalBetween(uint32_t, uint32_t) {}
}
int main() {
    static Host h;
    std::string source, name = "TEST.PAS";
    file(name, source);
    static pascal::Program p; pascal::Mistake w;
    const bool fine = pascal::compile(name, source, p, w, [](void*, const std::string& n, std::string& t) { return file(n, t); }, nullptr, source.compare(0, 7, "{watch}") == 0);
    h.p = &p;
    ask(12);                                         // compiling's over
    if (!fine) {
        const std::string s = "MISTAKE " + w.file + " " + std::to_string(w.line) + ":" + std::to_string(w.column) + " " + w.why + "\n";
        ask(1, s.data(), uint32_t(s.size()));
        ask(11);
    }
    { const std::string s = std::to_string(p.code.size() * 4) + " " + std::to_string(p.data.size()) + " " + std::to_string(p.below); ask(13, s.c_str()); }
    ask(14, p.code.data(), uint32_t(p.code.size() * 4));
    const pascal::Ending e = pascal::run(p, {"TEST", "one", "two"}, "", h, 1 << 20);
    std::string s;
    if (h.canvas) { uint32_t k = 2166136261u; for (uint8_t d : h.canvas->dots) k = (k ^ d) * 16777619u; s = "DRAWN " + std::to_string(k) + "\n"; ask(1, s.data(), uint32_t(s.size())); s.clear(); ask(15, h.canvas->dots); }
    if (e.left) s = "LEFT\n"; else if (!e.why.empty()) s = "STOPPED " + e.file + " " + std::to_string(e.line) + " " + std::to_string(e.code) + " " + e.why + "\n"; else if (e.code) s = "CODE " + std::to_string(e.code) + "\n";
    ask(1, s.data(), uint32_t(s.size()));
    ask(11);
}
