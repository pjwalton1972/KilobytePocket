// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "compiler.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace pascal {
namespace {
#include "prelude.inc"
enum Call {
#define R(x) c_##x,
#include "calls.inc"
#undef R
    CALLS
};

// ------------------------------------------------------------ words

enum Tok : uint8_t { END, IDENT, NUMBER, REAL_, TEXT, SYMBOL, WORD };
enum Word : uint8_t { NOWORD, ABSOLUTE_, AND, ARRAY, BEGIN, CASE, CONST_, CONSTRUCTOR, DESTRUCTOR, DIV, DO, DOWNTO, ELSE, ENDW, EXTERNAL, FILE_, FOR, FORWARD, FUNCTION, GOTO, IF, IMPLEMENTATION, IN, INHERITED, INLINE, INTERFACE, LABEL, MOD, NIL, NOT, OBJECT, OF, OR,
    PACKED, PROCEDURE, PROGRAM, RECORD, REPEAT, SET, SHL, SHR, STRING, THEN, TO, TYPE, UNIT, UNTIL, USES, VAR_, WHILE, WITH, XOR, ASM };
const char* const WORDS[] = {"", "ABSOLUTE", "AND", "ARRAY", "BEGIN", "CASE", "CONST", "CONSTRUCTOR", "DESTRUCTOR", "DIV", "DO", "DOWNTO", "ELSE", "END", "EXTERNAL", "FILE", "FOR", "FORWARD", "FUNCTION", "GOTO", "IF", "IMPLEMENTATION", "IN", "INHERITED", "INLINE", "INTERFACE", "LABEL", "MOD", "NIL",
    "NOT", "OBJECT", "OF", "OR", "PACKED", "PROCEDURE", "PROGRAM", "RECORD", "REPEAT", "SET", "SHL", "SHR", "STRING", "THEN", "TO", "TYPE", "UNIT", "UNTIL", "USES", "VAR", "WHILE", "WITH", "XOR", "ASM"};
constexpr int WORDS_N = sizeof WORDS / sizeof *WORDS;
// Those of more than one character.
enum Two : int { ASSIGN = 256, LE_, GE_, NE_, DOTS };

struct Type;
struct Sym;
struct Proc;

// ------------------------------------------------------------ what things are

enum Kind : uint8_t { VOID, INT, CHAR, BOOL, ENUM, REAL, STR, ARR, REC, SETT, PTR, FIL, PROC, OBJ, UNTYPED };
struct Type {
    Kind k = VOID;
    uint32_t size = 0;
    int32_t lo = 0, hi = 0;
    uint8_t align = 1;
    bool isSigned = false, isPacked = false;
    Type* base = nullptr;                            // what an array, set, pointer or file is of; what a subrange is of
    Type* index = nullptr;
    Sym* fields = nullptr;                           // newest first
    Type* parent = nullptr;                          // an object's
    std::vector<Sym*> virtuals; int vmt = -1, vmtAt = -1;            // where its table is, and where in it the address of that goes
    Proc* proc = nullptr;
    std::string name;
};
enum Class : uint8_t { CONSTANT, TYPE_, VARIABLE, VARPARAM, FIELD, PROCEDURE_, BUILTIN, UNIT_, LABEL_ };
struct Proc {
    std::vector<Sym*> params;
    Type* result = nullptr;
    int level = 0, entry = -1, ext = -1;
    std::vector<int> calls;                          // that are waiting to know where it is
    bool isForward = false, isVirtual = false, builds = false, destroys = false;
    int slot = 0, line = 0;
    Type* of = nullptr;                              // the object that it's a method of
    Sym* self = nullptr;
};
struct Sym {
    std::string name;
    Class c = CONSTANT;
    Type* t = nullptr;
    int32_t v = 0;                                   // a constant, or an offset
    int level = 0;
    double d = 0;
    Proc* p = nullptr;
    Sym *next = nullptr, *older = nullptr;           // in its bucket; in its record
    bool fixed = false;                              // it's a parameter that's for reading
};

struct Item {
    // CONST: v, or d for a real; which string or set it is, for those. VAR: at off in a frame, or in the data. IND: at off from what's
    // in r. REG: in r. ACC: a real in r0 and r1. PUSHED: on the stack. COND: if cc's true, with branches that are waiting.
    enum Mode : uint8_t { NONE, CONST, VAR, IND, REG, ACC, PUSHED, COND, PROCEDURE } m = NONE;
    Type* t = nullptr;
    int r = 0, off = 0, level = 0;
    int32_t v = 0;
    double d = 0;
    int cc = 0, yes = 0, no = 0;
    Sym* s = nullptr;
    bool own = false;                                // a string that's ours, to be added to
    bool fixed = false;                              // it isn't to be changed
    bool misplaced = false;                          // it may not be where a word can be got at in one go
    Item* self = nullptr;
};

enum { EQ, NE, CS, CC_, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };
constexpr int DATA = 9, FRAME = 11, IP = 12, SP = 13, LR = 14, PC = 15;
constexpr int HERE = 1000;                           // the level of whatever's in the frame of what's being made
constexpr uint32_t NOP = 0xE1A00000;
constexpr int POOL[] = {4, 5, 6, 7, 8, 10}, POOLED = 6;

std::string upper(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }

class Compiler {
public:
    Compiler(Program& p, Mistake& m, Reader r, void* w) : out(p), wrong(m), reader(r), who(w) {}
    bool careful = false;                            // it's to say which line it's at

    bool run(const std::string& name, const std::string& source) {
        start();
        open(name, source);
        next();
        program();
        // Procedures that were promised are found out where they were to be. What's left is to say where the variables end.
        out.below = (vars + 15) & ~15u;
        out.stack = std::clamp<uint32_t>(stack, 4096, 262144);
        return !bad;
    }

private:
    Program& out;
    Mistake& wrong;
    Reader reader;
    void* who;
    bool bad = false;

    // ------------------------------------------------ saying what's wrong

    void error(const std::string& s) { errorAt(s, from); }
    void errorAt(const std::string& s, size_t at) {
        if (bad) return;
        bad = true;
        wrong.why = s;
        wrong.file = src->name; wrong.at = at;
        wrong.line = 1; wrong.column = 1;
        for (size_t i = 0; i < at && i < src->text.size(); i++) if (src->text[i] == '\n') { wrong.line++; wrong.column = 1; } else wrong.column++;
        tok = END; word = NOWORD; sym = 0;
    }
    std::string shown() const { return tok == END ? "the end of the program" : tok == WORD || tok == IDENT ? "\u201C" + spelt + "\u201D" : tok == TEXT ? "some text" : tok == NUMBER || tok == REAL_ ? "a number" : "\u201C" + spelt + "\u201D"; }
    void wanted(const char* s) { error(std::string(s) + " was expected here, and not " + shown()); }

    // ------------------------------------------------ the words of it

    struct Source { std::string name, text; size_t at = 0; int line = 1; uint16_t file = 0; std::vector<bool> doing; Tok tok; Word word; int sym; std::string spelt; size_t from; };
    std::vector<std::unique_ptr<Source>> sources;
    Source* src = nullptr;
    size_t from = 0;                                 // where this one starts
    size_t before = 0;                               // and where the last one ended
    Tok tok = END; Word word = NOWORD; int sym = 0;
    std::string name, spelt, text;                   // in capitals; as it is; what's in quotes
    int64_t number = 0; double real = 0;
    std::vector<std::string> defines;
    bool ranges = false, rangesSaid = false, ioCheck = true, stackCheck = true, strict = true, whole = false, packs = false;
    uint32_t stack = 65536;

    void open(const std::string& n, const std::string& t) {
        auto s = std::make_unique<Source>();
        s->name = n; s->text = t;
        s->file = uint16_t(out.files.size());
        out.files.push_back(n);
        sources.push_back(std::move(s));
        src = sources.back().get();
    }
    int peekChar(size_t n = 0) const { return src->at + n < src->text.size() ? uint8_t(src->text[src->at + n]) : -1; }
    int getChar() { const int c = peekChar(); if (c >= 0) { src->at++; if (c == '\n') src->line++; } return c; }

    static bool letter(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
    static bool digit(int c) { return c >= '0' && c <= '9'; }

    void directive(const std::string& s, size_t at) {
        std::string w = upper(s);
        auto rest = [&](size_t n) { while (n < w.size() && w[n] == ' ') n++; std::string x = s.substr(std::min(n, s.size())); while (!x.empty() && uint8_t(x.back()) <= ' ') x.pop_back(); return x; };
        auto starts = [&](const char* k) { const size_t n = strlen(k); return w.compare(0, n, k) == 0 && (w.size() == n || !letter(w[n])); };
        const bool skipping = skip();
        if (starts("IFDEF") || starts("IFNDEF")) {
            const bool n = w[2] == 'N';
            const bool there = std::find(defines.begin(), defines.end(), upper(rest(n ? 6 : 5))) != defines.end();
            src->doing.push_back(!skipping && there != n);
            src->doing.push_back(skipping);          // (so that ELSE knows to leave it be)
            return;
        }
        if (starts("IFOPT")) { src->doing.push_back(false); src->doing.push_back(skipping); return; }
        if (starts("ELSE")) { if (src->doing.size() < 2) { errorAt("There's no $IFDEF for this", at); return; } const size_t n = src->doing.size() - 2; src->doing[n] = !src->doing[n] && !src->doing[n + 1]; return; }
        if (starts("ENDIF")) { if (src->doing.size() < 2) { errorAt("There's no $IFDEF for this", at); return; } src->doing.resize(src->doing.size() - 2); return; }
        if (skipping) return;
        if (starts("DEFINE")) { defines.push_back(upper(rest(6))); return; }
        if (starts("UNDEF")) { std::erase(defines, upper(rest(5))); return; }
        if (w.size() > 1 && w[0] == 'I' && w[1] == ' ') {
            std::string n = rest(2), t;
            if (sources.size() > 8) { errorAt("Too many files are included in one another", at); return; }
            if (n.find('.') == n.npos) n += ".PAS";
            if (!reader || !reader(who, n, t)) { errorAt("There's no file called " + n, at); return; }
            open(n, t);
            return;
        }
        if (w[0] == 'M' && w.size() > 1 && w[1] == ' ') { stack = uint32_t(strtoul(rest(2).c_str(), nullptr, 10)); return; }
        for (size_t i = 0; i + 1 < w.size();) {
            const bool on = w[i + 1] == '+';
            if (!on && w[i + 1] != '-') break;
            switch (w[i]) { case 'R': ranges = on; rangesSaid = true; break; case 'I': ioCheck = on; break; case 'S': stackCheck = on; break; case 'V': strict = on; break; case 'B': whole = on; break; case 'A': packs = !on; break; }
            i += 2;
            while (i < w.size() && (w[i] == ',' || w[i] == ' ')) i++;
        }
    }
    bool skip() const { for (size_t i = 0; i < src->doing.size(); i += 2) if (!src->doing[i] || src->doing[i + 1]) return true; return false; }

    void next() {
        if (bad) { tok = END; word = NOWORD; sym = 0; return; }
        before = src->at;
        mayBegin = tok == SYMBOL ? sym != ')' && sym != ']' && sym != '^' : tok == WORD && word != ENDW && word != NIL;
        word = NOWORD; sym = 0;
        for (;;) {
            int c = peekChar();
            if (c < 0) {
                if (src->doing.size()) { from = src->at; error("There's an $IFDEF with no $ENDIF"); return; }
                if (including()) { sources.pop_back(); src = sources.back().get(); continue; }
                from = src->at; tok = END; return;
            }
            if (c <= ' ' || c == 0x1A) { getChar(); continue; }
            if (c == '{' || (c == '(' && peekChar(1) == '*')) {
                const size_t at = src->at;
                const bool curly = c == '{';
                getChar(); if (!curly) getChar();
                std::string s;
                const bool d = peekChar() == '$';
                for (;;) {
                    c = getChar();
                    if (c < 0) { errorAt("This comment never ends", at); return; }
                    if (curly ? c == '}' : c == '*' && peekChar() == ')') { if (!curly) getChar(); break; }
                    if (d && s.size() < 200) s += char(c);
                }
                if (d) { directive(s.substr(1), at); if (bad) return; }
                continue;
            }
            if (skip()) { getChar(); continue; }
            break;
        }
        from = src->at;
        int c = getChar();
        spelt.clear();
        if (letter(c)) {
            spelt += char(c);
            while (letter(peekChar()) || digit(peekChar())) spelt += char(getChar());
            name = upper(spelt);
            int a = 1, b = WORDS_N - 2;              // (all but the last are in order)
            while (a <= b) { const int m = (a + b) / 2, k = name.compare(WORDS[m]); if (!k) { tok = WORD; word = Word(m); return; } if (k < 0) b = m - 1; else a = m + 1; }
            if (name == "ASM") { tok = WORD; word = ASM; return; }
            tok = IDENT;
            return;
        }
        if (digit(c)) {
            spelt += char(c);
            tok = NUMBER;
            while (digit(peekChar())) spelt += char(getChar());
            if (peekChar() == '.' && digit(peekChar(1))) { tok = REAL_; spelt += char(getChar()); while (digit(peekChar())) spelt += char(getChar()); }
            if ((peekChar() | 32) == 'e' && (digit(peekChar(1)) || ((peekChar(1) == '-' || peekChar(1) == '+') && digit(peekChar(2))))) { tok = REAL_; spelt += char(getChar()); spelt += char(getChar()); while (digit(peekChar())) spelt += char(getChar()); }
            if (tok == NUMBER) { number = 0; for (char x : spelt) { number = number * 10 + (x - '0'); if (number > 4294967295LL) { tok = REAL_; break; } } }
            if (tok == REAL_) real = strtod(spelt.c_str(), nullptr);
            return;
        }
        if (c == '$') {
            tok = NUMBER; number = 0; int n = 0;
            for (;; n++) { const int d = peekChar(), h = digit(d) ? d - '0' : (d | 32) >= 'a' && (d | 32) <= 'f' ? (d | 32) - 'a' + 10 : -1; if (h < 0) break; number = number * 16 + h; getChar(); }
            if (!n || n > 8) error("That isn't a hexadecimal number");
            number = int32_t(uint32_t(number));
            return;
        }
        if (c == '\'' || c == '#' || (c == '^' && controlHere())) {
            tok = TEXT; text.clear();
            src->at--;
            for (;;) {
                c = peekChar();
                if (c == '\'') {
                    getChar();
                    for (;;) {
                        c = getChar();
                        if (c < 0 || c == '\n') { error("This text has no quote at the end"); return; }
                        if (c == '\'') { if (peekChar() != '\'') break; getChar(); }
                        text += char(c);
                    }
                } else if (c == '#') {
                    getChar();
                    int n = 0, k = 0;
                    if (peekChar() == '$') { getChar(); for (;; k++) { const int d = peekChar(), h = digit(d) ? d - '0' : (d | 32) >= 'a' && (d | 32) <= 'f' ? (d | 32) - 'a' + 10 : -1; if (h < 0) break; n = (n * 16 + h) & 0xFFFF; getChar(); } }
                    else for (; digit(peekChar()); k++) n = std::min(n * 10 + getChar() - '0', 9999);
                    if (!k || n > 255) { error("There's no such character"); return; }
                    text += char(n);
                } else if (c == '^' && letter(peekChar(1)) && text.size()) { getChar(); text += char(getChar() & 31); }
                else if (c == '^' && text.empty() && src->at == from) { getChar(); text += char(getChar() & 31); if (text.empty()) break; }
                else break;
            }
            if (text.size() > 255) error("This text is too long");
            return;
        }
        tok = SYMBOL; sym = c;
        const int d = peekChar();
        if (c == ':' && d == '=') sym = ASSIGN; else if (c == '<' && d == '=') sym = LE_; else if (c == '>' && d == '=') sym = GE_; else if (c == '<' && d == '>') sym = NE_; else if (c == '.' && d == '.') sym = DOTS;
        else if (c == '(' && d == '.') { getChar(); sym = '['; return; } else if (c == '.' && d == ')') { getChar(); sym = ']'; return; }
        else if (!strchr("+-*/=<>()[].,:;^@", c)) { error("This character doesn't mean anything here"); return; }
        spelt = char(c);
        if (sym >= 256) spelt += char(getChar());
    }
    // ^ is mostly what a pointer points at. It's only a control character where a value can begin.
    bool declaring = false, mayBegin = false;
    bool controlHere() const { const int c = peekChar(); return mayBegin && !declaring && ((letter(c) && !letter(peekChar(1)) && !digit(peekChar(1))) || c == '[' || c == '@' || c == '\\' || c == ']'); }
    // Whether what's being read has been included in something else, rather than being a unit on its own.
    size_t bottom = 1;
    bool including() const { return sources.size() > bottom; }

    bool is(int s) const { return tok == SYMBOL && sym == s; }
    bool is(Word w) const { return tok == WORD && word == w; }
    bool take(int s) { if (!is(s)) return false; next(); return true; }
    bool take(Word w) { if (!is(w)) return false; next(); return true; }
    void need(int s) {
        if (take(s)) return;
        static const char* const S[] = {":=", "<=", ">=", "<>", ".."};
        wanted(s >= 256 ? S[s - 256] : std::string(1, char(s)).c_str());
    }
    void need(Word w) { if (!take(w)) { std::string s = WORDS[w]; wanted(s.c_str()); } }
    std::string ident() { if (tok != IDENT) { wanted("A name"); return "?"; } std::string s = name; next(); return s; }

    // ------------------------------------------------ names

    std::vector<std::unique_ptr<Sym>> syms;
    std::vector<std::unique_ptr<Type>> types;
    std::vector<std::unique_ptr<Proc>> procs;
    Sym* buckets[256] = {};
    int level = 0;                                   // how deep the procedure is that's being made: 0 is the program itself
    std::vector<Sym*> visible;                       // in the order that they were declared, to be taken away again

    static int hash(const std::string& s) { uint32_t h = uint32_t(s.size()); for (char c : s) h = h * 31 + uint8_t(c); return int((h ^ h >> 8) & 255); }
    Type* newType(Kind k, uint32_t size, int align = 0) { types.push_back(std::make_unique<Type>()); Type* t = types.back().get(); t->k = k; t->size = size; t->align = uint8_t(align ? align : size >= 4 ? 4 : size == 2 ? 2 : 1); return t; }
    Proc* newProc() { procs.push_back(std::make_unique<Proc>()); return procs.back().get(); }
    Sym* newSym(const std::string& n, Class c, Type* t) { syms.push_back(std::make_unique<Sym>()); Sym* s = syms.back().get(); s->name = n; s->c = c; s->t = t; s->level = level; return s; }
    size_t scope = 0;                                // where in visible this block's begin
    Sym* declare(const std::string& n, Class c, Type* t) {
        for (size_t i = visible.size(); i-- > scope;) if (visible[i]->name == n) { errorAt("There's already something called " + n + " here", from); break; }
        Sym* s = newSym(n, c, t);
        show(s);
        return s;
    }
    void show(Sym* s) { Sym*& b = buckets[hash(s->name)]; s->next = b; b = s; visible.push_back(s); }
    void hide(size_t to) { while (visible.size() > to) { Sym* s = visible.back(); visible.pop_back(); Sym** b = &buckets[hash(s->name)]; while (*b && *b != s) b = &(*b)->next; if (*b) *b = s->next; } }
    Sym* lookup(const std::string& n) const { for (Sym* s = buckets[hash(n)]; s; s = s->next) if (s->name == n) return s; return nullptr; }
    static Sym* member(Type* t, const std::string& n) { for (; t; t = t->parent) for (Sym* s = t->fields; s; s = s->older) if (s->name == n) return s; return nullptr; }

    Type *tVoid, *tInteger, *tWord, *tByte, *tShort, *tLong, *tChar, *tBool, *tReal, *tSingle, *tString, *tText, *tPointer, *tUntyped, *tFile, *tSetOfAny, *tNil;
    std::vector<std::string> strings;                // that are in the program
    std::vector<int> stringAt;
    std::vector<std::vector<uint8_t>> sets;          // 32 bytes each
    std::vector<int> setAt;

    Type* whole_(int32_t lo, int32_t hi, int size, bool s) { Type* t = newType(INT, uint32_t(size)); t->lo = lo; t->hi = hi; t->isSigned = s; return t; }
    enum Built : int { bWrite = 1, bWriteLn, bRead, bReadLn, bNew, bDispose, bInc, bDec, bOrd, bChr, bOdd, bAbs, bSqr, bSucc, bPred, bRound, bTrunc, bLength, bSizeOf, bHi, bLo, bSwap, bAddr, bConcat, bStr, bVal, bExit, bHalt, bRunError, bReset, bRewrite, bEof, bEoln, bSeekEof, bSeekEoln, bBlockRead, bBlockWrite,
        bGetMem, bFreeMem, bRandom, bInsert, bPi, bFail, bTypeOf, bSetTextBuf, bAssigned, bBreak, bContinue, bHigh, bLow, bPcOnly, bInclude, bExclude, bSeg, bOfs };

    void start() {
        code().push_back(0);                         // so that nothing's at 0, which is the end of a chain
        out.data.assign(size_t(CALLS) * 4, 0);
        tVoid = newType(VOID, 0);
        tUntyped = newType(UNTYPED, 0);
        tInteger = whole_(-32768, 32767, 2, true); tWord = whole_(0, 65535, 2, false); tByte = whole_(0, 255, 1, false); tShort = whole_(-128, 127, 1, true); tLong = whole_(INT32_MIN, INT32_MAX, 4, true);
        tChar = newType(CHAR, 1); tChar->hi = 255;
        tBool = newType(BOOL, 1); tBool->hi = 1;
        tReal = newType(REAL, 8); tSingle = newType(REAL, 4);
        tString = newType(STR, 256); tString->hi = 255; tString->align = 1;
        tText = newType(FIL, 160, 4); tText->base = tChar;
        tFile = newType(FIL, 160, 4);
        tPointer = newType(PTR, 4); tNil = newType(PTR, 4);
        tSetOfAny = newType(SETT, 32, 4); tSetOfAny->base = nullptr;
        struct { const char* n; Type* t; } T[] = {{"INTEGER", tInteger}, {"WORD", tWord}, {"BYTE", tByte}, {"SHORTINT", tShort}, {"LONGINT", tLong}, {"CHAR", tChar}, {"BOOLEAN", tBool}, {"REAL", tReal}, {"DOUBLE", tReal}, {"EXTENDED", tReal}, {"COMP", tReal}, {"SINGLE", tSingle}, {"TEXT", tText}, {"POINTER", tPointer}};
        for (auto& x : T) { x.t->name = x.n; declare(x.n, TYPE_, x.t); }
        declare("TRUE", CONSTANT, tBool)->v = 1;
        declare("FALSE", CONSTANT, tBool)->v = 0;
        struct { const char* n; int b; } B[] = {{"WRITE", bWrite}, {"WRITELN", bWriteLn}, {"READ", bRead}, {"READLN", bReadLn}, {"NEW", bNew}, {"DISPOSE", bDispose}, {"INC", bInc}, {"DEC", bDec}, {"ORD", bOrd}, {"CHR", bChr}, {"ODD", bOdd}, {"ABS", bAbs}, {"SQR", bSqr}, {"SUCC", bSucc}, {"PRED", bPred}, {"ROUND", bRound},
            {"TRUNC", bTrunc}, {"LENGTH", bLength}, {"SIZEOF", bSizeOf}, {"HI", bHi}, {"LO", bLo}, {"SWAP", bSwap}, {"ADDR", bAddr}, {"CONCAT", bConcat}, {"STR", bStr}, {"VAL", bVal}, {"EXIT", bExit}, {"HALT", bHalt}, {"RUNERROR", bRunError}, {"RESET", bReset}, {"REWRITE", bRewrite}, {"EOF", bEof}, {"EOLN", bEoln},
            {"SEEKEOF", bSeekEof}, {"SEEKEOLN", bSeekEoln}, {"BLOCKREAD", bBlockRead}, {"BLOCKWRITE", bBlockWrite}, {"GETMEM", bGetMem}, {"FREEMEM", bFreeMem}, {"RANDOM", bRandom}, {"INSERT", bInsert}, {"PI", bPi}, {"FAIL", bFail}, {"TYPEOF", bTypeOf}, {"SETTEXTBUF", bSetTextBuf}, {"ASSIGNED", bAssigned}, {"BREAK", bBreak},
            {"CONTINUE", bContinue}, {"HIGH", bHigh}, {"LOW", bLow}, {"INCLUDE", bInclude}, {"EXCLUDE", bExclude}, {"SEG", bSeg}, {"OFS", bOfs}, {"MEM", bPcOnly}, {"MEMW", bPcOnly}, {"MEML", bPcOnly}, {"PORT", bPcOnly}, {"PORTW", bPcOnly}, {"PTR", bPcOnly}, {"INTR", bPcOnly}, {"MSDOS", bPcOnly}, {"CSEG", bPcOnly}, {"DSEG", bPcOnly}, {"SSEG", bPcOnly}, {"SPTR", bPcOnly}};
        for (auto& x : B) declare(x.n, BUILTIN, tVoid)->v = x.b;
        defines = {"POCKET", "VER55", "CPUARM", "CPU32"};
        stubs();
        // The system's own unit, and then anything else that's declared is on top of it.
        systemUnit(SYSTEM_UNIT, 0);
        scope = visible.size();
    }

    void systemUnit(const char* s, int number_) {
        auto keep = std::move(sources); Source* was = src; const size_t b = bottom; const bool r = ranges;
        sources.clear(); bottom = 1;
        const size_t files = out.files.size();
        const Tok t = tok; const Word w = word; const int y = sym; const std::string n = name, sp = spelt; const size_t f = from;
        open("", s);
        out.files.resize(files);
        externals = number_;
        next();
        declarations(true);
        if (tok != END) error("The unit's wrong");
        sources = std::move(keep); src = was; bottom = b; ranges = r;
        tok = t; word = w; sym = y; name = n; spelt = sp; from = f;
        externals = -1;
    }
    int externals = -1;                              // the number that the next one has, if they're being declared

    // ------------------------------------------------ the code

    std::vector<uint32_t>& code() { return out.code; }
    int here() const { return int(out.code.size()); }
    void emit(uint32_t x) { out.code.push_back(x); }
    uint32_t inUse = 0, touched = 0;                 // registers

    int getReg() {
        for (int i = 0; i < POOLED; i++) if (!(inUse >> POOL[i] & 1)) { inUse |= 1u << POOL[i]; touched |= 1u << POOL[i]; return POOL[i]; }
        error("This is too complicated to work out in one go");
        return 4;
    }
    int spare() const { int n = 0; for (int r : POOL) n += !(inUse >> r & 1); return n; }
    void freeReg(int r) { inUse &= ~(1u << r); }
    void release(const Item& x) { if (x.m == Item::REG || x.m == Item::IND) freeReg(x.r); }

    static bool imm(uint32_t v, uint32_t& e) { for (uint32_t r = 0; r < 32; r += 2) { const uint32_t x = v << r | (r ? v >> (32 - r) : 0); if (x < 256) { e = x | r << 7; return true; } } return false; }
    enum Op : uint32_t { AND_ = 0, EOR = 1, SUB = 2, RSB = 3, ADD = 4, TST = 8, CMP = 10, CMN = 11, ORR = 12, MOV = 13, BIC = 14, MVN = 15 };
    static uint32_t dp(Op o, int rd, int rn, uint32_t operand, bool immediate, int cc = AL, bool s = false) { return uint32_t(cc) << 28 | (immediate ? 1u << 25 : 0) | uint32_t(o) << 21 | (s || (o >= TST && o <= CMN) ? 1u << 20 : 0) | uint32_t(rn) << 16 | uint32_t(rd) << 12 | operand; }
    void opReg(Op o, int rd, int rn, int rm, int cc = AL) { emit(dp(o, rd, rn, uint32_t(rm), false, cc)); }
    void mov(int rd, int rm) { if (rd != rm) opReg(MOV, rd, 0, rm); }
    void load(int rd, uint32_t v, int cc = AL) {
        uint32_t e;
        if (imm(v, e)) { emit(dp(MOV, rd, 0, e, true, cc)); return; }
        if (imm(~v, e)) { emit(dp(MVN, rd, 0, e, true, cc)); return; }
        // In two goes if it can be, and otherwise from the data.
        for (int k = 0; k < 32; k += 2) { const uint32_t a = v & (255u << k), b = v & ~(255u << k); uint32_t f; if (imm(a, e) && imm(b, f)) { emit(dp(MOV, rd, 0, e, true, cc)); emit(dp(ORR, rd, rd, f, true, cc)); return; } }
        const int at = word32(v);
        if (at < 4096) { emit(uint32_t(cc) << 28 | 0x05900000 | uint32_t(DATA) << 16 | uint32_t(rd) << 12 | uint32_t(at)); return; }
        bool first = true;
        for (int k = 0; k < 32; k += 8) if (const uint32_t a = v & (255u << k)) { imm(a, e); emit(dp(first ? MOV : ORR, rd, first ? 0 : rd, e, true, cc)); first = false; }
    }
    // rd = rn + v, with whatever v is.
    void add(int rd, int rn, int32_t v) {
        if (!v) { mov(rd, rn); return; }
        const Op o = v < 0 ? SUB : ADD;
        uint32_t u = v < 0 ? uint32_t(-int64_t(v)) : uint32_t(v), e;
        for (int k = 0; u; ) {
            while (!(u >> k & 3)) k += 2;
            const uint32_t part = u & (k > 24 ? ~0u << k : 255u << k);
            imm(part, e); emit(dp(o, rd, rn, e, true)); rn = rd; u &= ~part;
        }
    }
    void compareWith(int rn, int32_t v) { uint32_t e; if (imm(uint32_t(v), e)) emit(dp(CMP, 0, rn, e, true)); else if (imm(uint32_t(-int64_t(v)), e)) emit(dp(CMN, 0, rn, e, true)); else { load(IP, uint32_t(v)); opReg(CMP, 0, rn, IP); } }
    void push(int r) { emit(0xE52D0004 | uint32_t(r) << 12); }
    void pop(int r) { emit(0xE49D0004 | uint32_t(r) << 12); }
    void pushPair() { emit(0xE92D0003); }
    void popPair(int r) { emit(0xE8BD0000 | 3u << r); }

    // Branches that are waiting have the last one before them in their low bits.
    int branch(int cc, int chain = 0) { emit(uint32_t(cc) << 28 | 0x0A000000 | uint32_t(chain)); return here() - 1; }
    void backTo(int cc, int to) { emit(uint32_t(cc) << 28 | 0x0A000000 | (uint32_t(to - here() - 2) & 0xFFFFFF)); }
    void fix(int chain, int to) { while (chain) { uint32_t& x = code()[size_t(chain)]; const int n = int(x & 0xFFFFFF); x = (x & 0xFF000000) | (uint32_t(to - chain - 2) & 0xFFFFFF); chain = n; } }
    int joined(int a, int b) { if (!a) return b; if (!b) return a; int e = a; while (code()[size_t(e)] & 0xFFFFFF) e = int(code()[size_t(e)] & 0xFFFFFF); code()[size_t(e)] |= uint32_t(b); return a; }
    void link(int to, int cc = AL) { emit(uint32_t(cc) << 28 | 0x0B000000 | (uint32_t(to - here() - 2) & 0xFFFFFF)); }

    void call(Call c) { emit(0xE5900000 | uint32_t(DATA) << 16 | uint32_t(IP) << 12 | uint32_t(c * 4)); emit(0xE1A0E00F); emit(0xE12FFF10 | uint32_t(IP)); }
    int errors[5] = {};                              // out of range; nothing there; the stack's full; divided by nothing; an object that wasn't set up
    void stubs() {
        static const int N[5] = {201, 204, 202, 200, 210};
        for (int i = 0; i < 5; i++) {
            errors[i] = here();
            if (i == 2) mov(SP, FRAME);              // where there was still some
            mov(1, LR);
            load(0, uint32_t(N[i]));
            emit(0xE5900000 | uint32_t(DATA) << 16 | uint32_t(IP) << 12 | uint32_t(c_stop * 4)); emit(0xE12FFF10 | uint32_t(IP));
        }
    }

    // ---- what goes in the data

    void align(uint32_t n) { while (out.data.size() % n) out.data += '\0'; }
    std::vector<std::pair<uint32_t, int>> pool;
    int word32(uint32_t v) { for (auto& x : pool) if (x.first == v) return x.second; align(4); const int at = int(out.data.size()); for (int i = 0; i < 4; i++) out.data += char(v >> i * 8); pool.push_back({v, at}); return at; }
    void poke(size_t at, uint32_t v, int n) { for (int i = 0; i < n; i++) if (at + size_t(i) < out.data.size()) out.data[at + size_t(i)] = char(v >> i * 8); }
    int stringData(int n) {
        if (stringAt[size_t(n)] < 0) { stringAt[size_t(n)] = int(out.data.size()); out.data += char(strings[size_t(n)].size()); out.data += strings[size_t(n)]; }
        return stringAt[size_t(n)];
    }
    int setData(int n) { if (setAt[size_t(n)] < 0) { align(4); setAt[size_t(n)] = int(out.data.size()); out.data.append(reinterpret_cast<const char*>(sets[size_t(n)].data()), 32); } return setAt[size_t(n)]; }

    // ---- getting at things

    // Which register a variable is counted from.
    int baseOf(const Item& x) {
        if (x.m == Item::IND) return x.r;
        if (x.level == 0) return DATA;
        if (x.level == HERE || x.level == level) return FRAME;
        climb(IP, x.level);
        return IP;
    }
    void climb(int r, int to) { int at = FRAME; for (int l = level; l > to; l--) { emit(0xE5900008 | uint32_t(at) << 16 | uint32_t(r) << 12); at = r; } mov(r, at); }

    void transfer(bool store, int r, int base, int off, uint32_t size, bool isSigned, bool misplaced = false) {
        if (misplaced && size > 1) {
            if (base == IP || off > 4000 || off < -4000) { add(3, base, off); base = 3; off = 0; }
            for (uint32_t i = 0; i < size; i++) {
                if (store) { if (i) emit(dp(MOV, IP, 0, uint32_t(r) | i * 8 << 7 | 1 << 5, false)); transfer(true, i ? IP : r, base, off + int(i), 1, false); }
                else if (!i) { transfer(false, base == r ? 2 : r, base, off, 1, false); }
                else { transfer(false, IP, base, off + int(i), 1, isSigned && i + 1 == size); const int to = base == r ? 2 : r; emit(dp(ORR, to, to, uint32_t(IP) | i * 8 << 7, false)); }
            }
            if (!store && base == r) mov(r, 2);
            return;
        }
        const bool half = size == 2 || (size == 1 && isSigned && !store);
        const int most = half ? 255 : 4095;
        if (off > most || off < -most) {
            const int low = off < 0 ? -(-off & most) : off & most;
            add(IP, base, off - low);
            base = IP; off = low;
        }
        const uint32_t up = off < 0 ? 0 : 1u << 23, o = uint32_t(off < 0 ? -off : off), at = uint32_t(base) << 16 | uint32_t(r) << 12;
        if (half) emit(0xE1400090 | up | (store ? 0 : 1u << 20) | at | (o >> 4) << 8 | (o & 15) | (size == 2 ? 0x20 : 0) | (isSigned && !store ? 0x40 : 0));
        else emit(0xE5000000 | up | (store ? 0 : 1u << 20) | (size == 1 ? 1u << 22 : 0) | at | o);
    }

    static uint32_t held(const Type* t) { return t->size; }
    static bool ordinal(const Type* t) { return t->k >= INT && t->k <= ENUM; }
    static bool isReal(const Type* t) { return t->k == REAL; }
    static bool inRegister(const Type* t) { return ordinal(t) || t->k == PTR || t->k == PROC || (t->k == SETT && t->size <= 4) || t->k == VOID; }
    static bool wordy(const Type* t) { return t->k == STR || t->k == CHAR; }

    // Where something is, in a register.
    void address(Item& x) {
        int r;
        switch (x.m) {
            case Item::CONST: {
                r = getReg();
                if (x.t->k == CHAR) asString(x);
                if (x.t->k == STR) add(r, DATA, stringData(x.v));
                else if (x.t->k == SETT) add(r, DATA, setData(x.v));
                else error("There's no address for a constant");
                break;
            }
            case Item::VAR: { const int b = baseOf(x); r = getReg(); add(r, b, x.off); break; }
            case Item::IND: r = x.r; if (x.off) add(r, r, x.off); break;
            case Item::REG: r = x.r; break;
            default: r = getReg(); error("This has no address"); break;
        }
        x.m = Item::REG; x.r = r; x.off = 0;
    }
    // A string constant, from a character one.
    void asString(Item& x) { if (x.m == Item::CONST && x.t->k == CHAR) { strings.push_back(std::string(1, char(x.v))); stringAt.push_back(-1); x.v = int(strings.size()) - 1; x.t = tString; } }

    // A value, in a register.
    void loadUp(Item& x) {
        Type* t = x.t;
        if (isReal(t)) { loadReal(x); return; }
        switch (x.m) {
            case Item::REG: return;
            case Item::CONST:
                if (t->k == SETT) { uint32_t v = 0; memcpy(&v, sets[size_t(x.v)].data(), 4); x.v = int32_t(v); }
                else if (t->k == STR) { address(x); return; }
                x.r = getReg(); load(x.r, uint32_t(x.v)); break;
            case Item::VAR: case Item::IND:
                if (!inRegister(t)) { address(x); return; }
                { const int b = baseOf(x), r = x.m == Item::IND ? x.r : getReg(); transfer(false, r, b, x.off, t->size, t->isSigned, x.misplaced); x.r = r; }
                break;
            case Item::COND: {
                const int r = getReg();
                if (!x.yes && !x.no) { emit(dp(MOV, r, 0, 1, true, x.cc)); emit(dp(MOV, r, 0, 0, true, x.cc ^ 1)); }
                else { x.no = branch(x.cc ^ 1, x.no); fix(x.yes, here()); load(r, 1); const int over = branch(AL); fix(x.no, here()); load(r, 0); fix(over, here()); }
                x.r = r; x.yes = x.no = 0;
                break;
            }
            case Item::ACC: x.r = getReg(); mov(x.r, 0); break;
            case Item::PUSHED: x.r = getReg(); pop(x.r); break;
            case Item::PROCEDURE: error("This doesn't have a value"); x.r = getReg(); break;
            default: x.r = getReg(); if (!bad) error("A value was expected here"); break;
        }
        x.m = Item::REG;
    }
    // A real, in r0 and r1, whatever it is now.
    void loadReal(Item& x) {
        if (!isReal(x.t)) {
            if (x.t->k != INT) { error("A number was expected here"); return; }
            if (x.m == Item::CONST) { x.d = x.v; x.t = tReal; }
            else { loadUp(x); mov(0, x.r); freeReg(x.r); call(c_realFromInt); x.t = tReal; x.m = Item::ACC; return; }
        }
        switch (x.m) {
            case Item::ACC: return;
            case Item::CONST: { uint32_t w[2]; memcpy(w, &x.d, 8); load(0, w[0]); load(1, w[1]); break; }
            case Item::VAR: case Item::IND: {
                const int b = baseOf(x);
                if (x.t->size == 4) { transfer(false, 0, b, x.off, 4, false, x.misplaced); call(c_realFromSingle); }
                else { int o = x.off, base = b; if (b == IP || x.misplaced || o > 4000 || o < -4000) { add(2, b, o); base = 2; o = 0; } if (x.misplaced) { transfer(false, 0, base, o, 4, false, true); add(2, base, 0); transfer(false, 1, 2, o + 4, 4, false, true); } else { transfer(false, 0, base, o, 4, false); transfer(false, 1, base, o + 4, 4, false); } }
                if (x.m == Item::IND) freeReg(x.r);
                break;
            }
            case Item::PUSHED: popPair(0); break;
            default: error("A number was expected here"); break;
        }
        x.m = Item::ACC; x.t = tReal;
    }
    void condition(Item& x) {
        if (x.t->k != BOOL) { error("This has to be true or false"); x.t = tBool; }
        if (x.m == Item::COND) return;
        loadUp(x); compareWith(x.r, 0); freeReg(x.r);
        x.m = Item::COND; x.cc = NE; x.yes = x.no = 0;
    }

    // ------------------------------------------------ frames

    int locals = 0, most = 0;                        // how much of this one's frame is used, and how much ever has been
    uint32_t vars = 252;                             // the program's own
    int temp(uint32_t size) { locals += int((size + 3) & ~3u); most = std::max(most, locals); if (locals > 200000) error("There are too many variables in this procedure"); return -locals; }
    Item tempItem(Type* t) { Item x; x.m = Item::VAR; x.t = t; x.level = HERE; x.off = temp(t->size); return x; }

    static uint32_t part(int n, bool high) { const uint32_t u = uint32_t(n); return high ? (u >> 10 & 255) | 11u << 8 : (u >> 2 & 255) | 15u << 8; }
    int opened = 0, leave = 0;
    void enterFrame() {
        opened = here(); most = locals; touched = 0; inUse = 0; leave = 0;
        emit(0xE92D4800);                            // stmfd sp!, {r11, lr}
        mov(FRAME, SP);
        emit(NOP); emit(NOP);
        emit(0xE5900000 | uint32_t(DATA) << 16 | uint32_t(IP) << 12 | uint32_t(c_LIMIT * 4));
        opReg(CMP, 0, SP, IP);
        link(errors[2], CC_);
        emit(NOP);
    }
    void leaveFrame() {
        fix(leave, here());
        auto& c = code();
        const size_t o = size_t(opened);
        const int n = (most + 3) & ~3;
        if (n & 0x3FC) c[o + 2] = dp(SUB, SP, SP, part(n, false), true);
        if (n >> 10) c[o + 3] = dp(SUB, SP, SP, part(n, true), true);
        if (touched) {
            c[o + 7] = 0xE92D0000 | touched;
            int at = FRAME;
            if (n & 0x3FC) { emit(dp(SUB, IP, at, part(n, false), true)); at = IP; }
            if (n >> 10) { emit(dp(SUB, IP, at, part(n, true), true)); at = IP; }
            emit(0xE9100000 | uint32_t(at) << 16 | touched);          // ldmdb
        }
    }
    void goBack() { mov(SP, FRAME); emit(0xE8BD8800); }              // ldmfd sp!, {r11, pc}

#include "types.inc"
#include "expressions.inc"
#include "statements.inc"
#include "blocks.inc"
#include "look.inc"
};
}

bool compile(const std::string& name, const std::string& source, Program& p, Mistake& m, Reader read, void* who, bool careful) {
    p = Program(); m = Mistake();
    auto c = std::make_shared<Compiler>(p, m, read, who);
    c->careful = careful;
    if (!c->run(name, source)) return false;
    if (careful) p.notes = c;
    return true;
}
std::vector<Seen> look(const Program& p, const Place& at, std::string& where) { return p.notes ? static_cast<Compiler*>(p.notes.get())->look(at, where) : std::vector<Seen>(); }
uint32_t version() {
    uint32_t h = 2166136261u;
    for (const char* t : {SYSTEM_UNIT, CRT_UNIT, DOS_UNIT, GRAPH_UNIT, POCKET_UNIT,
#define R(x) #x,
#include "calls.inc"
#undef R
         }) for (; *t; t++) h = (h ^ uint8_t(*t)) * 16777619u;
    return h;
}
}
