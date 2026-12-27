// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of compiler.cpp: statements, and the procedures that aren't quite like any others.

    // ------------------------------------------------ putting something somewhere

    // Where d is, for putting something there: a register to count from, and how far.
    int place(Item& d, int& off) {
        if (d.m == Item::PUSHED) { pop(3); off = 0; return 3; }
        if (d.m == Item::REG) { off = 0; return d.r; }
        off = d.off;
        return baseOf(d);
    }
    void addressIn(int r, Item& d) { int o; const int b = place(d, o); add(r, b, o); }

    void store(Item& d, Item& x, size_t at) {
        if (bad) return;
        Type* t = d.t;
        if (d.fixed) { errorAt("This can't be changed", at); return; }
        if (letters(t) && x.m == Item::CONST && wordy(x.t)) {
            asString(x);
            if (strings[size_t(x.v)].size() != t->size) { errorAt("This text isn't as long as the array is", at); return; }
            addressIn(0, d); drop(d); add(1, DATA, stringData(x.v) + 1); load(2, t->size); call(c_copyBytes);
            return;
        }
        if (!fits(t, x.t)) { errorAt("This isn't the right type to go in there", at); return; }
        if (isReal(t)) {
            loadReal(x);
            if (t->size == 4) call(c_realToSingle);
            int o, b = place(d, o);
            if (t->size == 8 && (b == IP || d.misplaced || o > 4000 || o < -4000)) { add(2, b, o); b = 2; o = 0; }
            transfer(true, 0, b, o, 4, false, d.misplaced);
            if (t->size == 8) transfer(true, 1, b, o + 4, 4, false, d.misplaced);
            drop(d);
            return;
        }
        if (t->k == SETT) setAs(x, small(t));
        if (ordinal(t) && x.m == Item::CONST && (x.v < t->lo || x.v > t->hi)) { errorAt("This is too big or too small to go in there", at); return; }
        if (inRegister(t)) {
            loadUp(x); checked(x, t);
            int o; const int b = place(d, o);
            transfer(true, x.r, b, o, t->size, false, d.misplaced);
            drop(x); drop(d);
            return;
        }
        if (t->k == STR) {
            if (x.t->k == CHAR || (x.m == Item::CONST && strings[size_t(x.v)].size() <= 1)) {
                const bool none = x.m == Item::CONST && x.t->k == STR && strings[size_t(x.v)].empty();
                if (x.m == Item::CONST && !none) { const int c = x.t->k == CHAR ? x.v : uint8_t(strings[size_t(x.v)][0]); x = number_(c, tChar); }
                if (!none) loadUp(x);
                int o, b = place(d, o);
                if (b == IP || o > 4000 || o < -4000) { add(3, b, o); b = 3; o = 0; }
                emit(dp(MOV, IP, 0, none ? 0 : 1, true)); transfer(true, IP, b, o, 1, false);
                if (!none) { transfer(true, x.r, b, o + 1, 1, false); drop(x); }
                drop(d);
                return;
            }
            textual(x); address(x);
            addressIn(0, d); mov(1, x.r); load(2, uint32_t(t->hi)); call(c_stringCopy);
            drop(x); drop(d);
            return;
        }
        if (t->k == FIL) { errorAt("A file can't be copied like this", at); return; }
        if (x.m != Item::REG) address(x);
        if (t->k == OBJ && t->vmtAt >= 0) {          // which stays whatever sort of object it was
            if (d.m == Item::PUSHED) { const int r = getReg(); pop(r); d = inReg(r, t); } else address(d);
            if (t->vmtAt) { mov(0, d.r); mov(1, x.r); load(2, uint32_t(t->vmtAt)); call(c_copyBytes); }
            if (const uint32_t rest = t->size - uint32_t(t->vmtAt) - 4) { add(0, d.r, t->vmtAt + 4); add(1, x.r, t->vmtAt + 4); load(2, rest); call(c_copyBytes); }
        } else { addressIn(0, d); mov(1, x.r); load(2, t->size); call(c_copyBytes); }
        drop(x); drop(d);
    }
    void assignTo(Item d) {
        const size_t at = from;
        need(ASSIGN);
        if (d.m != Item::VAR && d.m != Item::IND) { if (!bad) errorAt("Nothing can be put in this", at); return; }
        // What's to go in it may use up the registers, but where it is won't have changed.
        const bool bySelf = d.m == Item::VAR && (d.level == 0 || d.level == HERE || d.level == level);
        if (!bySelf && !(d.m == Item::IND && spare() >= 3)) { const bool m = d.misplaced, f = d.fixed; Item a = d; address(a); if (spare() < 3) { push(a.r); freeReg(a.r); a.m = Item::PUSHED; } else { a.m = Item::IND; a.off = 0; } a.misplaced = m; a.fixed = f; d = a; }
        const size_t v = from;
        const bool w = wantsProcedure;
        wantsProcedure = d.t->k == PROC;
        Item x = expression();
        wantsProcedure = w;
        store(d, x, v);
    }

    // ------------------------------------------------ statements

    struct Loop { int out = 0, again = 0; };
    std::vector<Loop> loops;
    struct Label { Sym* s; int at = -1, chain = 0; size_t from; };
    std::vector<Label> labels;

    int unless(Item x) {                             // a branch for if it isn't true
        if (x.t->k != BOOL) { error("This has to be true or false"); return 0; }
        if (x.m == Item::CONST) return x.v ? 0 : branch(AL);
        condition(x);
        const int n = branch(x.cc ^ 1, x.no);
        fix(x.yes, here());
        return n;
    }
    void lineHere() {
        const auto l = Program::Line{uint32_t(here()), src->file, uint16_t(src->line)};
        if (out.lines.size() && out.lines.back().at == l.at) out.lines.back() = l; else out.lines.push_back(l);
    }
    // What a name is, if it isn't in something that WITH says, or part of the object that this belongs to.
    Sym* plain() {
        if (tok != IDENT) return nullptr;
        for (auto& w : withs) if (member(w.t, name)) return nullptr;
        Sym* s = lookup(name);
        if (method && (!s || s->level == 0) && member(method->of, name)) return nullptr;
        return s;
    }
    Label* labelCalled(const std::string& n) { for (auto& l : labels) if (l.s->name == n) return &l; return nullptr; }

    void statement() {
        if (bad) return;
        if (++depth > 40) { error("Statements are inside one another too deeply here"); depth--; return; }
        const int kept = locals;
        if (tok == NUMBER || (tok == IDENT && peekLabel())) {
            const std::string n = tok == NUMBER ? std::to_string(number) : name;
            Label* l = labelCalled(n);
            if (!l) error("There's no label called " + n);
            else if (l->at >= 0) error("This label's already somewhere else");
            else { l->at = here(); fix(l->chain, here()); l->chain = 0; next(); need(':'); }
        }
        lineHere();
        if (careful && src == sources[0].get() && bottom == 1 && loading.empty() && !is(BEGIN) && !is(ENDW) && !is(UNTIL) && !is(ELSE) && !is(';')) call(c_line);
        if (tok == WORD) switch (word) {
            case BEGIN: next(); block(ENDW); break;
            case IF: {
                next();
                const int no = unless(expression());
                inUse = 0; locals = kept;
                need(THEN);
                statement();
                if (is(ELSE)) { const int over = branch(AL); fix(no, here()); next(); statement(); fix(over, here()); } else fix(no, here());
                break;
            }
            case WHILE: {
                next();
                const int top = here();
                const int no = unless(expression());
                inUse = 0; locals = kept;
                need(DO);
                loops.push_back({});
                statement();
                fix(loops.back().again, top);
                backTo(AL, top);
                fix(no, here()); fix(loops.back().out, here());
                loops.pop_back();
                break;
            }
            case REPEAT: {
                next();
                const int top = here();
                loops.push_back({});
                block(UNTIL);
                fix(loops.back().again, here());
                lineHere();
                if (careful && loading.empty() && sources.size() == 1) call(c_line);
                Item x = expression();
                if (x.m == Item::CONST && x.t->k == BOOL) { if (!x.v) backTo(AL, top); }
                else { condition(x); fix(x.no, top); backTo(x.cc ^ 1, top); fix(x.yes, here()); }
                fix(loops.back().out, here());
                loops.pop_back();
                break;
            }
            case FOR: forStatement(); break;
            case CASE: caseStatement(); break;
            case WITH: withStatement(); break;
            case GOTO: {
                next();
                const std::string n = tok == NUMBER ? std::to_string(number) : name;
                Label* l = labelCalled(n);
                if (!l) error("There's no label called " + (tok == END ? "that" : n));
                else { if (l->at >= 0) backTo(AL, l->at); else { l->chain = branch(AL, l->chain); l->from = from; } next(); }
                break;
            }
            case INLINE: case ASM: error("This is machine code for a PC, which won't work here"); break;
            case INHERITED: called(variable()); break;
            case STRING: error("A statement was expected here, and not " + shown()); break;
            default: break;                          // there's nothing here, which is all right
        } else if (tok == IDENT) {
            Sym* s = plain();
            if (s && s->c == BUILTIN) { const size_t at = from; next(); builtin(s->v, at); }
            else if (s && s->c == PROCEDURE_) {
                next();
                if (is(ASSIGN)) assignResult(s);
                else called(suffixes(invoke(s->p, nullptr, false)));
            } else if (Sym* f = !s && method && !inWith() ? member(method->of, name) : nullptr; f && f->c == PROCEDURE_ && f->p == method && peekAssign()) { next(); assignResult(f); }
            else {
                const int n = invoked;
                Item x = variable();
                if (is(ASSIGN)) assignTo(x);
                else if (x.t->k == PROC && !bad) called(invoke(x.t->proc, nullptr, false, false, false, &x));
                else if (invoked != n) called(x);
                else if (!bad) wanted(":=");
            }
        } else if (tok == TEXT || tok == REAL_ || (tok == SYMBOL && sym != ';')) error("A statement was expected here, and not " + shown());
        inUse = 0; locals = kept;
        depth--;
    }
    int depth = 0;
    bool peekLabel() { size_t i = src->at; while (i < src->text.size() && uint8_t(src->text[i]) <= ' ') i++; return i + 1 < src->text.size() && src->text[i] == ':' && src->text[i + 1] != '=' && labelCalled(name); }
    bool peekAssign() { size_t i = src->at; while (i < src->text.size() && uint8_t(src->text[i]) <= ' ') i++; return src->text.compare(i, 2, ":=") == 0; }
    bool inWith() { for (auto& w : withs) if (member(w.t, name)) return true; return false; }
    void called(Item x) { if (is(ASSIGN)) assignTo(x); }

    void block(Word end) {                           // statements, up to END or UNTIL
        for (;;) {
            statement();
            if (bad) return;
            if (take(';')) continue;
            if (is(end)) { next(); return; }
            wanted(tok == WORD && word == ELSE ? "; (but never one just before ELSE)" : end == ENDW ? "; or END" : "; or UNTIL");
            return;
        }
    }

    struct Making { Proc* p; Sym* result; };
    std::vector<Making> making;
    void assignResult(Sym* s) {
        for (size_t i = making.size(); i--;) if (making[i].p == s->p && making[i].result) { assignTo(symbol(making[i].result)); return; }
        error(s->p->result ? "What a function gives can only be set inside it" : "Nothing can be put in a procedure");
    }

    void forStatement() {
        next();
        const size_t at = from;
        Sym* s = plain();
        if (!s || (s->c != VARIABLE && s->c != VARPARAM) || !ordinal(s->t)) { error("FOR needs a variable that can be counted, and not part of something"); return; }
        next();
        need(ASSIGN);
        size_t v = from;
        Item a = expression();
        if (!bad && !fits(s->t, a.t)) errorAt("This isn't the same type as what's being counted", v);
        const bool down = is(DOWNTO);
        if (!down) need(TO); else next();
        hold(a);
        v = from;
        Item b = expression();
        if (!bad && !fits(s->t, b.t)) errorAt("This isn't the same type as what's being counted", v);
        need(DO);
        if (bad) return;
        const bool constant_ = b.m == Item::CONST, both = constant_ && a.m == Item::CONST;
        Item limit;
        if (!constant_) { loadUp(b); limit = tempItem(tLong); transfer(true, b.r, FRAME, limit.off, 4, false); }
        else { b.v = b.v; }
        if (a.m == Item::PUSHED) { const int r = getReg(); pop(r); a = inReg(r, a.t); } else loadUp(a);
        int no = 0;
        if (both) { if (down ? a.v < b.v : a.v > b.v) no = branch(AL); }
        else { if (constant_) compareWith(a.r, b.v); else opReg(CMP, 0, a.r, b.r); no = branch(down ? LT : GT); }
        if (!constant_) drop(b);
        Item d = symbol(s);
        store(d, a, at);
        inUse = 0;
        const int top = here();
        const int kept = locals;
        loops.push_back({});
        statement();
        locals = kept;
        fix(loops.back().again, here());
        Item x = symbol(s); x.t = s->t; loadUp(x);
        if (constant_) compareWith(x.r, b.v); else { transfer(false, 3, FRAME, limit.off, 4, false); opReg(CMP, 0, x.r, 3); }
        const int end = branch(EQ);
        add(x.r, x.r, down ? -1 : 1);
        d = symbol(s);
        int o; const int base = place(d, o);
        transfer(true, x.r, base, o, s->t->size, false);
        backTo(AL, top);
        fix(end, here()); fix(no, here()); fix(loops.back().out, here());
        loops.pop_back();
    }

    void caseStatement() {
        next();
        size_t at = from;
        Item x = expression();
        if (!bad && !ordinal(x.t)) errorAt("CASE needs something that can be counted", at);
        loadUp(x);
        const int r = x.r;
        need(OF);
        int over = 0;
        while (!is(ENDW) && !is(ELSE) && !bad) {
            int yes = 0;
            inUse |= 1u << r;
            do {
                at = from;
                Type *a, *b;
                const int32_t lo = constantOrdinal(a);
                int32_t hi = lo;
                if (!fits(x.t, a)) errorAt("This isn't the same type as what CASE is looking at", at);
                if (take(DOTS)) { hi = constantOrdinal(b); if (hi < lo) errorAt("This goes backwards", at); }
                if (lo == hi) { compareWith(r, lo); yes = branch(EQ, yes); }
                else { add(IP, r, int32_t(0u - uint32_t(lo))); const uint32_t n = uint32_t(hi) - uint32_t(lo); uint32_t e; if (imm(n, e)) emit(dp(CMP, 0, IP, e, true)); else { load(3, n); opReg(CMP, 0, IP, 3); } yes = branch(LS, yes); }
            } while (take(',') && !bad);
            need(':');
            const int no = branch(AL);
            fix(yes, here());
            inUse = 0;
            const uint32_t before_ = touched;
            statement();
            (void)before_;
            over = branch(AL, over);
            fix(no, here());
            if (!take(';')) break;
        }
        inUse = 0;
        if (take(ELSE)) { block(ENDW); } else need(ENDW);
        fix(over, here());
    }

    void withStatement() {
        next();
        const size_t n = withs.size();
        do {
            const size_t at = from;
            Item x = variable(true);
            if (bad) return;
            if ((x.t->k != REC && x.t->k != OBJ) || (x.m != Item::VAR && x.m != Item::IND)) { errorAt("WITH needs a record", at); return; }
            Within w; w.t = x.t;
            if (x.m == Item::VAR && !x.misplaced && (x.level == 0 || x.level == HERE)) w.at = x;
            else { Type* t = x.t; address(x); w.at.off = temp(4); transfer(true, x.r, FRAME, w.at.off, 4, false); freeReg(x.r); w.t = t; }
            withs.push_back(w);
        } while (take(',') && !bad);
        need(DO);
        inUse = 0;
        statement();
        withs.resize(n);
    }

    // ------------------------------------------------ the procedures that are part of the language

    std::vector<std::pair<std::string, Proc*>> externs;
    Proc* named(const char* n) { for (auto& x : externs) if (x.first == n) return x.second; error("The system's wrong"); return externs[0].second; }
    // One of the system's own, that's been given this much already.
    Item system(const char* n, uint32_t size) {
        if (bad) return number_(0, tInteger);
        Proc* p = named(n);
        invoked++;
        mov(1, SP); load(0, uint32_t(p->ext)); call(c_call);
        add(SP, SP, int32_t(size));
        const bool check = ioCheck && p->ext < 23;
        if (check && !p->result) call(c_checkIO);
        if (!p->result) { Item none; none.t = tVoid; return none; }
        if (isReal(p->result)) { Item x; x.m = Item::ACC; x.t = tReal; return x; }
        const int r = getReg(); mov(r, 0);
        if (check) call(c_checkIO);
        return inReg(r, p->result);
    }
    void pushItem(Item& x) { loadUp(x); push(x.r); freeReg(x.r); }
    void pushNumber(uint32_t v) { load(IP, v); push(IP); }
    Item wholeNumber() { const size_t at = from; Item x = expression(); if (!bad && x.t->k != INT) errorAt("A whole number was expected here", at); return x; }
    Item aVariable() { const size_t at = from; Item x = variable(); if (!bad && x.m != Item::VAR && x.m != Item::IND) errorAt("A variable was expected here", at); if (x.fixed) errorAt("This can't be changed", at); return x; }

    // Which file it's to do with. Ones that aren't anywhere simple have where they are kept in the frame.
    Item standard(const char* n) { for (auto& s : syms) if (s->name == n && s->level == 0) return symbol(s.get()); return Item(); }
    Item keepFile(Item x) {
        if (x.m == Item::VAR && x.level == 0) return x;
        Type* t = x.t;
        address(x);
        Item k = tempItem(tPointer);
        transfer(true, x.r, FRAME, k.off, 4, false);
        freeReg(x.r);
        k.t = t; k.own = true;
        return k;
    }
    void fileIn(int r, const Item& f) { if (f.own) transfer(false, r, FRAME, f.off, 4, false); else add(r, DATA, f.off); }
    void pushFile() { Item x = aVariable(); if (!bad && x.t->k != FIL) error("A file was expected here"); address(x); push(x.r); freeReg(x.r); }
    void pushInput() { Item x = standard("INPUT"); address(x); push(x.r); freeReg(x.r); }

    void writeStatement(bool line) {
        Item f = standard("OUTPUT");
        bool first = true;
        if (take('(')) {
            while (!is(')') && !bad) {
                const int kept = locals;
                const size_t at = from;
                Item x = expression();
                if (bad) return;
                if (first && x.t->k == FIL) { locals = kept; f = keepFile(x); first = false; if (!take(',')) break; continue; }
                first = false;
                if (f.t->k == FIL && f.t->base != tChar) {
                    if (!f.t->base) { errorAt("This sort of file is written to with BlockWrite", at); return; }
                    if (line) { errorAt("Only a text file has lines", at); return; }
                    if (!(sameType(x.t, f.t->base) && (x.m == Item::VAR || x.m == Item::IND))) { Item t = tempItem(f.t->base); hold(x); if (x.m == Item::PUSHED) { errorAt("This is too complicated to write to a file", at); return; } store(t, x, at); x = t; }
                    address(x); mov(1, x.r); freeReg(x.r); fileIn(0, f); call(c_writeRecord);
                } else writeOne(f, x, at);
                inUse = 0; locals = f.own ? std::max(kept, -f.off) : kept;
                if (!take(',')) break;
            }
            need(')');
        }
        if (line) { if (f.t->base != tChar) { error("Only a text file has lines"); return; } fileIn(0, f); call(c_writeLine); }
        if (ioCheck) call(c_checkIO);
    }
    // How wide, and how many places, if it says.
    void widths(Item& x, Item& w, Item& d) {
        w = number_(0, tInteger); d = number_(-1, tInteger);
        if (!is(':')) return;
        next();
        if (x.t->k == STR && x.m != Item::CONST) address(x);
        hold(x);
        w = wholeNumber();
        if (is(':')) { next(); hold(w); d = wholeNumber(); }
    }
    void into(int r, Item& x) { if (x.m == Item::PUSHED) pop(r); else if (x.m == Item::CONST) load(r, uint32_t(x.v)); else { loadUp(x); mov(r, x.r); freeReg(x.r); } }

    void realArgs(Item& x, Item& w, Item& d) {       // x in r2 and r3, w in r1, d on the stack
        if (d.m != Item::CONST) loadUp(d);
        if (w.m == Item::PUSHED) { const int r = getReg(); pop(r); w = inReg(r, w.t); } else if (w.m != Item::CONST) loadUp(w);
        loadReal(x); mov(3, 1); mov(2, 0);
        into(1, w); into(IP, d); push(IP);
    }
    void writeOne(Item& f, Item& x, size_t at) {
        Item w, d;
        if (letters(x.t)) textual(x);
        const Kind k = x.t->k;
        if (k == PTR || (k != INT && k != CHAR && k != BOOL && k != REAL && k != STR)) { errorAt("This can't be written out as it is", at); return; }
        if (x.m == Item::COND) loadUp(x);
        widths(x, w, d);
        if (bad) return;
        if (k == REAL) { realArgs(x, w, d); fileIn(0, f); call(c_writeReal); add(SP, SP, 4); return; }
        drop(d);
        // (The last to be put on the stack is the first to come off it.)
        if (x.m != Item::PUSHED && x.m != Item::CONST) loadUp(x); else if (k == STR && x.m == Item::CONST) address(x);
        into(2, w); into(1, x); fileIn(0, f);
        call(k == INT ? c_writeInt : k == CHAR ? c_writeChar : k == BOOL ? c_writeBool : c_writeString);
    }

    void readStatement(bool line) {
        Item f = standard("INPUT");
        bool first = true;
        if (take('(')) {
            while (!is(')') && !bad) {
                const int kept = locals;
                const size_t at = from;
                Item x = aVariable();
                if (bad) return;
                if (first && x.t->k == FIL) { f = keepFile(x); first = false; if (!take(',')) break; continue; }
                first = false;
                if (f.t->base != tChar) {
                    if (!f.t->base) { errorAt("This sort of file is read with BlockRead", at); return; }
                    if (line) { errorAt("Only a text file has lines", at); return; }
                    if (!sameType(x.t, f.t->base)) { errorAt("This isn't what the file is of", at); return; }
                    address(x); mov(1, x.r); freeReg(x.r); fileIn(0, f); call(c_readRecord);
                } else if (x.t->k == STR) { address(x); mov(1, x.r); freeReg(x.r); load(2, uint32_t(x.t->hi)); fileIn(0, f); call(c_readString); }
                else if (letters(x.t)) { errorAt("Read it into a string first", at); return; }
                else if (x.t->k == INT || x.t->k == CHAR || x.t->k == REAL) {
                    if (x.m == Item::VAR && x.level != 0 && x.level != HERE && x.level != level) { const bool m = x.misplaced; address(x); x.m = Item::IND; x.misplaced = m; }
                    fileIn(0, f);
                    call(x.t->k == INT ? c_readInt : x.t->k == CHAR ? c_readChar : c_readReal);
                    Item v; v.m = Item::ACC; v.t = x.t->k == INT ? tLong : x.t->k == CHAR ? tChar : tReal;
                    store(x, v, at);
                } else { errorAt("This can't be read in", at); return; }
                inUse = 0; locals = f.own ? std::max(kept, -f.off) : kept;
                if (!take(',')) break;
            }
            need(')');
        }
        if (line) { if (f.t->base != tChar) { error("Only a text file has lines"); return; } fileIn(0, f); call(c_readLine); }
        if (ioCheck) call(c_checkIO);
    }

    // New: some memory, and perhaps a constructor to set it up. What's got is left in the frame.
    int makeNew(Type* p) {
        Type* t = p->base;
        const int off = temp(4);
        if (!t) { error("There's no telling how big this is to be"); return off; }
        load(0, t->size); call(c_getMem); transfer(true, 0, FRAME, off, 4, false);
        if (take(',')) {
            Sym* f = t->k == OBJ && tok == IDENT ? member(t, name) : nullptr;
            if (!f || f->c != PROCEDURE_ || !f->p->builds) { error("One of its constructors was expected here"); return off; }
            next();
            Item self; self.m = Item::VAR; self.level = HERE; self.off = off; self.t = tPointer;
            loadUp(self); self.m = Item::IND; self.off = 0; self.t = t;
            Item ok = invoke(f->p, &self, false, true, true);
            if (bad) return off;
            compareWith(ok.r, 0); drop(ok);
            const int fine = branch(NE);
            transfer(false, 0, FRAME, off, 4, false); call(c_freeMem);
            load(0, 0); transfer(true, 0, FRAME, off, 4, false);
            fix(fine, here());
        }
        return off;
    }
    // Where something is to be put, once everything else has been done.
    Item later_(Item x) {
        if (x.m == Item::VAR && (x.level == 0 || x.level == HERE)) return x;
        Type* t = x.t; const bool m = x.misplaced;
        address(x);
        const int o = temp(4);
        transfer(true, x.r, FRAME, o, 4, false); freeReg(x.r);
        x = Item(); x.t = t; x.off = o; x.own = true; x.misplaced = m;
        return x;
    }
    Item now(Item x) {
        if (!x.own) return x;
        const int r = getReg();
        transfer(false, r, FRAME, x.off, 4, false);
        Item y; y.m = Item::IND; y.r = r; y.t = x.t; y.misplaced = x.misplaced;
        return y;
    }

    void builtin(int b, size_t at) {
        switch (b) {
            case bWrite: case bWriteLn: writeStatement(b == bWriteLn); return;
            case bRead: case bReadLn: readStatement(b == bReadLn); return;
            case bExit: leave = branch(AL, leave); return;
            case bFail: if (!method || !method->builds || making.empty() || making.back().p != method) { errorAt("Fail is only for constructors", at); return; } { Item d = symbol(making.back().result), x = number_(0, tBool); store(d, x, at); leave = branch(AL, leave); } return;
            case bBreak: case bContinue: if (loops.empty()) { errorAt("This isn't in a loop", at); return; } { int& c = b == bBreak ? loops.back().out : loops.back().again; c = branch(AL, c); } return;
            case bHalt: case bRunError: {
                Item x = number_(0, tInteger);
                if (take('(')) { x = wholeNumber(); need(')'); }
                pushItem(x); system(b == bHalt ? "HALT_" : "RUNERROR_", 4);
                return;
            }
            case bPcOnly: case bSeg: case bOfs: errorAt("This is for the insides of a PC, and there's nothing like it here", at); return;
            default: break;
        }
        const bool gives = b >= bOrd && b <= bTypeOf && b != bStr && b != bVal && b != bReset && b != bRewrite && b != bBlockRead && b != bBlockWrite && b != bGetMem && b != bFreeMem && b != bInsert;
        if (gives || b == bAssigned || b == bHigh || b == bLow) { errorAt("This gives a value, which has to be put somewhere", at); return; }
        need('(');
        switch (b) {
            case bNew: {
                Item x = aVariable();
                if (bad) return;
                if (x.t->k != PTR) { errorAt("New needs a pointer", at); return; }
                Item d = later_(x);
                const int o = makeNew(x.t);
                d = now(d);
                Item v; v.m = Item::VAR; v.t = tPointer; v.level = HERE; v.off = o;
                store(d, v, at);
                break;
            }
            case bDispose: {
                Item x = expression();
                if (bad) return;
                if (x.t->k != PTR || !x.t->base) { errorAt("Dispose needs a pointer to something", at); return; }
                Type* t = x.t->base;
                loadUp(x);
                const int o = temp(4);
                transfer(true, x.r, FRAME, o, 4, false); freeReg(x.r);
                if (take(',')) {
                    Sym* f = t->k == OBJ && tok == IDENT ? member(t, name) : nullptr;
                    if (!f || f->c != PROCEDURE_ || !f->p->destroys) { error("One of its destructors was expected here"); return; }
                    next();
                    Item self; self.m = Item::VAR; self.level = HERE; self.off = o; self.t = tPointer;
                    loadUp(self); compareWith(self.r, 0); link(errors[1], EQ);
                    self.m = Item::IND; self.off = 0; self.t = t;
                    invoke(f->p, &self, f->p->isVirtual);
                }
                transfer(false, 0, FRAME, o, 4, false); call(c_freeMem);
                break;
            }
            case bInc: case bDec: {
                Item x = aVariable();
                if (bad) return;
                if (!ordinal(x.t)) { errorAt("Only something that can be counted can go up or down", at); return; }
                Item n = number_(1, tInteger);
                if (take(',')) { if (x.m == Item::IND) { const bool m = x.misplaced; address(x); x.m = Item::IND; x.misplaced = m; } n = wholeNumber(); if (n.m != Item::CONST) loadUp(n); }
                if (bad) return;
                Item v = x; v.s = nullptr;
                const int r = getReg();
                transfer(false, r, baseOf(x), x.off, x.t->size, x.t->isSigned, x.misplaced);
                if (n.m == Item::CONST) add(r, r, b == bInc ? n.v : int32_t(0u - uint32_t(n.v))); else { opReg(b == bInc ? ADD : SUB, r, r, n.r); drop(n); }
                v = inReg(r, tLong); v.t = x.t;
                Item c = v; c.t = x.t->k == INT ? tLong : x.t; if (ranges) { Type wide = *x.t; wide.lo = INT32_MIN; wide.hi = INT32_MAX; c.t = &wide; checked(c, x.t); }
                transfer(true, r, baseOf(x), x.off, x.t->size, false, x.misplaced);
                break;
            }
            case bStr: {
                const size_t w = from;
                Item x = expression(), wide, places_;
                if (bad) return;
                if (x.t->k != INT && x.t->k != REAL) { errorAt("Str needs a number", w); return; }
                const bool r = isReal(x.t);
                widths(x, wide, places_);
                if (bad) return;
                // The number, its width and its places are kept while where it's to go is worked out.
                const int v = temp(8), wo = temp(4), po = temp(4);
                into(IP, places_); transfer(true, IP, FRAME, po, 4, false);
                into(IP, wide); transfer(true, IP, FRAME, wo, 4, false);
                if (r) { loadReal(x); transfer(true, 0, FRAME, v, 4, false); transfer(true, 1, FRAME, v + 4, 4, false); } else { into(0, x); transfer(true, 0, FRAME, v, 4, false); }
                need(',');
                Item s = aVariable();
                if (bad) return;
                if (s.t->k != STR) { errorAt("Str puts it in a string", at); return; }
                address(s); mov(0, s.r); freeReg(s.r); load(1, uint32_t(s.t->hi));
                transfer(false, 2, FRAME, v, 4, false);
                if (r) { transfer(false, 3, FRAME, v + 4, 4, false); transfer(false, IP, FRAME, po, 4, false); push(IP); transfer(false, IP, FRAME, wo, 4, false); push(IP); call(c_strReal); add(SP, SP, 8); }
                else { transfer(false, 3, FRAME, wo, 4, false); call(c_strInt); }
                break;
            }
            case bVal: {
                const size_t w = from;
                Item s = expression();
                if (bad) return;
                textual(s);
                if (bad) { wrong.at = w; return; }
                address(s);
                const int so = temp(4), co = temp(4);
                transfer(true, s.r, FRAME, so, 4, false); freeReg(s.r);
                need(',');
                size_t q = from;
                Item x = aVariable();
                if (bad) return;
                if (x.t->k != INT && x.t->k != REAL) { errorAt("Val gives a number", q); return; }
                Item d = later_(x);
                need(',');
                q = from;
                Item c = aVariable();
                if (bad) return;
                if (c.t->k != INT) { errorAt("Val says where it went wrong as a whole number", q); return; }
                Item e = later_(c);
                transfer(false, 0, FRAME, so, 4, false); add(1, FRAME, co); call(isReal(x.t) ? c_valReal : c_valInt);
                Item v; v.m = Item::ACC; v.t = isReal(x.t) ? tReal : tLong;
                if (d.own && isReal(v.t)) { pushPair(); v.m = Item::PUSHED; }
                else if (!isReal(v.t)) loadUp(v);
                d = now(d);
                const bool was = ranges; ranges = false;
                store(d, v, at);
                e = now(e);
                Item k; k.m = Item::VAR; k.t = tLong; k.level = HERE; k.off = co;
                store(e, k, at);
                ranges = was;
                break;
            }
            case bReset: case bRewrite: {
                Item f = aVariable();
                if (bad) return;
                if (f.t->k != FIL) { errorAt("A file was expected here", at); return; }
                address(f); push(f.r); freeReg(f.r);
                const bool plain_ = !f.t->base;
                if (take(',')) { if (!plain_) { error("Only a file of no type can be told how big its records are"); return; } Item n = wholeNumber(); pushItem(n); } else pushNumber(plain_ ? 128 : f.t->base->size);
                pushNumber(plain_ ? 2 : f.t->base == tChar && f.t == tText ? 0 : 1);
                system(b == bReset ? "RESET_" : "REWRITE_", 12);
                break;
            }
            case bBlockRead: case bBlockWrite: {
                pushFile(); need(',');
                Item x = variable();
                if (bad) return;
                address(x); push(x.r); freeReg(x.r);
                need(',');
                Item n = wholeNumber(); pushItem(n);
                if (take(',')) { Item g = aVariable(); if (bad) return; if (g.t->k != INT || g.t->size != 2) { error("How much there was goes in a Word or an Integer"); return; } address(g); push(g.r); freeReg(g.r); } else pushNumber(0);
                system(b == bBlockRead ? "BLOCKREAD_" : "BLOCKWRITE_", 16);
                break;
            }
            case bSetTextBuf: { pushFile(); need(','); Item x = variable(); if (bad) return; address(x); push(x.r); freeReg(x.r); if (take(',')) { Item n = wholeNumber(); pushItem(n); } else pushNumber(x.t->size); system("SETTEXTBUF_", 12); break; }
            case bGetMem: {
                Item x = aVariable();
                if (bad) return;
                if (x.t->k != PTR) { errorAt("GetMem needs a pointer", at); return; }
                Item d = later_(x);
                need(',');
                Item n = wholeNumber();
                loadUp(n); mov(0, n.r); freeReg(n.r); call(c_getMem);
                const int r = getReg(); mov(r, 0);
                Item v = inReg(r, tPointer);
                d = now(d); store(d, v, at);
                break;
            }
            case bFreeMem: {
                Item x = expression();
                if (bad) return;
                if (x.t->k != PTR) { errorAt("FreeMem needs a pointer", at); return; }
                loadUp(x); push(x.r); freeReg(x.r);
                if (take(',')) { Item n = wholeNumber(); loadUp(n); }
                pop(0); call(c_freeMem);
                break;
            }
            case bInsert: {
                const size_t w = from;
                Item s = expression();
                if (bad) return;
                textual(s);
                if (bad) { wrong.at = w; return; }
                address(s); push(s.r); freeReg(s.r);
                need(',');
                Item d = aVariable();
                if (bad) return;
                if (d.t->k != STR) { errorAt("Insert puts it in a string", at); return; }
                const int hi = d.t->hi;
                address(d); push(d.r); freeReg(d.r);
                need(',');
                Item i = wholeNumber(); pushItem(i); pushNumber(uint32_t(hi));
                system("INSERT_", 16);
                break;
            }
            case bInclude: case bExclude: {
                Item x = aVariable();
                if (bad) return;
                if (x.t->k != SETT) { errorAt("A set was expected here", at); return; }
                address(x);
                need(',');
                Item n = expression();
                if (bad) return;
                if (!ordinal(n.t)) { errorAt("This can't be in a set", at); return; }
                loadUp(n);
                // Which byte of it, and which bit of that.
                emit(dp(AND_, 2, n.r, 7, true)); load(3, 1); emit(dp(MOV, 3, 0, 3 | 2 << 8 | 1 << 4, false));
                emit(dp(ADD, 2, x.r, uint32_t(n.r) | 3 << 7 | 1 << 5, false));
                transfer(false, IP, 2, 0, 1, false); opReg(b == bInclude ? ORR : BIC, IP, IP, 3); transfer(true, IP, 2, 0, 1, false);
                break;
            }
            default: errorAt("This isn't known here", at); return;
        }
        need(')');
    }

    Item builtinFunction(int b, size_t at) {
        auto textFile = [&](const char* n) { bool given = false; if (take('(')) { if (!is(')')) { pushFile(); given = true; } need(')'); } if (!given) pushInput(); return system(n, 4); };
        switch (b) {
            case bPi: { Item x; x.m = Item::CONST; x.t = tReal; x.d = 3.14159265358979323846; return x; }
            case bEof: return textFile("EOF_");
            case bEoln: return textFile("EOLN_");
            case bSeekEof: return textFile("SEEKEOF_");
            case bSeekEoln: return textFile("SEEKEOLN_");
            case bRandom: {
                if (!is('(')) return system("RANDOMREAL", 0);
                next(); Item x = wholeNumber(); need(')'); pushItem(x);
                Item r = system("RANDOM_", 4); if (x.t->size < 4 && !bad) r.t = tWord;
                return r;
            }
            case bPcOnly: case bSeg: case bOfs: errorAt("This is for the insides of a PC, and there's nothing like it here", at); return number_(0, tInteger);
            default: break;
        }
        if ((b < bOrd || b > bTypeOf) && b != bNew && b != bAssigned && b != bHigh && b != bLow) { errorAt("This doesn't give a value", at); return number_(0, tInteger); }
        need('(');
        if (bad) return number_(0, tInteger);
        const size_t w = from;
        Item x;
        switch (b) {
            case bNew: {
                Sym* s = tok == IDENT ? lookup(name) : nullptr;
                if (!s || s->c != TYPE_ || s->t->k != PTR) { error("The name of a pointer type was expected here"); return x = number_(0, tPointer); }
                next();
                const int o = makeNew(s->t);
                x.m = Item::VAR; x.level = HERE; x.off = o; x.t = s->t;
                loadUp(x);
                break;
            }
            case bSizeOf: case bTypeOf: case bHigh: case bLow: {
                Sym* s = tok == IDENT ? plain() : nullptr;
                Type* t;
                if (is(STRING)) { next(); t = tString; }
                else if (s && s->c == TYPE_) { next(); t = s->t; }
                else {
                    const int n = here(); const uint32_t used = inUse;
                    x = variable();
                    if (bad) return number_(0, tInteger);
                    t = x.t;
                    if (b == bTypeOf) { if (t->k != OBJ || t->vmtAt < 0) { errorAt("This has no virtual procedures, so there's nothing to tell it by", w); break; } address(x); transfer(false, x.r, x.r, t->vmtAt, 4, false); x = inReg(x.r, tPointer); break; }
                    // Only what it is matters, so finding out where it is was for nothing.
                    if (!usedByBranches(n)) { code().resize(size_t(n)); inUse = used; }
                }
                if (b == bSizeOf) { x = number_(int32_t(t->size), typeOf(t->size)); break; }
                if (b == bTypeOf) { if (t->k != OBJ || t->vmt < 0) { errorAt("This has no virtual procedures, so there's nothing to tell it by", w); break; } const int r = getReg(); add(r, DATA, t->vmt); x = inReg(r, tPointer); break; }
                if (t->k == ARR) t = t->index;
                if (t->k == STR) { x = number_(b == bHigh ? t->hi : 0, tInteger); break; }
                if (!ordinal(t)) { errorAt("This isn't something that can be counted", w); break; }
                x = number_(b == bHigh ? t->hi : t->lo, t);
                break;
            }
            case bAddr: {
                if (Sym* s = plain(); s && s->c == PROCEDURE_ && !s->p->of) { next(); x = procedureValue(s->p, tPointer); break; }
                x = variable(); if (bad) break;
                address(x); x.t = tPointer; break;
            }
            case bConcat:
                x = expression();
                while (take(',') && !bad) { hold(x); Item y = expression(); if (bad) break; if (!(wordy(x.t) || letters(x.t)) || !(wordy(y.t) || letters(y.t))) { errorAt("Concat joins text together", w); break; } x = added(x, y); }
                if (!bad) textual(x);
                break;
            default: {
                x = expression();
                if (bad) return number_(0, tInteger);
                const bool c = x.m == Item::CONST, n = x.t->k == INT;
                switch (b) {
                    case bOrd: if (!ordinal(x.t)) { if (x.t->k == PTR) { loadUp(x); x.t = tLong; break; } errorAt("Ord needs something that can be counted", w); break; } if (!n) { if (!c) loadUp(x); x.t = c || x.t->size > 1 ? tInteger : tByte; } break;
                    case bChr: if (!n) { errorAt("Chr needs a whole number", w); break; } if (c) x.v &= 255; else { loadUp(x); if (ranges) checked(x, tByte); if (x.t->size > 1 || x.t->isSigned) cut(x.r, tByte); } x.t = tChar; break;
                    case bOdd: if (!n) { errorAt("Odd needs a whole number", w); break; } if (c) { x = number_(x.v & 1, tBool); break; } loadUp(x); emit(dp(TST, 0, x.r, 1, true)); freeReg(x.r); x = true_(NE); break;
                    case bAbs:
                        if (isReal(x.t)) { if (c) x.d = x.d < 0 ? -x.d : x.d; else { loadReal(x); emit(dp(BIC, 1, 1, 0x102, true)); } break; }
                        if (!n) { errorAt("Abs needs a number", w); break; }
                        if (c) { x.v = x.v < 0 ? -x.v : x.v; x.t = typeOf(x.v); break; }
                        loadUp(x); emit(dp(CMP, 0, x.r, 0, true)); emit(dp(RSB, x.r, x.r, 0, true, LT)); break;
                    case bSqr:
                        if (isReal(x.t)) { if (c) x.d *= x.d; else { loadReal(x); mov(2, 0); mov(3, 1); call(c_realMultiply); } break; }
                        if (!n) { errorAt("Sqr needs a number", w); break; }
                        if (c) { x.v = int32_t(uint32_t(x.v) * uint32_t(x.v)); x.t = typeOf(x.v); break; }
                        loadUp(x); mov(3, x.r); emit(0xE0000090 | uint32_t(x.r) << 16 | 3 << 8 | uint32_t(x.r)); x.t = x.t->size == 4 ? tLong : tInteger; x.s = nullptr; break;
                    case bSucc: case bPred: { if (!ordinal(x.t)) { errorAt("This needs something that can be counted", w); break; } const int d = b == bSucc ? 1 : -1; if (c) { x.v += d; if (n) x.t = typeOf(x.v); break; } loadUp(x); add(x.r, x.r, d); x.s = nullptr; if (n && x.t->size < 4) x.t = tInteger; break; }
                    case bRound: case bTrunc: if (n) break; if (!isReal(x.t)) { errorAt("This needs a number", w); break; } loadReal(x); call(b == bRound ? c_realRound : c_realTrunc); { const int r = getReg(); mov(r, 0); x = inReg(r, tLong); } break;
                    case bLength:
                        if (!wordy(x.t) && !letters(x.t)) { errorAt("Length needs some text", w); break; }
                        if (x.t->k == CHAR) { drop(x); x = number_(1, tInteger); break; }
                        if (c) { x = number_(int(strings[size_t(x.v)].size()), tInteger); break; }
                        textual(x); { const int q = baseOf(x), r = x.m == Item::IND || x.m == Item::REG ? x.r : getReg(); transfer(false, r, x.m == Item::REG ? x.r : q, x.m == Item::REG ? 0 : x.off, 1, false); x = inReg(r, tByte); x.t = tInteger; } break;
                    case bHi: case bLo: if (!n) { errorAt("This needs a whole number", w); break; } if (c) { x = number_(b == bHi ? x.v >> 8 & 255 : x.v & 255, tInteger); break; } loadUp(x); if (b == bHi) emit(dp(MOV, x.r, 0, uint32_t(x.r) | 8 << 7 | 1 << 5, false)); emit(dp(AND_, x.r, x.r, 255, true)); x.t = tByte; x.s = nullptr; break;
                    case bSwap: if (!n) { errorAt("This needs a whole number", w); break; } loadUp(x); cut(x.r, tWord); emit(dp(ORR, x.r, x.r, uint32_t(x.r) | 16 << 7, false)); emit(dp(MOV, x.r, 0, uint32_t(x.r) | 8 << 7 | 1 << 5, false)); if (!x.t->isSigned) { cut(x.r, tWord); x.t = tWord; } else { cut(x.r, tInteger); x.t = tInteger; } x.s = nullptr; break;
                    case bAssigned: if (x.t->k != PTR && x.t->k != PROC) { errorAt("This needs a pointer", w); break; } loadUp(x); compareWith(x.r, 0); freeReg(x.r); x = true_(NE); break;
                    default: errorAt("This doesn't give a value", at); break;
                }
            }
        }
        need(')');
        return x;
    }
    // Whether anything since then has to be left where it is, because of a branch that's still waiting. (Nothing that only finds
    // a variable does, unless there's something true or false in it.)
    bool usedByBranches(int n) { for (int i = n; i < here(); i++) if ((code()[size_t(i)] >> 24 & 15) == 10 || (code()[size_t(i)] >> 24 & 15) == 11) return true; return false; }
