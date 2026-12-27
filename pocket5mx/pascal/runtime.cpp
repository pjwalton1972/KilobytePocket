// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "runtime.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

using std::string;

extern "C" {
int pascalEnter(uint32_t code, uint32_t data, uint32_t stack);
[[noreturn]] void pascalLeave(uint32_t where);
extern uint32_t pascalOurs, pascalWhere, pascalFrame;
void pascalFlush();                                  // some instructions have just been written
void pascalBetween(uint32_t from, uint32_t to);      // while they're running, this is where they are
[[noreturn]] void x_stop(int n, uint32_t where);
#define FAR(x) void x_##x();
FAR(checkIO) FAR(realDivide) FAR(realTrunc) FAR(realRound) FAR(writeString) FAR(writeInt) FAR(writeChar) FAR(writeBool) FAR(writeReal) FAR(writeLine) FAR(writeRecord)
FAR(readString) FAR(readInt) FAR(readChar) FAR(readReal) FAR(readLine) FAR(readRecord) FAR(getMem) FAR(freeMem) FAR(strReal) FAR(valReal) FAR(call) FAR(line)
#undef FAR
}

namespace pascal {
namespace {
constexpr uint32_t MARGIN = 2048;                    // of its stack, for what's done on it: sums and strings
enum Call {
#define R(x) c_##x,
#include "calls.inc"
#undef R
    CALLS
};

struct File {
    string name, text;
    size_t at = 0;
    bool open = false, in = false, out = false, changed = false;
    enum { DISK, SCREEN, NOWHERE } where = DISK;
};
// What there is of a file in the program's own memory.
struct Handle { uint32_t mark; uint32_t index; uint32_t size; uint8_t kind, spare[3]; uint8_t window[4]; char name[80]; };
constexpr uint32_t MARK = 0x4B425046;

struct Block { uint32_t size, before; };             // of memory: the lowest bit of its size says whether it's in use. before: the size of the one under it
struct Free : Block { Free *next, *last; };

class Machine {
public:
    const Program& p;
    Host& h;
    Ending end;
    std::vector<string> words;
    string folder;                                   // that it's in, with no / at either end
    std::vector<std::unique_ptr<File>> files;
    uint8_t *data = nullptr, *heap = nullptr, *top = nullptr, *limit = nullptr;
    uint32_t lastSize = 0;
    Free* free_ = nullptr;
    int16_t *ioResult, *exitCode; int32_t* seed; uint32_t *exitProc, *errorAddr, *heapError; uint8_t* fileMode;
    uint8_t* attr = nullptr; int16_t* dosError = nullptr; uint16_t *windMin = nullptr, *windMax = nullptr;
    string typed; size_t typedAt = 0;                // the line that's been typed in
    bool ended = false, typedEnd = false;
    int wait = -1;                                   // the second half of a key
    uint32_t outer = 0;
    int graphResult = 0;
    std::vector<Host::Found> found; string pattern; size_t foundAt = 0; int wanted = 0;

    Machine(const Program& q, Host& o) : p(q), h(o) {}
    void* known(const char* n) { for (auto& k : p.known) if (k.first == n) return data + k.second; return nullptr; }

    [[noreturn]] void leave() { if (!outer) outer = pascalOurs; pascalLeave(outer); }
    void breathe() { h.breathe(); if (h.leaving()) { end.left = true; leave(); } }

    [[noreturn]] void stop(int n) {
        if (!outer) outer = pascalOurs;
        if (n >= 0 && end.why.empty()) {
            const uint32_t code = uint32_t(uintptr_t(p.code.data()));
            end.why = meaning(n);
            end.code = n;
            *exitCode = int16_t(n);
            if (errorAddr) *errorAddr = pascalWhere;
            if (pascalWhere - code <= p.code.size() * 4) {
                const uint32_t at = (pascalWhere - code) / 4 - 1;
                end.at = at;
                auto i = std::upper_bound(p.lines.begin(), p.lines.end(), at, [](uint32_t a, const Program::Line& l) { return a < l.at; });
                if (i != p.lines.begin()) { --i; end.line = i->line; if (i->file < p.files.size()) end.file = p.files[i->file]; }
            }
        }
        finish();
    }
    // Whatever's been asked to be done at the end, and then it is the end.
    [[noreturn]] void finish() {
        if (!outer) outer = pascalOurs;
        if (const uint32_t proc = *exitProc) {
            *exitProc = 0;
            const uint32_t depth = uint32_t(uintptr_t(limit)) - MARGIN + 0;
            (void)depth;
            pascalEnter(proc, uint32_t(uintptr_t(data)), stackTop());
            finish();
        }
        if (end.why.empty()) end.code = uint16_t(*exitCode);
        leave();
    }
    uint32_t stackTop() const { return uint32_t(uintptr_t(limit)) - MARGIN + ((p.stack + MARGIN) & ~7u); }

    // ------------------------------------------------ memory

    void push(Free* f) { f->last = nullptr; f->next = free_; if (free_) free_->last = f; free_ = f; }
    void unlink(Free* f) { if (f->last) f->last->next = f->next; else free_ = f->next; if (f->next) f->next->last = f->last; }
    static uint8_t* after(Block* b) { return reinterpret_cast<uint8_t*>(b) + (b->size & ~7u); }
    uint8_t* highest = nullptr;

    void* get(uint32_t n) {
        if (n > 0x1000000) n = 0x1000000;
        const uint32_t size = std::max<uint32_t>((n + 7) & ~7u, 8) + 8;
        for (Free* f = free_; f; f = f->next) if (f->size >= size) {
            unlink(f);
            const uint32_t rest = f->size - size;
            if (rest >= sizeof(Free)) {
                f->size = size;
                Free* r = reinterpret_cast<Free*>(after(f));
                r->size = rest; r->before = size;
                reinterpret_cast<Block*>(after(r))->before = rest;         // (there's always something above one that's free)
                push(r);
            }
            f->size |= 1;
            return f + 0 == nullptr ? nullptr : reinterpret_cast<uint8_t*>(f) + 8;
        }
        if (uint32_t(highest - top) < size + 8) return nullptr;
        Block* b = reinterpret_cast<Block*>(top);
        b->size = size | 1; b->before = lastSize;
        lastSize = size; top += size;
        return b + 1;
    }
    bool valid(Block* b) const { const uint8_t* q = reinterpret_cast<uint8_t*>(b); return !(uintptr_t(q) & 7) && q >= heap && q < top && b->size & 1 && (b->size & 6) == 0 && (b->size & ~7u) >= 16 && (b->size & ~7u) <= uint32_t(top - q); }
    bool give(void* at) {
        Block* b = static_cast<Block*>(at) - 1;
        if (!valid(b)) return false;
        b->size &= ~1u;
        if (after(b) < top) { Free* n = reinterpret_cast<Free*>(after(b)); if (!(n->size & 1)) { unlink(n); b->size += n->size; } }
        if (b->before) { Free* q = reinterpret_cast<Free*>(reinterpret_cast<uint8_t*>(b) - b->before); if (!(q->size & 1)) { unlink(q); q->size += b->size; b = q; } }
        if (after(b) >= top) { top = reinterpret_cast<uint8_t*>(b); lastSize = b->before; }
        else { reinterpret_cast<Block*>(after(b))->before = b->size; push(static_cast<Free*>(b)); }
        return true;
    }
    void release(uint8_t* to) {
        if (to < heap || to > top) return;
        free_ = nullptr;
        uint32_t before = 0;
        uint8_t* a = heap;
        while (a < to) {
            Block* b = reinterpret_cast<Block*>(a);
            const uint32_t n = b->size & ~7u;
            if (n < 16 || n > uint32_t(top - a)) break;                    // it's been spoilt
            if (a + n > to) { if (!(b->size & 1)) break; }                 // one that's free, with where it's to go back to in its middle
            a += n; before = n;
            if (!(b->size & 1) && a < to) push(static_cast<Free*>(b));
            else if (!(b->size & 1)) { a -= n; before = b->before; break; }
        }
        top = a; lastSize = before;
    }
    uint32_t biggest() const { uint32_t n = uint32_t(highest - top); n = n < 24 ? 0 : (n - 16) & ~7u; for (Free* f = free_; f; f = f->next) n = std::max(n, f->size - 8); return n; }
    uint32_t available() const { uint32_t n = uint32_t(highest - top); n = n < 24 ? 0 : (n - 16) & ~7u; for (Free* f = free_; f; f = f->next) n += f->size - 8; return n; }

    // ------------------------------------------------ files

    bool wrong(int n) { if (!*ioResult) *ioResult = int16_t(n); return false; }
    static Handle& handle(void* f) { return *static_cast<Handle*>(f); }
    File* fileOf(void* f) { Handle& k = handle(f); if (k.mark != MARK) { wrong(102); return nullptr; } return k.index < files.size() ? files[k.index].get() : nullptr; }
    File* opened(void* f) { if (*ioResult) return nullptr; File* x = fileOf(f); if (!x) return nullptr; if (!x->open) { wrong(103); return nullptr; } return x; }

    static string text(const uint8_t* s) { return {reinterpret_cast<const char*>(s + 1), size_t(*s)}; }
    static void give(uint8_t* d, const string& s, size_t most = 255) { const size_t n = std::min(s.size(), most); *d = uint8_t(n); memcpy(d + 1, s.data(), n); }
    static string upper(string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }
    // From the top of the card, whichever way it was said.
    string path(string n) const {
        while (!n.empty() && uint8_t(n.back()) <= ' ') n.pop_back();
        size_t i = 0;
        while (i < n.size() && uint8_t(n[i]) <= ' ') i++;
        n.erase(0, i);
        if (n.size() > 1 && n[1] == ':') n.erase(0, 2);
        for (char& c : n) if (c == '\\') c = '/';
        string s = !n.empty() && n[0] == '/' ? "" : folder;
        for (size_t a = 0; a <= n.size();) {
            size_t b = std::min(n.find('/', a), n.size());
            const string part = n.substr(a, b - a);
            if (part == "..") { const size_t c = s.rfind('/'); s.resize(c == s.npos ? 0 : c); }
            else if (!part.empty() && part != ".") s += (s.empty() ? "" : "/") + part;
            a = b + 1;
        }
        return s;
    }

    void assign(void* f, const string& n) {
        Handle& k = handle(f);
        if (k.mark == MARK && k.index < files.size() && files[k.index] && files[k.index]->open && string(k.name) != "") close(f);
        k.mark = MARK;
        // One that isn't being used can be this one.
        uint32_t i = 0;
        while (i < files.size() && files[i]) i++;
        if (k.index < files.size() && files[k.index] && files[k.index].get() == owned(f)) i = k.index;
        if (i == files.size()) files.emplace_back();
        files[i] = std::make_unique<File>();
        k.index = i;
        const string u = upper(n);
        files[i]->where = n.empty() || u == "CON" || u == "CON:" ? File::SCREEN : u == "NUL" || u == "NUL:" ? File::NOWHERE : File::DISK;
        files[i]->name = files[i]->where == File::DISK ? path(n) : "";
        snprintf(k.name, sizeof k.name, "%s", n.c_str());
        owner.resize(files.size()); owner[i] = f;
    }
    std::vector<void*> owner;                        // which of the program's variables each belongs to
    File* owned(void* f) { for (size_t i = 0; i < owner.size(); i++) if (owner[i] == f && files[i]) return files[i].get(); return nullptr; }

    void keep(File& f) { if (f.changed && f.where == File::DISK) { if (!h.write(f.name, f.text)) wrong(101); else f.changed = false; } }
    void open(void* f, int size, int kind, char how) {
        if (*ioResult) return;
        File* x = fileOf(f);
        if (!x) { wrong(102); return; }
        if (x->open) { keep(*x); x->open = false; }
        Handle& k = handle(f);
        k.size = uint32_t(size ? size : 1); k.kind = uint8_t(kind);
        x->at = 0; x->changed = false;
        if (x->where == File::DISK) {
            if (how == 'w') { x->text.clear(); x->changed = true; if (!h.write(x->name, "")) { wrong(3); return; } }
            else if (!h.read(x->name, x->text)) { wrong(2); return; }
        } else x->text.clear();
        x->open = true;
        x->in = how == 'r' || kind != 0; x->out = how != 'r' || kind != 0;
        if (how == 'a') { while (!x->text.empty() && x->text.back() == 0x1A) x->text.pop_back(); }
    }
    void close(void* f) { File* x = opened(f); if (!x) return; keep(*x); x->open = false; x->text = string(); }
    void closeAll() { for (auto& f : files) if (f && f->open) { *ioResult = 0; keep(*f); } }

    // To a text file: true if that's where it can go.
    File* writing(void* f) { File* x = opened(f); if (x && !x->out) { wrong(105); return nullptr; } return x; }
    File* reading(void* f) { File* x = opened(f); if (x && !x->in) { wrong(104); return nullptr; } return x; }

    void put(void* f, const char* s, size_t n, int width) {
        File* x = writing(f);
        if (!x) return;
        const size_t before = width > int(n) ? size_t(width) - n : 0;
        if (x->where == File::NOWHERE) return;
        if (x->where == File::SCREEN) {
            if (attr) h.screen.attr = *attr;
            for (size_t i = 0; i < before; i++) h.screen.put(' ');
            for (size_t i = 0; i < n; i++) h.screen.put(uint8_t(s[i]));
            if (before) { const string b(before, ' '); h.said(b.data(), before); }
            h.said(s, n);
            if (h.screen.rang) { h.screen.rang = false; h.sound(800); h.pause(120); h.sound(0); }
            breathe();
            return;
        }
        x->text.append(before, ' '); x->text.append(s, n);
        x->changed = true;
    }

    // ---- typing

    int key() {
        if (wait >= 0) { const int c = wait; wait = -1; return c; }
        const int c = h.key();
        if (c < 0) { end.left = true; leave(); }
        return c;
    }
    void line() {                                    // gets one from the keyboard
        typed.clear(); typedAt = 0;
        if (attr) h.screen.attr = *attr;
        auto say = [&](const char* s, size_t n) { for (size_t i = 0; i < n; i++) h.screen.put(uint8_t(s[i])); h.said(s, n); };
        for (;;) {
            const int c = key();
            if (c == 0) { key(); continue; }
            if (c == 13) { say("\r\n", 2); typed += "\r\n"; return; }
            if (c == 26) { typedEnd = true; say("\r\n", 2); return; }
            if (c == 8 || c == 127) { if (!typed.empty()) { typed.pop_back(); back(); } continue; }
            if (c == 27) { while (!typed.empty()) { typed.pop_back(); back(); } continue; }
            if (c < 32 || typed.size() >= 250) continue;
            const char b = char(c);
            typed += b; say(&b, 1);
        }
    }
    void back() {
        Console& s = h.screen;
        if (s.x > s.x0) s.x--; else if (s.y > s.y0) { s.y--; s.x = s.x1; }
        s.letter[s.y][s.x] = ' '; s.changed |= 1u << s.y;
    }
    // The next character of a text file, or -1 at its end.
    int peek(File& f) {
        if (f.where == File::SCREEN) { while (typedAt >= typed.size()) { if (typedEnd) return -1; line(); } return uint8_t(typed[typedAt]); }
        if (f.at >= f.text.size() || f.text[f.at] == 0x1A) return -1;
        return uint8_t(f.text[f.at]);
    }
    void skip(File& f) { if (f.where == File::SCREEN) typedAt++; else f.at++; }
    string word(File& f) {
        int c;
        while ((c = peek(f)) >= 0 && c <= ' ') skip(f);
        string s;
        while ((c = peek(f)) > ' ' && s.size() < 255) { s += char(c); skip(f); }
        return s;
    }
    bool eof(void* f) {
        File* x = opened(f);
        if (!x) return true;
        if (handle(f).kind) return x->at >= x->text.size();
        if (x->where == File::SCREEN) return typedEnd && typedAt >= typed.size();
        return peek(*x) < 0;
    }
};
Machine* m = nullptr;

// ------------------------------------------------ numbers and text

// The end of it, as a number with nothing else around it: 0 if it's all right, or which character isn't.
int whole(const char* s, int n, int32_t& v) {
    int i = 0;
    while (i < n && s[i] == ' ') i++;
    bool minus = false;
    if (i < n && (s[i] == '-' || s[i] == '+')) minus = s[i++] == '-';
    int64_t t = 0;
    const bool hex = i < n && s[i] == '$';
    if (hex) i++;
    const int first = i;
    v = 0;
    for (; i < n; i++) {
        const int c = s[i], d = c >= '0' && c <= '9' ? c - '0' : hex && (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 99;
        if (d >= (hex ? 16 : 10)) return i + 1;
        t = t * (hex ? 16 : 10) + d;
        if (t > (hex ? 0xFFFFFFFFLL : 2147483647LL + minus)) return i + 1;
    }
    if (i == first) return i + 1;
    v = int32_t(minus ? -t : t);
    return 0;
}
int realOf(const char* s, int n, double& v) {
    int i = 0;
    while (i < n && s[i] == ' ') i++;
    const int from = i;
    if (i < n && (s[i] == '-' || s[i] == '+')) i++;
    int digits = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') i++, digits++;
    if (i < n && s[i] == '.') { i++; while (i < n && s[i] >= '0' && s[i] <= '9') i++, digits++; }
    v = 0;
    if (!digits) return i + 1;
    if (i < n && (s[i] | 32) == 'e') { i++; if (i < n && (s[i] == '-' || s[i] == '+')) i++; const int d = i; while (i < n && s[i] >= '0' && s[i] <= '9') i++; if (i == d) return i + 1; }
    if (i < n) return i + 1;
    char b[260];
    memcpy(b, s + from, size_t(n - from)); b[n - from] = 0;
    v = strtod(b, nullptr);
    return std::isfinite(v) ? 0 : n;
}
int shown(char* b, double v, int width, int places) {      // b: 400 long
    if (std::isnan(v)) return snprintf(b, 400, "NAN");
    if (std::isinf(v)) return snprintf(b, 400, v < 0 ? "-INF" : "INF");
    // Something that's exactly half way goes up, as it always did in Pascal.
    if (places >= 0 && places < 16) { double t = std::fabs(v); for (int i = 0; i < places; i++) t *= 10; if (t < 4e15 && t - std::floor(t) == 0.5) v = std::nextafter(v, v < 0 ? -INFINITY : INFINITY); }
    if (places >= 0) { const int n = snprintf(b, 400, "%.*f", std::min(places, 30), v); if (n > 0 && b[0] == '-') { bool none = true; for (int i = 1; i < n; i++) if (b[i] != '0' && b[i] != '.') none = false; if (none) { memmove(b, b + 1, size_t(n)); return n - 1; } } return n; }
    const int digits = std::clamp((width ? width : 17) - 7, 1, 10);
    char t[60];
    snprintf(t, sizeof t, "%.*E", digits, std::fabs(v));
    return snprintf(b, 400, "%s%s", v < 0 ? "-" : " ", t);
}
}

const char* meaning(int n) {
    switch (n) {
        case 2: return "The file isn't there";
        case 3: return "The folder isn't there";
        case 5: return "This can't be done to that file";
        case 100: return "There's no more to read in the file";
        case 101: return "The file couldn't be written";
        case 102: return "The file has no name yet: it needs Assign";
        case 103: return "The file isn't open";
        case 104: return "The file isn't open for reading";
        case 105: return "The file isn't open for writing";
        case 106: return "That isn't a number";
        case 200: return "It divided by nothing";
        case 201: return "Something was outside its range, or outside an array";
        case 202: return "Its stack is full: a procedure may be calling itself for ever";
        case 203: return "There's no memory left for it";
        case 204: return "A pointer isn't pointing at anything";
        case 205: return "A number got too big";
        case 207: return "This sum has no answer";
        case 210: return "This object was never set up by its constructor";
        default: return "The program stopped itself with an error";
    }
}

// ------------------------------------------------ what the program calls

// It's been asked to stop, in the middle of something of its own.
extern "C" [[noreturn]] void pascalStopped() { m->end.left = true; m->leave(); }

extern "C" {
static int p_divide(int a, int b) { return b == -1 ? int(0u - unsigned(a)) : a / b; }
static int p_modulo(int a, int b) { return b == -1 ? 0 : a % b; }
[[noreturn]] void p_stop(int n) { m->stop(n); }
void p_checkIO() { if (const int n = *m->ioResult) { *m->ioResult = 0; m->stop(n); } }

static double p_realAdd(double a, double b) { return a + b; }
static double p_realSubtract(double a, double b) { return a - b; }
static double p_realMultiply(double a, double b) { return a * b; }
double p_realDivide(double a, double b) { if (b == 0) m->stop(200); return a / b; }
static int p_realCompare(double a, double b) { return a < b ? -1 : a > b; }
static double p_realFromInt(int a) { return a; }
static double p_realFromSingle(float a) { return a; }
static float p_realToSingle(double a) { return float(a); }
int p_realTrunc(double a) { if (!(std::fabs(a) < 2147483648.0)) m->stop(207); return int(a); }
int p_realRound(double a) { const double r = a < 0 ? a - 0.5 : a + 0.5; if (!(std::fabs(r) < 2147483648.0)) m->stop(207); return int(r); }

static void p_copyBytes(uint8_t* d, const uint8_t* s, uint32_t n) { memmove(d, s, n); }
static void p_stringCopy(uint8_t* d, const uint8_t* s, uint32_t most) { const uint32_t n = std::min<uint32_t>(*s, most); memmove(d + 1, s + 1, n); *d = uint8_t(n); }
static void p_stringAdd(uint8_t* d, const uint8_t* s, uint32_t most) { const uint32_t was = *d, n = std::min<uint32_t>(*s, most - std::min(was, most)); memmove(d + 1 + was, s + 1, n); *d = uint8_t(was + n); }
static void p_stringAddChar(uint8_t* d, uint32_t c) { const uint32_t n = *d; if (n < 255) { d[n + 1] = uint8_t(c); *d = uint8_t(n + 1); } }
static int p_stringCompare(const uint8_t* a, const uint8_t* b) {
    const int n = *a, k = *b, e = n < k ? n : k;
    for (int i = 1; i <= e; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return n < k ? -1 : n > k;
}
static void p_stringOfArray(uint8_t* d, const uint8_t* s, uint32_t n) { n = std::min<uint32_t>(n, 255); memmove(d + 1, s, n); *d = uint8_t(n); }

static void p_setUnion(uint32_t* d, const uint32_t* a, const uint32_t* b) { for (int i = 0; i < 8; i++) d[i] = a[i] | b[i]; }
static void p_setDifference(uint32_t* d, const uint32_t* a, const uint32_t* b) { for (int i = 0; i < 8; i++) d[i] = a[i] & ~b[i]; }
static void p_setMeet(uint32_t* d, const uint32_t* a, const uint32_t* b) { for (int i = 0; i < 8; i++) d[i] = a[i] & b[i]; }
static int p_setEqual(const uint32_t* a, const uint32_t* b) { for (int i = 0; i < 8; i++) if (a[i] != b[i]) return 0; return 1; }
static int p_setWithin(const uint32_t* a, const uint32_t* b) { for (int i = 0; i < 8; i++) if (a[i] & ~b[i]) return 0; return 1; }
static void p_setAdd(uint32_t* d, int lo, int hi) { for (int i = std::max(lo, 0); i <= hi && i < 256; i++) d[i >> 5] |= 1u << (i & 31); }
static void p_setOfWord(uint32_t* d, uint32_t v) { d[0] = v; for (int i = 1; i < 8; i++) d[i] = 0; }

void p_writeString(void* f, const uint8_t* s, int width) { m->put(f, reinterpret_cast<const char*>(s + 1), *s, width); }
void p_writeInt(void* f, int v, int width) { char b[16]; m->put(f, b, size_t(snprintf(b, sizeof b, "%d", v)), width); }
void p_writeChar(void* f, int c, int width) { const char b = char(c); m->put(f, &b, 1, width); }
void p_writeBool(void* f, int v, int width) { m->put(f, v ? "TRUE" : "FALSE", v ? 4 : 5, width); }
void p_writeReal(void* f, int width, double v, int places) { char b[400]; m->put(f, b, size_t(shown(b, v, width, places)), width); }
void p_writeLine(void* f) { m->put(f, "\r\n", 2, 0); }
void p_writeRecord(void* f, const char* r) {
    File* x = m->opened(f);
    if (!x) return;
    const uint32_t n = Machine::handle(f).size;
    if (x->at > x->text.size()) x->text.resize(x->at);
    x->text.replace(x->at, std::min<size_t>(n, x->text.size() - x->at), r, n);
    x->at += n; x->changed = true;
}
void p_readRecord(void* f, char* r) {
    File* x = m->opened(f);
    if (!x) return;
    const uint32_t n = Machine::handle(f).size;
    if (x->at + n > x->text.size()) { m->wrong(100); return; }
    memcpy(r, x->text.data() + x->at, n); x->at += n;
}
void p_readString(void* f, uint8_t* d, uint32_t most) {
    *d = 0;
    File* x = m->reading(f);
    if (!x) return;
    int c;
    uint32_t n = 0;
    while (n < most && (c = m->peek(*x)) >= 0 && c != 13 && c != 10) { d[++n] = uint8_t(c); m->skip(*x); }
    *d = uint8_t(n);
}
int p_readInt(void* f) {
    File* x = m->reading(f);
    if (!x) return 0;
    const string s = m->word(*x);
    int32_t v = 0;
    if (!s.empty() && whole(s.data(), int(s.size()), v)) { m->wrong(106); return 0; }
    return v;
}
int p_readChar(void* f) { File* x = m->reading(f); if (!x) return 0; const int c = m->peek(*x); if (c < 0) return 26; m->skip(*x); return c; }
double p_readReal(void* f) {
    File* x = m->reading(f);
    if (!x) return 0;
    const string s = m->word(*x);
    double v = 0;
    if (!s.empty() && realOf(s.data(), int(s.size()), v)) { m->wrong(106); return 0; }
    return v;
}
void p_readLine(void* f) {
    File* x = m->reading(f);
    if (!x) return;
    int c;
    while ((c = m->peek(*x)) >= 0) { m->skip(*x); if (c == 10) return; if (c == 13) { if (x->where == File::SCREEN ? m->typedAt < m->typed.size() && m->typed[m->typedAt] == 10 : m->peek(*x) == 10) m->skip(*x); return; } }
}

void* p_getMem(uint32_t n) { void* p = m->get(n); if (!p && !*m->heapError) m->stop(203); return p; }
void p_freeMem(void* p) { if (!p || !m->give(p)) m->stop(204); }

static void p_strInt(uint8_t* d, int most, int v, int width) {
    char b[12]; int n = 12;
    uint32_t u = v < 0 ? 0u - uint32_t(v) : uint32_t(v);
    do { b[--n] = char('0' + u % 10); u /= 10; } while (u);
    if (v < 0) b[--n] = '-';
    const int have = 12 - n;
    int at = 0;
    for (int i = have; i < width && at < most; i++) d[++at] = ' ';
    for (int i = n; i < 12 && at < most; i++) d[++at] = uint8_t(b[i]);
    *d = uint8_t(at);
}
void p_strReal(uint8_t* d, int most, double v, int width, int places) { char b[400]; const int n = shown(b, v, width, places); string s(b, size_t(n)); if (width > n) s.insert(0, size_t(std::min(width, 255) - std::min(n, 255)), ' '); Machine::give(d, s, size_t(most)); }
static int p_valInt(const uint8_t* s, int* code) { int32_t v; *code = whole(reinterpret_cast<const char*>(s + 1), *s, v); return v; }
double p_valReal(const uint8_t* s, int* code) { double v; *code = realOf(reinterpret_cast<const char*>(s + 1), *s, v); return v; }
uint64_t p_call(uint32_t n, uint8_t* a);
void p_line() { if (!m->h.line({(pascalWhere - uint32_t(uintptr_t(m->p.code.data()))) / 4 - 1, pascalFrame, uint32_t(uintptr_t(m->data)), uint32_t(uintptr_t(m->limit)), uint32_t(uintptr_t(m->highest))})) { m->end.left = true; m->leave(); } }
}

// ------------------------------------------------ the units

namespace {
bool matches(const char* p, const char* s) {         // DOS's way, with * and ?
    for (; *p; p++, s++) {
        if (*p == '*') { while (*p == '*') p++; if (!*p) return true; for (; *s; s++) if (matches(p, s)) return true; return matches(p, s); }
        if (*p == '?') { if (!*s) return matches(p + 1, s); continue; }
        if (*p != *s) return false;
    }
    return !*s;
}
bool like(const string& pattern, const string& name) {
    if (pattern == "*.*" || pattern == "*") return true;
    if (matches(pattern.c_str(), name.c_str())) return true;
    // FRED.* is FRED too.
    return name.find('.') == name.npos && matches(pattern.c_str(), (name + ".").c_str());
}
constexpr uint32_t DAYS_TO[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

struct Search { uint8_t fill[32]; uint8_t attr; int32_t time, size; uint8_t name[13]; };
struct When { uint16_t v[6]; };

void nextFound(Search* s) {
    for (; m->foundAt < m->found.size(); m->foundAt++) {
        const auto& e = m->found[m->foundAt];
        if (e.folder && !(m->wanted & 16)) continue;
        const string n = Machine::upper(e.name);
        if (n.size() > 12 || !like(m->pattern, n)) continue;
        s->attr = e.folder ? 16 : 32; s->time = int32_t(e.when); s->size = int32_t(e.folder ? 0 : e.size);
        Machine::give(s->name, n, 12);
        m->foundAt++;
        *m->dosError = 0;
        return;
    }
    *m->dosError = 18;
}
void windowIs() { Console& c = m->h.screen; if (m->windMin) { *m->windMin = uint16_t(c.x0 | c.y0 << 8); *m->windMax = uint16_t(c.x1 | c.y1 << 8); } }
}

// ---- Graph

static uint64_t graph(uint32_t n, uint32_t* a) {
    Machine& t = *m;
    Host& h = t.h;
    auto p = [&](int i) { return reinterpret_cast<uint8_t*>(uintptr_t(a[i])); };
    auto v = [&](int i) { return int(int16_t(a[i])); };
    auto u = [&](int i) { return int(uint16_t(a[i])); };
    auto words = [&](int i, std::initializer_list<int> l) { uint8_t* q = p(i); for (int w : l) { const uint16_t x = uint16_t(w); memcpy(q, &x, 2); q += 2; } };
    static const char* const WHY[] = {"No error", "Graphics haven't been started", "There's nothing to draw on", "The driver isn't there", "That isn't a driver", "There isn't enough memory", "There isn't enough memory to look", "There isn't enough memory to fill", "The font isn't there", "There isn't enough memory for the font", "There's no such mode", "Something's wrong"};
    // These can be done at any time.
    switch (n) {
        case 200: h.canvas.reset(new (std::nothrow) Canvas); t.graphResult = h.canvas ? 0 : -5; words(2, {9}); words(1, {2}); t.breathe(); return 0;
        case 201: case 207: h.canvas.reset(); h.screen.changed = ~0u; t.breathe(); return 0;
        case 202: { const int r = t.graphResult; t.graphResult = 0; return uint32_t(r); }
        case 203: Machine::give(p(1), WHY[std::clamp(-v(0), 0, 11)]); return 0;
        case 204: words(1, {9}); words(0, {2}); return 0;
        case 205: return 2;
        case 209: return Canvas::W - 1;
        case 210: return Canvas::H - 1;
        case 211: return 15;
        case 267: words(1, {10000}); words(0, {10000}); return 0;
        case 268: return 0;
        case 269: Machine::give(p(0), "POCKET"); return 0;
        case 270: Machine::give(p(1), "640 x 240 POCKET"); return 0;
        case 271: return 2;
        case 272: words(1, {0}); words(0, {2}); return 0;
        case 273: case 274: return 9;
        case 264: { const uint32_t s = Canvas::imageSize(v(3), v(2), v(1), v(0)); return s > 65535 ? 0 : s; }
    }
    if (n == 206 && !h.canvas) { h.canvas.reset(new (std::nothrow) Canvas); return 0; }
    if (!h.canvas) { t.graphResult = -1; return 0; }
    Canvas& c = *h.canvas;
    switch (n) {
        case 206: c.reset(); break;
        case 208: { const int f = c.from, e = c.to; auto keep = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[sizeof c.dots]); if (keep) memcpy(keep.get(), c.dots, sizeof c.dots); c.reset(); if (keep) { memcpy(c.dots, keep.get(), sizeof c.dots); c.from = f; c.to = e; } break; }
        case 212: return uint32_t(c.x);
        case 213: return uint32_t(c.y);
        case 214: c.clear(); break;
        case 215: { const int f = c.fill; const uint8_t i = c.fillInk; uint8_t k[8]; memcpy(k, c.fillPattern, 8); c.setFill(1, c.back); c.bar(0, 0, c.vx1 - c.vx0, c.vy1 - c.vy0); c.setFill(f, i); memcpy(c.fillPattern, k, 8); c.x = c.y = 0; break; }
        case 216: { const int x0 = v(4), y0 = v(3), x1 = v(2), y1 = v(1); if (x0 < 0 || y0 < 0 || x1 < x0 || y1 < y0 || x1 >= Canvas::W || y1 >= Canvas::H) { t.graphResult = -11; return 0; } c.view(x0, y0, x1, y1, a[0] & 255); return 0; }
        case 217: words(0, {c.vx0, c.vy0, c.vx1, c.vy1}); p(0)[8] = c.clip; return 0;
        case 218: case 219: return 0;
        case 220: c.put(v(2), v(1), uint8_t(a[0] & 15)); break;
        case 221: return c.get(v(1), v(0));
        case 222: c.x = v(1); c.y = v(0); return 0;
        case 223: c.x += v(1); c.y += v(0); return 0;
        case 224: c.line(v(3), v(2), v(1), v(0)); break;
        case 225: c.line(c.x, c.y, v(1), v(0)); c.x = v(1); c.y = v(0); break;
        case 226: { const int x = c.x + v(1), y = c.y + v(0); c.line(c.x, c.y, x, y); c.x = x; c.y = y; break; }
        case 227: { static const uint16_t P[4] = {0xFFFF, 0xCCCC, 0xFC78, 0xF8F8}; c.style = u(2); c.pattern = c.style < 4 ? P[c.style] : uint16_t(a[1]); c.wide = u(0) >= 3 ? 3 : 1; return 0; }
        case 228: words(0, {c.style, c.pattern, c.wide}); return 0;
        case 229: c.exclusive = v(0) == 1; return 0;
        case 230: c.rectangle(v(3), v(2), v(1), v(0)); break;
        case 231: c.bar(v(3), v(2), v(1), v(0)); break;
        case 232: {
            const int x0 = v(5), y0 = v(4), x1 = v(3), y1 = v(2), d = u(1), k = d * 3 / 4;
            c.bar(x0, y0, x1, y1); c.rectangle(x0, y0, x1, y1);
            if (d) { c.line(x1, y1, x1 + d, y1 - k); c.line(x1 + d, y1 - k, x1 + d, y0 - k); if (a[0] & 255) { c.line(x0, y0, x0 + d, y0 - k); c.line(x0 + d, y0 - k, x1 + d, y0 - k); c.line(x1, y0, x1 + d, y0 - k); } }
            break;
        }
        case 233: case 234: c.polygon(reinterpret_cast<const int16_t*>(p(0)), u(1), n == 234); break;
        case 235: c.ellipse(v(2), v(1), 0, 360, u(0), u(0)); break;
        case 236: c.ellipse(v(4), v(3), u(2), u(1), u(0), u(0)); break;
        case 237: c.ellipse(v(5), v(4), u(3), u(2), u(1), u(0)); break;
        case 238: c.sector(v(3), v(2), 0, 360, u(1), u(0)); break;
        case 239: c.sector(v(4), v(3), u(2), u(1), u(0), u(0)); break;
        case 240: c.sector(v(5), v(4), u(3), u(2), u(1), u(0)); break;
        case 241: words(0, {c.arcAt.x, c.arcAt.y, c.arcAt.x0, c.arcAt.y0, c.arcAt.x1, c.arcAt.y1}); return 0;
        case 242: if (!c.flood(v(2), v(1), uint8_t(a[0] & 15))) t.graphResult = -7; break;
        case 243: if (u(1) > 12) t.graphResult = -11; else c.setFill(u(1), uint8_t(a[0] & 15)); return 0;
        case 244: c.setFill(12, uint8_t(a[0] & 15)); memcpy(c.fillPattern, p(1), 8); return 0;
        case 245: words(0, {c.fill, c.fillInk}); return 0;
        case 246: memcpy(p(0), c.fillPattern, 8); return 0;
        case 247: c.ink = uint8_t(a[0] & 15); return 0;
        case 248: return c.ink;
        case 249: {                                  // as a palette would have it: what's in the old one is in the new one
            const uint8_t w = c.back, k = uint8_t(a[0] & 15);
            if (w == k) return 0;
            for (uint8_t& d : c.dots) { if ((d & 15) == w) d = uint8_t((d & 240) | k); if (d >> 4 == w) d = uint8_t((d & 15) | k << 4); }
            c.back = k; c.from = 0; c.to = Canvas::H;
            break;
        }
        case 250: return c.back;
        case 251: case 252: case 255: return 0;
        case 253: p(0)[0] = 16; for (int i = 0; i < 16; i++) p(0)[i + 1] = uint8_t(i); return 0;
        case 254: return 16;
        case 256: c.text(c.x, c.y, Machine::text(p(0))); if (!c.upright && c.across == 0) c.x += c.wideText(Machine::text(p(0))); break;
        case 257: c.text(v(2), v(1), Machine::text(p(0))); break;
        case 258: c.font = u(2); c.upright = u(1); c.size = u(0) ? std::min(u(0), 10) : 4; return 0;
        case 259: c.across = u(1); c.down = u(0); return 0;
        case 260: words(0, {c.font, c.upright, c.size, c.across, c.down}); return 0;
        case 261: return 0;
        case 262: return uint32_t(c.wideText(Machine::text(p(0))));
        case 263: return uint32_t(c.tallText());
        case 265: c.take(v(4), v(3), v(2), v(1), p(0)); return 0;
        case 266: c.give(v(3), v(2), p(1), u(0)); break;
        default: return 0;
    }
    t.breathe();
    return 0;
}

// What it was given last is first: a[0] is that. Something that isn't simple is where it is, and a real takes up two.
extern "C" uint64_t p_call(uint32_t n, uint8_t* b) {
    Machine& t = *m;
    Host& h = t.h;
    Console& c = h.screen;
    uint32_t* const a = reinterpret_cast<uint32_t*>(b);
    auto p = [&](int i) { return reinterpret_cast<uint8_t*>(uintptr_t(a[i])); };
    auto s = [&](int i) { return Machine::text(p(i)); };
    auto word = [&](int i) { return uint32_t(uint16_t(a[i])); };
    auto number = [&](int i) { return int(int16_t(a[i])); };
    auto real = [&] { double v; memcpy(&v, b, 8); return v; };
    auto back = [](double v) { uint64_t r; if (!std::isfinite(v)) m->stop(205); memcpy(&r, &v, 8); return r; };
    auto random = [&] { *t.seed = int32_t(uint32_t(*t.seed) * 134775813u + 1); return uint32_t(*t.seed); };
    auto done = [&](bool fine, int why) { if (!fine) t.wrong(why); };
    if (t.attr) c.attr = *t.attr;
    switch (n) {
        // ---- System
        case 0: t.assign(p(1), s(0)); return 0;
        case 1: t.open(p(2), int(word(1)), int(a[0] & 255), 'r'); return 0;
        case 2: t.open(p(2), int(word(1)), int(a[0] & 255), 'w'); return 0;
        case 3: t.open(p(0), 128, 0, 'a'); return 0;
        case 4: t.close(p(0)); return 0;
        case 5: if (File* f = t.opened(p(0))) t.keep(*f); return 0;
        case 6: case 7: {
            if (*t.ioResult) return 0;
            File* f = t.fileOf(p(n == 6 ? 0 : 1));
            if (!f) return 0;
            if (n == 6) { done(h.remove(f->name), 2); return 0; }
            const string to = t.path(s(0));
            if (h.rename(f->name, to)) f->name = to; else t.wrong(2);
            return 0;
        }
        case 8: return t.eof(p(0));
        case 9: { File* f = t.reading(p(0)); if (!f) return 1; if (f->where == File::SCREEN && t.typedAt >= t.typed.size()) return t.typedEnd; const int k = t.peek(*f); return k < 0 || k == 13 || k == 10; }
        case 10: case 11: {
            File* f = t.reading(p(0));
            if (!f) return 1;
            int k;
            while ((k = t.peek(*f)) == ' ' || k == 9 || (n == 10 && (k == 13 || k == 10))) t.skip(*f);
            return k < 0 || (n == 11 && (k == 13 || k == 10));
        }
        case 12: if (File* f = t.opened(p(1))) { const int64_t to = int64_t(int32_t(a[0])) * Machine::handle(p(1)).size; if (to < 0) t.wrong(100); else f->at = size_t(to); } return 0;
        case 13: { File* f = t.opened(p(0)); return f ? uint32_t(f->at / Machine::handle(p(0)).size) : 0; }
        case 14: { File* f = t.opened(p(0)); const uint32_t z = Machine::handle(p(0)).size; return f ? uint32_t((f->text.size() + z - 1) / z) : 0; }
        case 15: if (File* f = t.opened(p(0))) { if (f->at < f->text.size()) f->text.resize(f->at); f->changed = true; } return 0;
        case 16: case 17: {
            File* f = t.opened(p(3));
            const uint32_t z = Machine::handle(p(3)).size, want = word(1);
            uint32_t got = 0;
            if (f && n == 16) { got = f->at < f->text.size() ? std::min<uint32_t>(want, uint32_t(f->text.size() - f->at) / z) : 0; memcpy(p(2), f->text.data() + f->at, got * z); }
            else if (f) { if (f->at > f->text.size()) f->text.resize(f->at); got = want; f->text.replace(f->at, std::min<size_t>(got * z, f->text.size() - f->at), reinterpret_cast<char*>(p(2)), got * z); f->changed = true; }
            if (f) f->at += got * z;
            if (a[0]) { const uint16_t v = uint16_t(got); memcpy(p(0), &v, 2); } else if (f && got != want) t.wrong(100);
            return 0;
        }
        case 18: return 0;
        case 19: { const string to = t.path(s(0)); std::vector<Host::Found> l; if (h.list(to, l)) t.folder = to; else t.wrong(3); return 0; }
        case 20: done(h.folder(t.path(s(0)), true), 5); return 0;
        case 21: done(h.folder(t.path(s(0)), false), 5); return 0;
        case 22: { string w = "C:\\" + t.folder; for (char& x : w) if (x == '/') x = '\\'; Machine::give(p(0), w); return 0; }
        case 23: { const int r = *t.ioResult; *t.ioResult = 0; return uint32_t(r); }
        case 24: { const uint8_t* q = p(2); int i = std::max(number(1), 1), k = number(0); uint8_t* d = p(3); if (i > *q || k <= 0) { *d = 0; return 0; } k = std::min(k, *q - i + 1); memmove(d + 1, q + i, size_t(k)); *d = uint8_t(k); return 0; }
        case 25: { uint8_t* q = p(2); int i = number(1), k = number(0); if (i < 1) { k += i - 1; i = 1; } if (k <= 0 || i > *q) return 0; k = std::min(k, *q - i + 1); memmove(q + i, q + i + k, size_t(*q - i - k + 1)); *q = uint8_t(*q - k); return 0; }
        case 26: { string d = s(2); const int i = std::clamp(number(1), 1, int(d.size()) + 1); d.insert(size_t(i - 1), s(3)); Machine::give(p(2), d, std::min<uint32_t>(a[0], 255)); return 0; }
        case 27: { const uint8_t *q = p(1), *w = p(0); if (!*q) return 0; for (int i = 1; i + *q - 1 <= *w; i++) if (w[i] == q[1] && !memcmp(w + i, q + 1, *q)) return uint32_t(i); return 0; }
        case 28: { const uint32_t v = a[0] & 255; return v >= 'a' && v <= 'z' ? v - 32 : v; }
        case 29: memset(p(2), int(a[0] & 255), word(1)); return 0;
        case 30: memmove(p(1), p(2), word(0)); return 0;
        case 31: return uint32_t(uint64_t(random()) * a[0] >> 32);
        case 32: return back(random() / 4294967296.0);
        case 33: *t.seed = int32_t(h.thousandths() * 2654435761u); return 0;
        case 34: return back(sin(real()));
        case 35: return back(cos(real()));
        case 36: return back(atan(real()));
        case 37: return back(exp(real()));
        case 38: if (!(real() > 0)) t.stop(207); return back(log(real()));
        case 39: if (real() < 0) t.stop(207); return back(sqrt(real()));
        case 40: return back(trunc(real()));
        case 41: return back(real() - trunc(real()));
        case 42: return t.available();
        case 43: return t.biggest();
        case 44: { const uint32_t v = uint32_t(uintptr_t(t.top)); memcpy(p(0), &v, 4); return 0; }
        case 45: { uint32_t v; memcpy(&v, p(0), 4); t.release(reinterpret_cast<uint8_t*>(uintptr_t(v))); return 0; }
        case 46: return t.words.empty() ? 0 : uint32_t(t.words.size() - 1);
        case 47: Machine::give(p(1), word(0) < t.words.size() ? t.words[word(0)] : ""); return 0;
        case 48: *t.exitCode = int16_t(a[0]); t.finish();
        case 49: t.stop(number(0));
        // ---- Crt
        case 100: c.clear(); break;
        case 101: c.blank(c.x, c.x1, c.y); break;
        case 102: c.rows(c.y, c.y1, false); break;
        case 103: c.rows(c.y, c.y1, true); break;
        case 104: { const int x = c.x0 + int(a[1] & 255) - 1, y = c.y0 + int(a[0] & 255) - 1; if (x >= c.x0 && x <= c.x1 && y >= c.y0 && y <= c.y1) { c.x = x; c.y = y; } return 0; }
        case 105: return uint32_t(c.x - c.x0 + 1);
        case 106: return uint32_t(c.y - c.y0 + 1);
        case 107: {
            const int x0 = int(a[3] & 255), y0 = int(a[2] & 255), x1 = int(a[1] & 255), y1 = int(a[0] & 255);
            if (x0 < 1 || y0 < 1 || x1 > Console::W || y1 > Console::H || x0 > x1 || y0 > y1) return 0;
            c.x0 = x0 - 1; c.y0 = y0 - 1; c.x1 = x1 - 1; c.y1 = y1 - 1; c.x = c.x0; c.y = c.y0;
            windowIs();
            return 0;
        }
        case 108: *t.attr = uint8_t((*t.attr & 0x70) | (a[0] & 15) | (a[0] & 0x90 ? 0x80 : 0)); return 0;
        case 109: *t.attr = uint8_t((*t.attr & 0x8F) | (a[0] & 7) << 4); return 0;
        case 110: *t.attr |= 8; return 0;
        case 111: *t.attr &= 0xF7; return 0;
        case 112: *t.attr = 7; return 0;
        case 113: *t.attr = 7; c.reset(); windowIs(); break;
        case 114: t.breathe(); return t.wait >= 0 || h.pressed();
        case 115: return uint32_t(t.key());
        case 116: h.breathe(); h.pause(word(0)); break;
        case 117: h.sound(word(0)); return 0;
        case 118: h.sound(0); return 0;
        case 119: t.assign(p(0), ""); return 0;
        // ---- Dos
        case 150: { const Host::Time w = h.time(); const int v[] = {w.weekday, w.day, w.month, w.year}; for (int i = 0; i < 4; i++) { const uint16_t q = uint16_t(v[i]); memcpy(p(i), &q, 2); } return 0; }
        case 151: { const Host::Time w = h.time(); const int v[] = {w.hundredth, w.second, w.minute, w.hour}; for (int i = 0; i < 4; i++) { const uint16_t q = uint16_t(v[i]); memcpy(p(i), &q, 2); } return 0; }
        case 152: {
            const string w = t.path(s(2));
            const size_t cut = w.rfind('/');
            t.pattern = Machine::upper(cut == w.npos ? w : w.substr(cut + 1)); t.wanted = int(a[1]); t.found.clear(); t.foundAt = 0;
            if (!h.list(cut == w.npos ? "" : w.substr(0, cut), t.found)) { *t.dosError = 3; return 0; }
            nextFound(reinterpret_cast<Search*>(p(0)));
            return 0;
        }
        case 153: nextFound(reinterpret_cast<Search*>(p(0))); return 0;
        case 154: { When w; memcpy(&w, p(1), 12); const uint32_t v = uint32_t(w.v[0] - 1980) << 25 | uint32_t(w.v[1]) << 21 | uint32_t(w.v[2]) << 16 | uint32_t(w.v[3]) << 11 | uint32_t(w.v[4]) << 5 | uint32_t(w.v[5]) >> 1; memcpy(p(0), &v, 4); return 0; }
        case 155: { const uint32_t v = a[1]; const When w = {{uint16_t((v >> 25) + 1980), uint16_t(v >> 21 & 15), uint16_t(v >> 16 & 31), uint16_t(v >> 11 & 31), uint16_t(v >> 5 & 63), uint16_t((v & 31) * 2)}}; memcpy(p(0), &w, 12); return 0; }
        case 156: case 157: return uint32_t(std::min<uint32_t>(h.freeKB(), 2097151) * 1024);
        case 158: { string w = "C:\\" + Machine::upper(t.path(s(0))); for (char& x : w) if (x == '/') x = '\\'; Machine::give(p(1), w); return 0; }
        case 159: {
            const string name = s(1), l = s(0);
            string got, r;
            if (h.read(t.path(name), got)) r = name;
            for (size_t i = 0; r.empty() && i < l.size();) { const size_t e = std::min(l.find(';', i), l.size()); string d = l.substr(i, e - i); if (!d.empty() && d.back() != '\\') d += '\\'; if (!d.empty() && h.read(t.path(d + name), got)) r = d + name; i = e + 1; }
            Machine::give(p(2), r);
            return 0;
        }
        case 160: {
            const string w = s(3);
            const size_t cut = w.find_last_of("\\/:"), from = cut == w.npos ? 0 : cut + 1;
            size_t dot = w.rfind('.'); if (dot == w.npos || dot < from) dot = w.size();
            Machine::give(p(2), w.substr(0, from), 67); Machine::give(p(1), w.substr(from, dot - from), 8); Machine::give(p(0), w.substr(dot), 4);
            return 0;
        }
        case 161: Machine::give(p(1), ""); return 0;
        default:
            if (n >= 300) { const uint64_t r = h.pocket(n, a); if (h.leaving()) { t.end.left = true; t.leave(); } return r; }
            if (n < 200) t.stop(1);
            return graph(n, a);
    }
    t.breathe();
    return 0;
}

// ------------------------------------------------ and all of it together

Ending run(const Program& p, const std::vector<string>& words, const string& folder, Host& h, uint32_t memory) {
    auto k = std::make_unique<Machine>(p, h);
    m = k.get();
    k->words = words; k->folder = folder;
    // Its stack's at the bottom, then its variables, what they're counted from, and all the rest for New.
    const uint32_t stack = (p.stack + MARGIN + 15) & ~15u, data = uint32_t(p.data.size() + 15) & ~15u, need = stack + p.below + data;
    uint8_t* block = need + 1024 <= memory ? static_cast<uint8_t*>(malloc(memory + 16)) : nullptr;
    if (!block) { m = nullptr; k->end.why = "There isn't enough memory for it"; return std::move(k->end); }
    uint8_t* base = reinterpret_cast<uint8_t*>((uintptr_t(block) + 15) & ~uintptr_t(15));
    memset(base, 0, need);
    k->limit = base + MARGIN;
    k->data = base + stack + p.below;
    k->heap = k->top = k->data + data;
    k->highest = base + memory;
    memcpy(k->data, p.data.data(), p.data.size());
    const uint32_t code = uint32_t(uintptr_t(p.code.data()));
    for (auto& x : p.moves) { uint32_t v; memcpy(&v, k->data + x.at, 4); v += x.code ? code : uint32_t(uintptr_t(k->data)); memcpy(k->data + x.at, &v, 4); }
    uint32_t* const t = reinterpret_cast<uint32_t*>(k->data);
#define AT(n, f) t[c_##n] = uint32_t(uintptr_t(reinterpret_cast<void*>(f)));
#define NEAR(n) AT(n, p_##n)
#define FAR(n) AT(n, x_##n)
    t[c_CODE] = code; t[c_LIMIT] = uint32_t(uintptr_t(k->limit));
    FAR(stop) FAR(checkIO) NEAR(divide) NEAR(modulo)
    NEAR(realAdd) NEAR(realSubtract) NEAR(realMultiply) FAR(realDivide) NEAR(realCompare) NEAR(realFromInt) NEAR(realFromSingle) NEAR(realToSingle) FAR(realTrunc) FAR(realRound) NEAR(copyBytes)
    NEAR(stringCopy) NEAR(stringAdd) NEAR(stringAddChar) NEAR(stringCompare) NEAR(stringOfArray)
    NEAR(setUnion) NEAR(setDifference) NEAR(setMeet) NEAR(setEqual) NEAR(setWithin) NEAR(setAdd) NEAR(setOfWord)
    FAR(writeString) FAR(writeInt) FAR(writeChar) FAR(writeBool) FAR(writeReal) FAR(writeLine) FAR(writeRecord)
    FAR(readString) FAR(readInt) FAR(readChar) FAR(readReal) FAR(readLine) FAR(readRecord)
    FAR(getMem) FAR(freeMem) NEAR(strInt) FAR(strReal) NEAR(valInt) FAR(valReal) FAR(call) FAR(line)
#undef FAR
#undef NEAR
#undef AT
    k->ioResult = static_cast<int16_t*>(k->known("INOUTRES")); k->exitCode = static_cast<int16_t*>(k->known("EXITCODE")); k->seed = static_cast<int32_t*>(k->known("RANDSEED"));
    k->exitProc = static_cast<uint32_t*>(k->known("EXITPROC")); k->errorAddr = static_cast<uint32_t*>(k->known("ERRORADDR")); k->heapError = static_cast<uint32_t*>(k->known("HEAPERROR"));
    k->fileMode = static_cast<uint8_t*>(k->known("FILEMODE")); *k->fileMode = 2;
    k->attr = static_cast<uint8_t*>(k->known("TEXTATTR")); if (k->attr) *k->attr = 7;
    k->dosError = static_cast<int16_t*>(k->known("DOSERROR"));
    k->windMin = static_cast<uint16_t*>(k->known("WINDMIN")); k->windMax = static_cast<uint16_t*>(k->known("WINDMAX"));
    if (k->attr) { *static_cast<uint16_t*>(k->known("LASTMODE")) = 3; *static_cast<uint8_t*>(k->known("CHECKBREAK")) = 1; }
    h.screen.reset();
    windowIs();
    k->assign(k->known("INPUT"), ""); k->open(k->known("INPUT"), 1, 0, 'r');
    k->assign(k->known("OUTPUT"), ""); k->open(k->known("OUTPUT"), 1, 0, 'w');
    pascalFlush();
    pascalBetween(code, uint32_t(code + p.code.size() * 4));
    pascalEnter(code + p.entry * 4, uint32_t(uintptr_t(k->data)), k->stackTop());
    pascalBetween(0, 0);
    k->closeAll();
    h.sound(0);
    Ending e = std::move(k->end);
    m = nullptr;
    free(block);
    return e;
}
}
