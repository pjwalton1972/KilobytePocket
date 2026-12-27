// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of compiler.cpp: working things out.

    Item number_(int32_t v, Type* t) { Item x; x.m = Item::CONST; x.t = t; x.v = v; return x; }
    Item inReg(int r, Type* t) { Item x; x.m = Item::REG; x.t = t; x.r = r; return x; }
    Item true_(int cc) { Item x; x.m = Item::COND; x.t = tBool; x.cc = cc; return x; }
    Type* typeOf(int64_t v) { return v >= -32768 && v <= 32767 ? tInteger : v >= 0 && v <= 65535 ? tWord : tLong; }

    // Before something else is worked out: x has to be somewhere that it won't be disturbed.
    void hold(Item& x) {
        if (x.m == Item::CONST || x.m == Item::PROCEDURE || bad) return;
        if (isReal(x.t)) { loadReal(x); pushPair(); x.m = Item::PUSHED; return; }
        if (!inRegister(x.t)) { if (x.m != Item::IND) return; address(x); } else loadUp(x);
        if (spare() < 2) { push(x.r); freeReg(x.r); x.m = Item::PUSHED; }
    }
    // Which register it's in now, having been held. r3 if it had to wait on the stack.
    int back(Item& x) { if (x.m == Item::PUSHED) { pop(3); x.m = Item::REG; x.r = 3; return 3; } loadUp(x); return x.r; }
    void drop(Item& x) { if (x.m == Item::REG && x.r > 3) freeReg(x.r); else if (x.m == Item::IND) freeReg(x.r); }

    // Text of any sort, as a string somewhere.
    void textual(Item& x) {
        if (x.t->k == STR) return;
        if (x.t->k == CHAR) {
            if (x.m == Item::CONST) { asString(x); return; }
            loadUp(x);
            Item t = tempItem(tString); locals -= 252; most = std::max(most, locals); t.off = -locals;       // (it only needs 4)
            emit(dp(MOV, IP, 0, 1, true));
            transfer(true, IP, FRAME, t.off, 1, false);
            if (t.off + 1 < -4095) { add(3, FRAME, t.off); transfer(true, x.r, 3, 1, 1, false); } else transfer(true, x.r, FRAME, t.off + 1, 1, false);
            freeReg(x.r);
            x = t;
            return;
        }
        if (letters(x.t)) {
            const int n = int(x.t->size);
            address(x);
            Item t = tempItem(tString);
            mov(1, x.r); freeReg(x.r); load(2, uint32_t(n)); add(0, FRAME, t.off); call(c_stringOfArray);
            t.own = true; x = t;
            return;
        }
        error("Some text was expected here");
    }

    Item expression() {
        Item x = simple();
        while ((tok == SYMBOL && (sym == '=' || sym == '<' || sym == '>' || sym == NE_ || sym == LE_ || sym == GE_)) || is(IN)) {
            if (++deep > 60) { error("This goes too deep"); break; }
            if (is(IN)) { next(); Item y; if (x.m != Item::CONST) hold(x); y = simple(); x = isIn(x, y); deep--; continue; }
            const int o = sym;
            next();
            const int cc = o == '=' ? EQ : o == NE_ ? NE : o == '<' ? LT : o == '>' ? GT : o == LE_ ? LE : GE;
            hold(x);
            Item y = simple();
            x = compared(x, y, cc);
            deep--;
        }
        return x;
    }
    int deep = 0;
    static int swapped(int cc) { return cc == LT ? GT : cc == GT ? LT : cc == LE ? GE : cc == GE ? LE : cc == HI ? CC_ : cc == CC_ ? HI : cc == LS ? CS : cc == CS ? LS : cc; }
    static bool holds(int cc, int64_t a) { return cc == EQ ? a == 0 : cc == NE ? a != 0 : cc == LT ? a < 0 : cc == GT ? a > 0 : cc == LE ? a <= 0 : a >= 0; }

    Item compared(Item& x, Item& y, int cc) {
        if (bad) return true_(EQ);
        Type *a = x.t, *b = y.t;
        if (isReal(a) || isReal(b)) {
            if ((!isReal(a) && a->k != INT) || (!isReal(b) && b->k != INT)) { error("These two can't be compared"); return true_(EQ); }
            if (x.m == Item::CONST && y.m == Item::CONST) { const double p = isReal(a) ? x.d : x.v, q = isReal(b) ? y.d : y.v; return number_(holds(cc, p < q ? -1 : p > q), tBool); }
            bothReal(x, y);
            call(c_realCompare); compareWith(0, 0);
            return true_(cc);
        }
        if (a->k == SETT && b->k == SETT) return setsCompared(x, y, cc);
        if (inRegister(a) && inRegister(b)) {
            if (!fits(a, b) && !fits(b, a)) { error("These two can't be compared"); return true_(EQ); }
            if (x.m == Item::CONST && y.m == Item::CONST) return number_(holds(cc, int64_t(x.v) - y.v), tBool);
            if (a->k == PTR && cc != EQ && cc != NE) cc = cc == LT ? CC_ : cc == GT ? HI : cc == LE ? LS : CS;
            if (y.m == Item::CONST) { const int r = back(x); compareWith(r, y.v); drop(x); return true_(cc); }
            if (x.m == Item::CONST) { loadUp(y); compareWith(y.r, x.v); drop(y); return true_(swapped(cc)); }
            loadUp(y);
            const int r = back(x);
            opReg(CMP, 0, r, y.r); drop(x); drop(y);
            return true_(cc);
        }
        if ((wordy(a) || letters(a)) && (wordy(b) || letters(b))) {
            if (x.m == Item::CONST && y.m == Item::CONST) { textual(x); textual(y); const int k = strings[size_t(x.v)].compare(strings[size_t(y.v)]); return number_(holds(cc, k), tBool); }
            if (x.m == Item::PUSHED && a->k == CHAR) { const int r = getReg(); pop(r); x = inReg(r, a); }
            textual(y);
            // Nothing at all is quick to compare with.
            if (y.m == Item::CONST && strings[size_t(y.v)].empty() && x.t->k == STR && (cc == EQ || cc == NE)) { if (x.m == Item::PUSHED || x.m == Item::REG) { const int r = back(x); transfer(false, IP, r, 0, 1, false); drop(x); } else { const int o = baseOf(x); transfer(false, IP, o, x.off, 1, false); drop(x); } compareWith(IP, 0); return true_(cc); }
            hold(y);
            textual(x);
            if (x.m == Item::PUSHED && y.m == Item::PUSHED) { pop(1); pop(0); }
            else { Item p = x, q = y; if (q.m == Item::PUSHED) { pop(1); q.m = Item::NONE; } else if (q.m != Item::REG) address(q); if (p.m == Item::PUSHED) { pop(0); } else { if (p.m != Item::REG) address(p); mov(0, p.r); drop(p); } if (q.m != Item::NONE) { mov(1, q.r); drop(q); } }
            call(c_stringCompare); compareWith(0, 0);
            return true_(cc);
        }
        if (a->k == PROC && b->k == PROC) { loadUp(y); const int r = back(x); opReg(CMP, 0, r, y.r); drop(x); drop(y); return true_(cc); }
        error("These two can't be compared");
        return true_(EQ);
    }

    // Both of two numbers as reals: the first in r0 and r1, and the second in r2 and r3. x has been held.
    void bothReal(Item& x, Item& y) {
        loadReal(y);
        if (x.m == Item::PUSHED && isReal(x.t)) { mov(2, 0); mov(3, 1); popPair(0); return; }
        if (x.m == Item::CONST) { mov(2, 0); mov(3, 1); uint32_t w[2]; const double d = isReal(x.t) ? x.d : x.v; memcpy(w, &d, 8); load(0, w[0]); load(1, w[1]); return; }
        // It was a whole number until now.
        if (x.m == Item::PUSHED) { pop(3); pushPair(); mov(0, 3); } else { pushPair(); mov(0, x.r); drop(x); }
        call(c_realFromInt);
        popPair(2);
    }

    Item simple() {
        Item x;
        if (is('-') || is('+')) {
            const bool minus = sym == '-';
            next();
            x = term();
            if (minus) x = negated(x);
            else if (x.t->k != INT && !isReal(x.t)) error("A number was expected here");
        } else x = term();
        while ((tok == SYMBOL && (sym == '+' || sym == '-')) || is(OR) || is(XOR)) {
            const int o = is(OR) ? 'o' : is(XOR) ? 'x' : sym;
            next();
            x = combined(x, o);
        }
        return x;
    }
    Item term() {
        Item x = factor();
        while ((tok == SYMBOL && (sym == '*' || sym == '/')) || (tok == WORD && (word == DIV || word == MOD || word == AND || word == SHL || word == SHR))) {
            const int o = tok == SYMBOL ? sym : word == DIV ? 'd' : word == MOD ? 'm' : word == AND ? 'a' : word == SHL ? 'l' : 'r';
            next();
            x = combined(x, o);
        }
        return x;
    }
    Item negated(Item x) {
        if (isReal(x.t)) { if (x.m == Item::CONST) { x.d = -x.d; return x; } loadReal(x); emit(dp(EOR, 1, 1, 0x102, true)); return x; }
        if (x.t->k != INT) { error("A number was expected here"); return x; }
        if (x.m == Item::CONST) { x.v = int32_t(0u - uint32_t(x.v)); x.t = typeOf(x.v); return x; }
        loadUp(x); emit(dp(RSB, x.r, x.r, 0, true)); x.t = x.t->size == 4 ? tLong : tInteger;
        return x;
    }

    Item combined(Item x, int o) {
        // And and or leave off as soon as they know.
        if (x.t->k == BOOL && (o == 'a' || o == 'o') && !whole) {
            if (x.m == Item::CONST) { const bool settled = (o == 'a') != (x.v != 0); const int n = here(); const uint32_t used = inUse; Item y = o == 'a' ? factor() : term(); if (y.t->k != BOOL) error("This has to be true or false"); if (!settled) return y; if (y.m == Item::REG || y.m == Item::IND) inUse = used; (void)n; if (y.m == Item::COND) { fix(y.yes, here()); fix(y.no, here()); } return x; }
            condition(x);
            if (o == 'a') { x.no = branch(x.cc ^ 1, x.no); fix(x.yes, here()); x.yes = 0; Item y = factor(); condition(y); y.no = joined(x.no, y.no); return y; }
            x.yes = branch(x.cc, x.yes); fix(x.no, here()); x.no = 0;
            Item y = term();
            condition(y); y.yes = joined(x.yes, y.yes);
            return y;
        }
        const size_t at = from;
        hold(x);
        Item y = o == '+' || o == '-' || o == 'o' || o == 'x' ? term() : factor();
        if (bad) return x;
        Type *a = x.t, *b = y.t;
        if (o == '+' && (wordy(a) || letters(a)) && (wordy(b) || letters(b))) return added(x, y);
        if (a->k == SETT && b->k == SETT) return setsCombined(x, y, o);
        if (o == '/' || ((isReal(a) || isReal(b)) && (o == '+' || o == '-' || o == '*'))) {
            if ((!isReal(a) && a->k != INT) || (!isReal(b) && b->k != INT)) { errorAt("Numbers were expected here", at); return x; }
            if (x.m == Item::CONST && y.m == Item::CONST) {
                const double p = isReal(a) ? x.d : x.v, q = isReal(b) ? y.d : y.v;
                if (o == '/' && q == 0) { errorAt("This divides by nothing", at); return x; }
                x.t = tReal; x.d = o == '+' ? p + q : o == '-' ? p - q : o == '*' ? p * q : p / q;
                return x;
            }
            bothReal(x, y);
            call(o == '+' ? c_realAdd : o == '-' ? c_realSubtract : o == '*' ? c_realMultiply : c_realDivide);
            Item r; r.m = Item::ACC; r.t = tReal;
            return r;
        }
        const bool logic = a->k == BOOL && b->k == BOOL && (o == 'a' || o == 'o' || o == 'x');
        if (!logic && (a->k != INT || b->k != INT)) { errorAt("These don't go together", at); return x; }
        Type* t = logic ? tBool : a->size == 4 || b->size == 4 ? tLong : tInteger;
        if (o == 'l' || o == 'r') t = a->size == 4 ? tLong : a->isSigned || a->size == 1 ? tInteger : tWord;
        if (x.m == Item::CONST && y.m == Item::CONST) {
            const int64_t p = x.v, q = y.v;
            int64_t v = 0;
            switch (o) {
                case '+': v = p + q; break; case '-': v = p - q; break; case '*': v = p * q; break;
                case 'd': case 'm': if (!q) { errorAt("This divides by nothing", at); return x; } v = o == 'd' ? p / q : p % q; break;
                case 'a': v = p & q; break; case 'o': v = p | q; break; case 'x': v = p ^ q; break;
                case 'l': v = q > 31 || q < 0 ? 0 : int32_t(uint32_t(p) << q); break;
                case 'r': v = q > 31 || q < 0 ? 0 : (a->size == 2 && p < 0 ? uint32_t(p) & 0xFFFF : uint32_t(p)) >> q; break;
            }
            Item r = number_(int32_t(v), logic ? tBool : typeOf(int32_t(v)));
            return r;
        }
        // Whichever's a constant goes second, if that makes no difference.
        if (x.m == Item::CONST && (o == '+' || o == '*' || o == 'a' || o == 'o' || o == 'x')) { std::swap(x, y); loadUp(x); std::swap(a, b); }
        if (y.m == Item::CONST) { const int r = back(x); int to = r; if (r == 3) { to = getReg(); mov(to, 3); } x = inReg(to, t); byConstant(to, o, y.v, a); return x; }
        loadUp(y);
        if (x.m == Item::CONST) {
            uint32_t e;
            if (o == '-' && imm(uint32_t(x.v), e)) { emit(dp(RSB, y.r, y.r, e, true)); y.t = t; return y; }
            load(3, uint32_t(x.v)); x.m = Item::REG; x.r = 3;
        }
        const int p = back(x), q = y.r;
        switch (o) {
            case '+': opReg(ADD, q, p, q); break;
            case '-': opReg(SUB, q, p, q); break;
            case 'a': opReg(AND_, q, p, q); break;
            case 'o': opReg(ORR, q, p, q); break;
            case 'x': opReg(EOR, q, p, q); break;
            case '*': emit(0xE0000090 | uint32_t(q) << 16 | uint32_t(q) << 8 | uint32_t(p)); break;
            case 'l': emit(dp(MOV, q, 0, uint32_t(p) | uint32_t(q) << 8 | 1 << 4, false)); if (a->size == 2 && !a->isSigned) cut(q, tWord); break;
            case 'r': { int s = p; if (a->isSigned && a->size <= 2) { emit(dp(MOV, IP, 0, uint32_t(p) | 16 << 7, false)); emit(dp(MOV, IP, 0, IP | 16 << 7 | 1 << 5, false)); s = IP; } emit(dp(MOV, q, 0, uint32_t(s) | uint32_t(q) << 8 | 3 << 4, false)); break; }
            case 'd': case 'm': compareWith(q, 0); link(errors[3], EQ); mov(0, p); mov(1, q); call(o == 'd' ? c_divide : c_modulo); mov(q, 0); break;
        }
        drop(x);
        y.t = t; y.m = Item::REG;
        return y;
    }
    // Only as much of what's in r as t can have.
    void cut(int r, Type* t) {
        if (t->size >= 4) return;
        if (t->size == 1 && !t->isSigned) { emit(dp(AND_, r, r, 255, true)); return; }
        const uint32_t n = 32 - t->size * 8;
        emit(dp(MOV, r, 0, uint32_t(r) | n << 7, false)); emit(dp(MOV, r, 0, uint32_t(r) | n << 7 | (t->isSigned ? 2u : 1u) << 5, false));
    }
    static int power(uint32_t v) { if (!v || v & (v - 1)) return -1; int n = 0; while (v >>= 1) n++; return n; }
    // r = r o v
    void byConstant(int r, int o, int32_t v, Type* a) {
        uint32_t e;
        auto shift = [&](int kind, int n) { emit(dp(MOV, r, 0, uint32_t(r) | uint32_t(n) << 7 | uint32_t(kind) << 5, false)); };
        const bool never = !a->isSigned && a->size < 4 && a->k == INT;                       // less than nothing
        switch (o) {
            case '+': add(r, r, v); return;
            case '-': add(r, r, int32_t(0u - uint32_t(v))); return;
            case 'a': if (imm(uint32_t(v), e)) emit(dp(AND_, r, r, e, true)); else if (imm(~uint32_t(v), e)) emit(dp(BIC, r, r, e, true)); else { load(IP, uint32_t(v)); opReg(AND_, r, r, IP); } return;
            case 'o': case 'x': { const Op op = o == 'o' ? ORR : EOR; if (imm(uint32_t(v), e)) emit(dp(op, r, r, e, true)); else { load(IP, uint32_t(v)); opReg(op, r, r, IP); } return; }
            case 'l': if (v < 0 || v > 31) load(r, 0); else if (v) { shift(0, v); if (a->size == 2 && !a->isSigned) cut(r, tWord); } return;
            case 'r':
                if (v < 0 || v > 31) { load(r, 0); return; }
                if (a->isSigned && a->size <= 2) { shift(0, 16); if (v < 16) shift(1, 16 + v); else load(r, 0); return; }
                if (v) shift(1, v);
                return;
            case '*': {
                const int n = power(uint32_t(v));
                if (n >= 0) { if (n) shift(0, n); return; }
                const int m = power(uint32_t(v) - 1), k = power(uint32_t(v) + 1);
                if (m > 0) { emit(dp(ADD, r, r, uint32_t(r) | uint32_t(m) << 7, false)); return; }
                if (k > 0) { emit(dp(RSB, r, r, uint32_t(r) | uint32_t(k) << 7, false)); return; }
                load(IP, uint32_t(v));
                emit(0xE0000090 | uint32_t(r) << 16 | uint32_t(r) << 8 | IP);
                return;
            }
            case 'd': case 'm': {
                if (!v) { error("This divides by nothing"); return; }
                const int n = power(uint32_t(v));
                if (v == 1) { if (o == 'm') load(r, 0); return; }
                if (v == -1) { if (o == 'm') load(r, 0); else emit(dp(RSB, r, r, 0, true)); return; }
                if (n > 0 && n < 31 && never) { if (o == 'd') shift(1, n); else byConstant(r, 'a', v - 1, tLong); return; }
                if (n > 0 && n < 31) {
                    emit(dp(MOV, 3, 0, uint32_t(r) | 31 << 7 | 2 << 5, false));                          // all ones if it's less than nothing
                    emit(dp(ADD, 3, r, 3 | uint32_t(32 - n) << 7 | 1 << 5, false));
                    if (o == 'd') { emit(dp(MOV, r, 0, 3 | uint32_t(n) << 7 | 2 << 5, false)); return; }
                    emit(dp(MOV, 3, 0, 3 | uint32_t(n) << 7 | 1 << 5, false)); emit(dp(SUB, r, r, 3 | uint32_t(n) << 7, false));
                    return;
                }
                // Dividing is slow, and multiplying by what's nearly its reciprocal isn't.
                const uint32_t d = uint32_t(v < 0 ? -int64_t(v) : v);
                const uint32_t two31 = 0x80000000u, t = two31 + (uint32_t(v) >> 31), anc = t - 1 - t % d;
                int p = 31;
                uint32_t q1 = two31 / anc, r1 = two31 - q1 * anc, q2 = two31 / d, r2 = two31 - q2 * d, delta;
                do { p++; q1 *= 2; r1 *= 2; if (r1 >= anc) { q1++; r1 -= anc; } q2 *= 2; r2 *= 2; if (r2 >= d) { q2++; r2 -= d; } delta = d - r2; } while (q1 < delta || (q1 == delta && !r1));
                int32_t magic = int32_t(q2 + 1);
                if (v < 0) magic = int32_t(0u - uint32_t(magic));
                load(2, uint32_t(magic));
                emit(0xE0C00090 | 3 << 16 | uint32_t(IP) << 12 | 2 << 8 | uint32_t(r));                  // smull ip, r3, r, r2
                if (v > 0 && magic < 0) opReg(ADD, 3, 3, r);
                if (v < 0 && magic > 0) opReg(SUB, 3, 3, r);
                if (p > 32) emit(dp(MOV, 3, 0, 3 | uint32_t(p - 32) << 7 | 2 << 5, false));
                emit(dp(ADD, 3, 3, 3 | 31 << 7 | 1 << 5, false));
                if (o == 'd') { mov(r, 3); return; }
                load(2, uint32_t(v));
                emit(0xE0000090 | uint32_t(IP) << 16 | 2 << 8 | 3);
                opReg(SUB, r, r, IP);
                return;
            }
        }
    }

    Item added(Item& x, Item& y) {                   // one lot of text and then another
        if (x.m == Item::CONST && y.m == Item::CONST) { textual(x); textual(y); std::string s = strings[size_t(x.v)] + strings[size_t(y.v)]; if (s.size() > 255) error("This text is too long"); strings.push_back(s); stringAt.push_back(-1); x.v = int(strings.size()) - 1; return x; }
        const bool one = y.t->k == CHAR && y.m != Item::CONST;
        if (one) loadUp(y); else { textual(y); if (y.m == Item::IND) address(y); }
        if (!x.own) {
            if (x.m == Item::PUSHED) { const int r = getReg(); pop(r); x = inReg(r, x.t); }
            const bool alone = x.t->k == CHAR && x.m != Item::CONST;
            Item t = tempItem(tString);
            if (alone) { loadUp(x); emit(dp(MOV, IP, 0, 1, true)); add(3, FRAME, t.off); transfer(true, IP, 3, 0, 1, false); transfer(true, x.r, 3, 1, 1, false); drop(x); }
            else { textual(x); if (x.own) { locals -= 256; t = x; } else { address(x); mov(1, x.r); drop(x); add(0, FRAME, t.off); load(2, 255); call(c_stringCopy); } }
            t.own = true;
            x = t;
        }
        if (one) { mov(1, y.r); drop(y); add(0, FRAME, x.off); call(c_stringAddChar); }
        else { address(y); mov(1, y.r); drop(y); add(0, FRAME, x.off); load(2, 255); call(c_stringAdd); }
        return x;
    }

    // ------------------------------------------------ sets

    static bool small(const Type* t) { return t->size <= 4; }
    int newSet() { sets.emplace_back(32, 0); setAt.push_back(-1); return int(sets.size()) - 1; }
    static bool fitsWord(const std::vector<uint8_t>& s) { for (size_t i = 4; i < 32; i++) if (s[i]) return false; return true; }
    // As one word, or as 32 bytes somewhere.
    void setAs(Item& x, bool word_) {
        if (word_ == small(x.t)) return;
        if (x.m == Item::CONST) { Type* t = newType(SETT, word_ ? 4 : 32, 4); t->base = x.t->base; x.t = t; return; }
        if (word_) { if (x.m == Item::PUSHED) { const int r = getReg(); pop(r); x = inReg(r, x.t); } if (x.m == Item::REG) x.m = Item::IND, x.off = 0; Type* t = newType(SETT, 4, 4); t->base = x.t->base; x.t = t; return; }
        loadUp(x);
        Type* b = x.t->base;
        Item t = tempItem(tSetOfAny);
        mov(1, x.r); drop(x); add(0, FRAME, t.off); call(c_setOfWord);
        t.t = newType(SETT, 32, 4); t.t->base = b;
        x = t;
    }
    // The same size as each other: a word if either's one, and the other's no more than that.
    bool setsAlike(Item& x, Item& y) {
        const bool w = small(x.t) && small(y.t), a = small(x.t) && !small(y.t) && y.m == Item::CONST && fitsWord(sets[size_t(y.v)]), b = small(y.t) && !small(x.t) && x.m == Item::CONST && fitsWord(sets[size_t(x.v)]);
        if (w || a || b) { setAs(x, true); setAs(y, true); return true; }
        setAs(y, false); if (!small(x.t)) return false;
        if (y.m == Item::IND) address(y);
        setAs(x, false);
        return false;
    }
    void setAddresses(Item& x, Item& y, int first) {
        if (y.m != Item::REG) address(y);
        if (x.m == Item::PUSHED) { pop(first); } else { if (x.m != Item::REG) address(x); mov(first, x.r); drop(x); }
        mov(first + 1, y.r); drop(y);
    }
    Item setsCombined(Item& x, Item& y, int o) {
        if (o != '+' && o != '-' && o != '*') { error("Sets don't do that"); return x; }
        if (!fits(x.t, y.t)) { error("These are sets of different things"); return x; }
        Type* b = x.t->base ? x.t->base : y.t->base;
        if (x.m == Item::CONST && y.m == Item::CONST) { const int n = newSet(); for (size_t i = 0; i < 32; i++) { const uint8_t p = sets[size_t(x.v)][i], q = sets[size_t(y.v)][i]; sets[size_t(n)][i] = o == '+' ? p | q : o == '-' ? p & ~q : p & q; } x.v = n; x.t = newType(SETT, 32, 4); x.t->base = b; return x; }
        if (setsAlike(x, y)) {
            loadUp(y);
            const int p = back(x);
            opReg(o == '+' ? ORR : o == '*' ? AND_ : BIC, y.r, p, y.r);
            drop(x);
            y.t = newType(SETT, 4, 4); y.t->base = b;
            return y;
        }
        Item t = tempItem(tSetOfAny);
        setAddresses(x, y, 1);
        add(0, FRAME, t.off);
        call(o == '+' ? c_setUnion : o == '-' ? c_setDifference : c_setMeet);
        t.t = newType(SETT, 32, 4); t.t->base = b;
        return t;
    }
    Item setsCompared(Item& x, Item& y, int cc) {
        if (cc == LT || cc == GT) { error("Sets are compared with =, <>, <= or >="); return true_(EQ); }
        if (!fits(x.t, y.t)) { error("These are sets of different things"); return true_(EQ); }
        if (setsAlike(x, y)) {
            loadUp(y);
            const int p = back(x);
            if (cc == EQ || cc == NE) opReg(CMP, 0, p, y.r);
            else { emit(dp(BIC, IP, cc == LE ? p : y.r, uint32_t(cc == LE ? y.r : p), false, AL, true)); cc = EQ; }
            drop(x); drop(y);
            return true_(cc);
        }
        setAddresses(x, y, 0);
        if (cc == GE) { mov(2, 0); mov(0, 1); mov(1, 2); }
        call(cc == EQ || cc == NE ? c_setEqual : c_setWithin);
        compareWith(0, 0);
        return true_(cc == NE ? EQ : NE);
    }
    Item isIn(Item& x, Item& y) {
        if (bad) return true_(EQ);
        if (y.t->k != SETT || !ordinal(x.t)) { error("IN needs something that can be counted, and a set"); return true_(EQ); }
        if (y.t->base && rootOf(y.t->base) != rootOf(x.t) && !(y.t->base->k == x.t->k && x.t->k != ENUM)) { error("That can't be in this set"); return true_(EQ); }
        if (x.m == Item::CONST && y.m == Item::CONST) return number_(x.v >= 0 && x.v < 256 && sets[size_t(y.v)][size_t(x.v) >> 3] >> (x.v & 7) & 1, tBool);
        if (y.m == Item::CONST && !small(y.t) && fitsWord(sets[size_t(y.v)])) setAs(y, true);
        // One run of things, such as '0'..'9', is only a matter of where it begins and ends.
        if (y.m == Item::CONST) {
            const auto& s = sets[size_t(y.v)];
            int a = -1, b = -1; bool run = true;
            for (int i = 0; i < 256; i++) if (s[size_t(i) >> 3] >> (i & 7) & 1) { if (a < 0) a = i; else if (b != i - 1) run = false; b = i; }
            if (run) { const int r = back(x); if (a < 0) { opReg(CMP, 0, r, r); drop(x); return true_(NE); } emit(dp(SUB, IP, r, uint32_t(a), true)); drop(x); compareWith(IP, b - a); return true_(LS); }
        }
        if (small(y.t)) {
            loadUp(y);
            const int p = back(x);
            emit(dp(CMP, 0, p, 32, true)); emit(dp(MOV, IP, 0, 0, true, CS)); emit(dp(MOV, IP, 0, uint32_t(y.r) | uint32_t(p) << 8 | 3 << 4, false, CC_));
        } else {
            if (y.m != Item::REG) address(y);
            const int p = back(x);
            emit(dp(CMP, 0, p, 0xC01, true));        // 256
            emit(dp(MOV, IP, 0, 0, true, CS));
            emit(uint32_t(CC_) << 28 | 0x07D00000 | uint32_t(y.r) << 16 | uint32_t(IP) << 12 | 3 << 7 | 1 << 5 | uint32_t(p));      // ldrccb ip, [y, p, lsr #3]
            emit(dp(AND_, 2, p, 7, true)); emit(dp(MOV, IP, 0, IP | 2 << 8 | 3 << 4, false));
        }
        emit(dp(TST, 0, IP, 1, true));
        drop(x); drop(y);
        return true_(NE);
    }
    Item setOf() {                                   // [a, b..c]
        next();
        const int n = newSet();
        Type* base = nullptr;
        Item t; bool made = false;
        while (!is(']') && !bad) {
            const size_t at = from;
            Item a = expression();
            if (!ordinal(a.t)) { errorAt("This can't be in a set", at); break; }
            if (!base) base = rootOf(a.t); else if (rootOf(a.t) != base && !(base->k == INT && a.t->k == INT)) { errorAt("These aren't the same sort of thing", at); break; }
            Item b = a;
            const bool two = is(DOTS);
            if (two) { next(); hold(a); b = expression(); if (!fits(a.t, b.t)) { errorAt("These aren't the same sort of thing", at); break; } }
            if (a.m == Item::CONST && b.m == Item::CONST) {
                if (a.v < 0 || b.v > 255) { errorAt("A set can only have things from 0 to 255", at); break; }
                for (int i = a.v; i <= b.v; i++) sets[size_t(n)][size_t(i) >> 3] |= uint8_t(1 << (i & 7));
            } else {
                if (!made) { made = true; t = tempItem(tSetOfAny); waitingSets.push_back({here(), n, t.off}); for (int i = 0; i < 9; i++) emit(NOP); }
                loadUp(b);
                if (two) { const int p = back(a); mov(1, p); drop(a); } else mov(1, b.r);
                mov(2, b.r); drop(b);
                add(0, FRAME, t.off);
                call(c_setAdd);
            }
            if (!take(',')) break;
        }
        need(']');
        Type* s = newType(SETT, 32, 4); s->base = base;
        if (!made) { Item x = number_(n, s); return x; }
        // Now it's known what's always in it, so that's put there to begin with.
        const auto w = waitingSets.back(); waitingSets.pop_back();
        const int end = here();
        const auto was = code();
        code().resize(size_t(w.at));
        add(0, FRAME, w.off); add(1, DATA, setData(n)); load(2, 32); call(c_copyBytes);
        while (here() < w.at + 9) emit(NOP);
        if (here() > w.at + 9) { error("This is too complicated to work out in one go"); return t; }
        for (int i = w.at + 9; i < end; i++) emit(was[size_t(i)]);
        t.t = s;
        return t;
    }
    struct Waiting { int at, set, off; };
    std::vector<Waiting> waitingSets;

    // ------------------------------------------------ the smallest pieces

    Item constant() { return expression(); }

    Item factor() {
        Item x;
        if (++deep > 60) { error("This goes too deep"); deep--; return number_(0, tInteger); }
        struct Up { int& d; ~Up() { d--; } } up{deep};
        switch (tok) {
            case NUMBER: x = number_(int32_t(number), typeOf(number > INT32_MAX ? int32_t(uint32_t(number)) : number)); if (number > INT32_MAX) { x.t = tReal; x.d = double(number); } next(); return x;
            case REAL_: x.m = Item::CONST; x.t = tReal; x.d = real; next(); return x;
            case TEXT:
                if (text.size() == 1) x = number_(uint8_t(text[0]), tChar);
                else { strings.push_back(text); stringAt.push_back(-1); x = number_(int(strings.size()) - 1, tString); }
                next(); return x;
            case SYMBOL:
                if (sym == '(') { next(); x = expression(); need(')'); if (x.t->k == PTR || x.t->k == OBJ || x.t->k == REC) return suffixes(x); return x; }
                if (sym == '[') return setOf();
                if (sym == '@') {
                    next();
                    if (tok == IDENT) if (Sym* s = lookup(name); s && s->c == PROCEDURE_ && !s->p->of) { next(); return procedureValue(s->p, tPointer); }
                    x = variable();
                    if (x.misplaced) error("This is packed, so it can't be pointed at");
                    address(x); x.t = tPointer; return x;
                }
                if (sym == '-') { next(); return negated(factor()); }
                if (sym == '+') { next(); return factor(); }
                break;
            case WORD:
                if (word == NIL) { next(); return number_(0, tNil); }
                if (word == NOT) {
                    next(); x = factor();
                    if (x.t->k == BOOL) { if (x.m == Item::CONST) { x.v = !x.v; return x; } condition(x); x.cc ^= 1; std::swap(x.yes, x.no); return x; }
                    if (x.t->k != INT) { error("This can't be turned round"); return x; }
                    if (x.m == Item::CONST) { x.v = ~x.v; if (x.t->size == 2 && !x.t->isSigned) x.v &= 0xFFFF; x.t = typeOf(x.v); return x; }
                    loadUp(x); opReg(MVN, x.r, 0, x.r);
                    if (!x.t->isSigned) cut(x.r, x.t);
                    return x;
                }
                if (word == STRING) { next(); need('('); x = expression(); need(')'); return cast(tString, x); }
                if (word == INHERITED) return variable(true);
                break;
            case IDENT: return variable(true);
            default: break;
        }
        wanted("A value");
        return number_(0, tInteger);
    }

    Item procedureValue(Proc* p, Type* t) {
        if (p->level > 1 || p->ext >= 0 || p->of) { error("Only a procedure of your own, that isn't inside another, can be used like this"); return number_(0, tPointer); }
        const int r = getReg();
        // Where it is isn't known until the end, perhaps: it's told in the data.
        align(4);
        const int at = int(out.data.size());
        out.data.append(4, '\0');
        places.push_back({p, at});
        transfer(false, r, DATA, at, 4, false);
        return inReg(r, t);
    }
    std::vector<std::pair<Proc*, int>> places;

    Item cast(Type* t, Item& x) {
        if (sameType(t, x.t)) { x.t = t; return x; }
        const bool there = x.m == Item::VAR || x.m == Item::IND;
        if (there && x.t->size == t->size && !(isReal(x.t) != isReal(t) && inRegister(t))) { x.t = t; return x; }
        if ((ordinal(t) || t->k == PTR) && (ordinal(x.t) || x.t->k == PTR || x.t->k == PROC)) {
            if (x.m == Item::CONST) { const uint32_t n = t->size; x.v = n == 1 ? t->isSigned ? int8_t(x.v) : uint8_t(x.v) : n == 2 ? t->isSigned ? int16_t(x.v) : uint16_t(x.v) : x.v; if (t->k == BOOL) x.v = x.v != 0; x.t = t; return x; }
            const uint32_t was = x.t->size; const bool s = x.t->isSigned;
            loadUp(x);
            if (t->size < was || (t->size == was && t->isSigned != s) || (x.t->k == INT && t->size < 4)) cut(x.r, t);
            x.t = t;
            return x;
        }
        if (t->k == STR && (wordy(x.t) || letters(x.t))) { textual(x); return x; }
        if (isReal(t) && x.t->k == INT) { loadReal(x); return x; }
        error("One of these can't be made into the other");
        x.t = t;
        return x;
    }

    // ------------------------------------------------ variables, and what's called by name

    struct Within { Type* t; Item at; };
    std::vector<Within> withs;

    Item symbol(Sym* s) {
        Item x;
        x.t = s->t; x.s = s;
        switch (s->c) {
            case CONSTANT: x.m = Item::CONST; x.v = s->v; x.d = s->d; break;
            case VARIABLE: x.m = Item::VAR; x.level = s->level; x.off = s->v; x.fixed = s->fixed; break;
            case VARPARAM: {                         // where it is is what's there
                Item p; p.m = Item::VAR; p.t = tPointer; p.level = s->level; p.off = s->v;
                loadUp(p);
                x.m = Item::IND; x.r = p.r; x.fixed = s->fixed;
                break;
            }
            case PROCEDURE_: x.m = Item::PROCEDURE; break;
            default: error("This can't be used here"); x = number_(0, tInteger); break;
        }
        return x;
    }
    Item field(Item x, Sym* f) {                     // of what's at x
        if (x.m == Item::REG) { x.m = Item::IND; x.off = 0; }
        x.off += f->v; x.t = f->t; x.s = f; x.own = false;
        if (f->t->align > 1 && (uint32_t(x.off) % f->t->align || x.misplaced)) x.misplaced = x.m == Item::VAR && !x.misplaced ? true : x.misplaced || uint32_t(f->v) % f->t->align;
        return x;
    }

    // Anything that begins with a name. value: it's for what it has, so a function is called.
    Item variable(bool value = false) {
        Item x;
        if (is(INHERITED)) {
            next();
            if (!method || !method->of->parent) { error("There's nothing for this to have come from"); return number_(0, tInteger); }
            Sym* s = member(method->of->parent, name);
            if (!s || s->c != PROCEDURE_) { error("There's nothing called that in what this came from"); return number_(0, tInteger); }
            next();
            Item self = symbol(selfHere());
            return suffixes(invoke(s->p, &self, false), value);
        }
        if (tok != IDENT) { wanted("A name"); return number_(0, tInteger); }
        const size_t at = from;
        for (size_t i = withs.size(); i--;) if (Sym* f = member(withs[i].t, name)) {
            next();
            Item w = withs[i].at;
            if (w.m == Item::NONE) { w = Item(); Item p; p.m = Item::VAR; p.t = tPointer; p.level = HERE; p.off = withs[i].at.off; loadUp(p); w.m = Item::IND; w.r = p.r; w.off = 0; }
            w.t = withs[i].t;
            if (f->c == PROCEDURE_) return suffixes(invoke(f->p, &w, f->p->isVirtual, value, true), value);
            return suffixes(field(w, f), value);
        }
        Sym* s = lookup(name);
        if (method && (!s || s->level == 0) && name != "SELF") if (Sym* f = member(method->of, name)) {
            next();
            Item self = symbol(selfHere());
            if (f->c == PROCEDURE_) return suffixes(invoke(f->p, &self, f->p->isVirtual, value), value);
            return suffixes(field(self, f), value);
        }
        if (!s) { error("There's nothing called " + spelt); return number_(0, tInteger); }
        next();
        if (s->c == UNIT_) { need('.'); s = lookup(name); if (!s) { error("There's nothing called " + spelt); return number_(0, tInteger); } next(); }
        if (s->c == BUILTIN) { if (!value) { errorAt("A variable was expected here", at); return number_(0, tInteger); } return builtinFunction(s->v, at); }
        if (s->c == TYPE_) {
            if (s->t->k == OBJ && is('.')) {         // a procedure of something that this is built on
                next();
                Sym* f = member(s->t, name);
                if (!f || f->c != PROCEDURE_ || !method || !within(method->of, s->t)) { error("This can only be used in something built on " + s->name); return number_(0, tInteger); }
                next();
                Item self = symbol(selfHere());
                return suffixes(invoke(f->p, &self, false, value), value);
            }
            need('('); Item y = expression(); need(')');
            return suffixes(cast(s->t, y), value);
        }
        if (s->c == PROCEDURE_) {
            if (!value) { errorAt("A variable was expected here", at); return number_(0, tInteger); }
            if (wantsProcedure && !is('(')) return procedureValue(s->p, valueType(s->p));
            if (!s->p->result) { errorAt(s->name + " doesn't give a value", at); return number_(0, tInteger); }
            return suffixes(invoke(s->p, nullptr, false, true), true);
        }
        return suffixes(symbol(s), value);
    }
    bool wantsProcedure = false;                     // what's being worked out is to go in a procedure variable
    Type* valueType(Proc* p) { Type* t = newType(PROC, 4); t->proc = p; return t; }
    Proc* method = nullptr;                          // the object's procedure that's being made, if it's one
    Sym* selfHere() { return method->self; }

    Item suffixes(Item x, bool value = false) {
        for (;;) {
            if (bad) return x;
            if (is('^')) {
                next();
                if (x.t->k != PTR) { error("This doesn't point at anything"); return x; }
                if (!x.t->base) { error("There's no telling what this points at"); return x; }
                Type* t = x.t->base;
                loadUp(x);
                emit(dp(CMP, 0, x.r, 0, true)); link(errors[1], EQ);
                const int r = x.r;
                x = Item(); x.m = Item::IND; x.t = t; x.r = r;
                continue;
            }
            if (is('[')) {
                next();
                do {
                    if (x.t->k != ARR && x.t->k != STR) { error("This isn't an array"); return x; }
                    x = element(x);
                } while (take(',') && !bad);
                need(']');
                continue;
            }
            if (is('.')) {
                next();
                if (x.t->k != REC && x.t->k != OBJ) { error("This isn't a record, so there's nothing in it"); return x; }
                Sym* f = member(x.t, tok == IDENT ? name : "");
                if (!f) { error("There's nothing called " + spelt + " in this"); return x; }
                next();
                if (f->c == PROCEDURE_) { x = invoke(f->p, &x, f->p->isVirtual, value, true); continue; }
                x = field(x, f);
                continue;
            }
            if (x.t && x.t->k == PROC && x.m != Item::PROCEDURE && (is('(') || (value && !wantsProcedure && x.t->proc->result && x.t->proc->params.empty()))) { x = invoke(x.t->proc, nullptr, false, value, false, &x); continue; }
            return x;
        }
    }

    Item element(Item x) {
        const bool str = x.t->k == STR;
        Type* a = x.t;
        const int32_t lo = str ? 0 : a->index->lo, hi = str ? a->hi : a->index->hi;
        const uint32_t each = str ? 1 : a->base->size;
        Type* t = str ? tChar : a->base;
        if (x.m == Item::REG) { x.m = Item::IND; x.off = 0; }
        if (x.m == Item::CONST) address(x), x.m = Item::IND, x.off = 0;
        const size_t at = from;
        if (x.m == Item::IND && spare() < 2) { address(x); push(x.r); freeReg(x.r); x.m = Item::PUSHED; }
        Item i = expression();
        if (!ordinal(i.t) || (!str && !fits(a->index, i.t)) || (str && i.t->k != INT)) { errorAt("This isn't what the array is counted by", at); return x; }
        Item y; y.t = t; y.s = x.s; y.fixed = x.fixed;
        if (i.m == Item::CONST) {
            if (i.v < lo || (i.v > hi && (!str || i.v > 255))) { errorAt("This is outside the array", at); return x; }
            if (x.m == Item::PUSHED) { const int r = getReg(); pop(r); x = inReg(r, x.t); x.m = Item::IND; }
            y.m = x.m; y.r = x.r; y.level = x.level; y.off = x.off + (i.v - lo) * int32_t(each);
            y.misplaced = x.misplaced || (each % t->align) != 0;
            return y;
        }
        // Something like a[i + 1] only makes a difference to where the array starts.
        loadUp(i);
        const int r = i.r;
        const bool check = str ? ranges : ranges || (!rangesSaid && hi > lo && !(i.t->lo >= lo && i.t->hi <= hi && i.s && i.s->t == i.t));
        int32_t start = lo;
        if (check) { if (lo) { add(r, r, -lo); start = 0; } compareWith(r, hi - lo); link(errors[0], HI); }
        if (x.m == Item::PUSHED) { const int q = getReg(); pop(q); x = inReg(q, x.t); x.m = Item::IND; x.off = 0; }
        const int n = power(each);
        uint32_t scaled = uint32_t(r);
        if (n > 0) scaled |= uint32_t(n) << 7; else if (n < 0) byConstant(r, '*', int32_t(each), tLong);
        int32_t off = -start * int32_t(each);
        if (x.m == Item::IND) { emit(dp(ADD, r, x.r, scaled, false)); off += x.off; freeReg(x.r); }
        else { const int b = baseOf(x); emit(dp(ADD, r, b, scaled, false)); off += x.off; }
        y.m = Item::IND; y.r = r; y.off = off;
        y.misplaced = x.misplaced || (each % t->align) != 0;
        return y;
    }

    // ------------------------------------------------ calling something

    // self: what it's a procedure of. through: a variable that has where it is. fresh: a constructor of something that isn't set up yet.
    Item invoke(Proc* p, Item* self, bool isVirtual, bool = false, bool fresh = false, Item* through = nullptr) {
        const size_t at = from;
        Item what;
        uint32_t size = 0;
        Type* kind = self ? self->t : nullptr;
        invoked++;
        if (through) { loadUp(*through); push(through->r); freeReg(through->r); size = 0; }
        if (self) { address(*self); push(self->r); freeReg(self->r); self->m = Item::NONE; }
        const uint32_t kept = (through ? 4 : 0) + (self ? 4 : 0);        // under everything else
        Type* result = p->result;
        Item to;
        if (result && !inRegister(result) && !isReal(result)) { to = tempItem(result->k == STR ? tString : result); to.t = result; to.own = result->k == STR && result->size == 256; add(IP, FRAME, to.off); push(IP); size += 4; }
        if (p->params.size()) {
            need('(');
            for (size_t i = 0; i < p->params.size() && !bad; i++) {
                if (i) need(',');
                size += argument(p->params[i], p->ext >= 0);
            }
            need(')');
        } else if (is('(')) { next(); if (!is(')')) errorAt("This isn't given anything", at); need(')'); }
        if (bad) return number_(0, result ? result : tInteger);
        uint32_t deepest = size;                     // how far down what was kept is
        if (self) { transfer(false, IP, SP, int(deepest), 4, false); push(IP); size += 4; if (fresh && p->builds && p->of->vmtAt >= 0) construct(kind && kind->k == OBJ ? kind : p->of); }
        if (p->level > 1) { if (p->level - 1 == level) push(FRAME); else { climb(IP, p->level - 1); push(IP); } size += 4; }
        if (through) { transfer(false, IP, SP, int(size), 4, false); emit(dp(CMP, 0, IP, 0, true)); link(errors[1], EQ); emit(0xE1A0E00F); emit(0xE12FFF10 | uint32_t(IP)); }
        else if (p->ext >= 0) { mov(1, SP); load(0, uint32_t(p->ext)); call(c_call); }
        else if (isVirtual) {
            transfer(false, IP, SP, 0, 4, false);
            transfer(false, IP, IP, p->of->vmtAt, 4, false);
            emit(dp(CMP, 0, IP, 0, true)); link(errors[4], EQ);       // it was never set up, by a constructor
            transfer(false, IP, IP, 8 + p->slot * 4, 4, false);
            emit(0xE1A0E00F); emit(0xE12FFF10 | uint32_t(IP));
        } else jumpTo(p);
        add(SP, SP, int32_t(size + kept));
        const bool check = ioCheck && p->ext >= 0 && p->ext < 23;
        if (check && (!result || to.m == Item::VAR)) call(c_checkIO);
        if (!result) { Item none; none.m = Item::NONE; none.t = tVoid; return none; }
        if (to.m == Item::VAR) return to;
        if (isReal(result)) { Item x; x.m = Item::ACC; x.t = tReal; return x; }
        const int r = getReg(); mov(r, 0);
        if (check) call(c_checkIO);
        return inReg(r, result);
    }
    void jumpTo(Proc* p) { if (p->entry >= 0) link(p->entry); else { p->calls.push_back(here()); emit(0xEB000000); } }
    int invoked = 0;
    void construct(Type* t) { transfer(false, IP, SP, 0, 4, false); add(3, DATA, t->vmt); transfer(true, 3, IP, t->vmtAt, 4, false); }

    // Gives a procedure one of the things that it's to be given, and says how much that is.
    uint32_t argument(Sym* p, bool ours = false) {
        const size_t at = from;
        if (p->c == VARPARAM && !p->fixed) {
            Item x = variable();
            if (bad) return 4;
            if (x.m != Item::VAR && x.m != Item::IND) { errorAt("A variable was expected here", at); return 4; }
            if (x.fixed) errorAt("This can't be changed", at);
            const bool fine = p->t->k == UNTYPED || sameType(p->t, x.t) || (p->t->k == STR && x.t->k == STR && ((!strict && p->t->size == 256) || ours)) || (p->t->k == OBJ && x.t->k == OBJ && within(x.t, p->t)) || (p->t->k == FIL && x.t->k == FIL && p->t == tFile);
            if (!fine) errorAt("This has to be exactly the same type as what was asked for", at);
            if (x.misplaced && p->t->k != UNTYPED) errorAt("This is packed, so it can't be used here", at);
            address(x); push(x.r); freeReg(x.r);
            return 4;
        }
        const bool w = wantsProcedure;
        wantsProcedure = p->t->k == PROC;
        Item x = expression();
        wantsProcedure = w;
        if (bad) return 4;
        if (p->t->k != UNTYPED && !fits(p->t, x.t)) { errorAt("This isn't the right type: it can't be used here", at); return 4; }
        if (isReal(p->t)) { loadReal(x); pushPair(); return 8; }
        if (p->t->k == STR) textual(x);
        if (p->t->k == SETT) setAs(x, small(p->t));
        if (inRegister(p->t)) { loadUp(x); checked(x, p->t); push(x.r); }
        else { if (x.m == Item::REG) {} else address(x); push(x.r); }
        freeReg(x.r);
        return 4;
    }
    // Makes sure that what's in x can go in a t.
    void checked(Item& x, Type* t) {
        if (!ranges || !ordinal(t) || x.m != Item::REG) return;
        if (x.t->lo >= t->lo && x.t->hi <= t->hi && !(x.t->k == INT && !x.s)) return;
        if (t->lo == INT32_MIN && t->hi == INT32_MAX) return;
        if (t->lo) { add(IP, x.r, -t->lo); compareWith2(IP, int64_t(t->hi) - t->lo); } else compareWith2(x.r, t->hi);
        link(errors[0], HI);
    }
    void compareWith2(int r, int64_t v) { uint32_t e; if (imm(uint32_t(v), e)) emit(dp(CMP, 0, r, e, true)); else { load(3, uint32_t(v)); opReg(CMP, 0, r, 3); } }
