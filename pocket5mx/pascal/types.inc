// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of compiler.cpp: types.

    static Type* rootOf(Type* t) { while (ordinal(t) && t->base) t = t->base; return t; }
    static uint32_t rounded(uint32_t n, uint32_t a) { return (n + a - 1) / a * a; }

    Type* subrange(Type* of, int64_t lo, int64_t hi) {
        Type* t = newType(of->k, 1);
        t->base = rootOf(of); t->lo = int32_t(lo); t->hi = int32_t(hi);
        if (of->k == INT) {
            t->isSigned = lo < 0;
            t->size = lo >= 0 ? hi < 256 ? 1 : hi < 65536 ? 2 : 4 : lo >= -128 && hi < 128 ? 1 : lo >= -32768 && hi < 32768 ? 2 : 4;
        } else t->size = hi < 256 ? 1 : 2;
        t->align = uint8_t(t->size);
        return t;
    }
    int32_t constantOrdinal(Type*& t) {
        const size_t at = from;
        Item x = constant();
        if (x.m != Item::CONST || !ordinal(x.t)) { if (!bad) errorAt("This has to be a constant, and one that can be counted", at); t = tInteger; return 0; }
        t = x.t;
        return x.v;
    }
    struct Later { Type* t; std::string name; size_t at; Source* in; };
    std::vector<Later> later;                        // pointers to types that aren't there yet
    void settle() {
        for (auto& l : later) {
            Sym* s = lookup(l.name);
            if (!s || s->c != TYPE_) { if (l.in == src) errorAt("There's no type called " + l.name, l.at); else error("There's no type called " + l.name); break; }
            l.t->base = s->t;
        }
        later.clear();
    }

    Type* type(const std::string& called = "") {
        const size_t at = from;
        bool packed = false;
        while (take(PACKED)) packed = true;
        if (is('^')) {
            next();
            Type* t = newType(PTR, 4);
            if (is(STRING)) { t->base = type(); return t; }
            const size_t w = from;
            const std::string n = ident();
            Sym* s = lookup(n);
            // One in the same block may still be to come, and it's that one that's meant.
            if (s && s->c == TYPE_ && !inTypes) t->base = s->t; else { t->base = tVoid; later.push_back({t, n, w, src}); if (!inTypes) settle(); }
            return t;
        }
        if (is('(')) {
            next();
            Type* t = newType(ENUM, 1);
            int n = 0;
            do { const std::string s = tok == IDENT ? name : ""; Sym* c = tok == IDENT ? declare(s, CONSTANT, t) : nullptr; if (!c) { ident(); break; } c->v = n++; next(); } while (take(',') && !bad);
            need(')');
            t->hi = n - 1;
            if (n > 256) { t->size = 2; t->align = 2; }
            return t;
        }
        if (tok == WORD) switch (word) {
            case STRING: {
                next();
                if (!is('[')) return tString;
                next();
                Type* of;
                const int32_t n = constantOrdinal(of);
                if (n < 1 || n > 255) errorAt("A string can have from 1 to 255 characters", at);
                need(']');
                Type* t = newType(STR, uint32_t(n + 1)); t->hi = n; t->align = 1;
                return t;
            }
            case ARRAY: {
                next(); need('[');
                std::vector<Type*> l;
                do l.push_back(type()); while (take(',') && !bad);
                need(']'); need(OF);
                Type* t = type();
                for (size_t i = l.size(); i--;) {
                    Type* x = l[i];
                    if (!ordinal(x)) { errorAt("An array has to be counted by something like 1..10", at); break; }
                    Type* a = newType(ARR, 0, t->align);
                    const int64_t n = int64_t(x->hi) - x->lo + 1;
                    a->index = x; a->base = t;
                    if (n * t->size > 4 << 20) { errorAt("This array is too big", at); break; }
                    a->size = uint32_t(n) * t->size;
                    t = a;
                }
                return t;
            }
            case RECORD: {
                next();
                Type* t = newType(REC, 0, 1);
                t->isPacked = packed || packs;
                fieldList(t, 0);
                need(ENDW);
                t->size = rounded(t->size, t->align);
                return t;
            }
            case OBJECT: return object(called);
            case SET: {
                next(); need(OF);
                Type* b = type();
                if (!ordinal(b) || b->lo < 0 || b->hi > 255) { errorAt("A set can only have things that are counted from 0 to 255", at); return tSetOfAny; }
                Type* t = newType(SETT, b->hi < 32 ? 4 : 32, 4);
                t->base = b;
                return t;
            }
            case FILE_: {
                next();
                if (!take(OF)) return tFile;
                Type* t = newType(FIL, tFile->size, 4);
                t->base = type();
                if (t->base->k == FIL) errorAt("There can't be a file of files", at);
                return t;
            }
            case PROCEDURE: case FUNCTION: {
                const bool f = word == FUNCTION;
                next();
                Type* t = newType(PROC, 4);
                t->proc = newProc();
                heading(t->proc, f, true);
                return t;
            }
            default: break;
        }
        if (tok == IDENT) {
            Sym* s = lookup(name);
            if (s && s->c == UNIT_) { next(); need('.'); s = lookup(name); }
            if (s && s->c == TYPE_) { next(); return s->t; }
            if (!s) { error("There's nothing called " + spelt); return tInteger; }
        }
        // It's from one thing to another, then.
        Type *a, *b;
        const int32_t lo = constantOrdinal(a);
        need(DOTS);
        const int32_t hi = constantOrdinal(b);
        if (rootOf(a)->k != rootOf(b)->k || (a->k == ENUM && rootOf(a) != rootOf(b))) errorAt("These two aren't the same sort of thing", at);
        if (hi < lo) errorAt("This goes backwards", at);
        return subrange(a, lo, hi);
    }
    bool inTypes = false;

    void addField(Type* t, const std::string& n, Type* f, size_t at) {
        for (Sym* s = t->fields; s; s = s->older) if (s->name == n) { errorAt("There's already something called " + n + " in this", at); return; }
        const uint32_t a = t->isPacked ? 1 : f->align;
        t->size = rounded(t->size, a);
        t->align = uint8_t(std::max<uint32_t>(t->align, a));
        Sym* s = newSym(n, FIELD, f);
        s->v = int32_t(t->size);
        s->older = t->fields; t->fields = s;
        t->size += f->size;
        if (t->size > 4u << 20) errorAt("This record is too big", at);
    }
    void fieldList(Type* t, int depth) {
        while (!is(ENDW) && !is(')') && !bad) {
            if (is(CASE)) {
                next();
                if (depth > 20) { error("This goes too deep"); return; }
                const size_t at = from;
                const std::string n = ident();
                Type* of;
                if (take(':')) { of = type(); addField(t, n, of, at); } else { Sym* s = lookup(n); of = s && s->c == TYPE_ ? s->t : tInteger; if (!s || s->c != TYPE_) errorAt("There's no type called " + n, at); }
                if (!ordinal(of)) errorAt("This has to be something that can be counted", at);
                need(OF);
                const uint32_t begin = t->size;
                uint32_t end = begin;
                while (!is(ENDW) && !is(')') && !bad) {
                    do { Type* x; constantOrdinal(x); if (take(DOTS)) constantOrdinal(x); } while (take(',') && !bad);
                    need(':'); need('(');
                    t->size = begin;
                    fieldList(t, depth + 1);
                    need(')');
                    end = std::max(end, t->size);
                    if (!take(';')) break;
                }
                t->size = end;
                return;
            }
            std::vector<std::pair<std::string, size_t>> l;
            do { const size_t at = from; l.push_back({ident(), at}); } while (take(',') && !bad);
            need(':');
            Type* f = type();
            for (auto& x : l) addField(t, x.first, f, x.second);
            if (!take(';')) break;
        }
    }

    // An object, which has procedures of its own and can be built on another.
    Type* object(const std::string& called) {
        const size_t at = from;
        next();
        if (called.empty()) errorAt("An object has to be given a name, with TYPE", at);
        Type* t = newType(OBJ, 0, 1);
        t->name = called;
        if (take('(')) {
            Sym* s = lookup(name);
            const size_t w = from;
            ident();
            if (!s || s->c != TYPE_ || s->t->k != OBJ) { errorAt("There's no object called " + (s ? s->name : "that"), w); return t; }
            t->parent = s->t; t->size = s->t->size; t->align = s->t->align; t->virtuals = s->t->virtuals; t->vmtAt = s->t->vmtAt;
            need(')');
        }
        // It's known already, for pointers to it and for what its procedures are given.
        Sym* self = nullptr;
        if (!called.empty()) { self = newSym(called, TYPE_, t); Sym*& b = buckets[hash(called)]; self->next = b; b = self; }
        auto fields = [&] {
            while (tok == IDENT && !bad) {
                if (name == "PRIVATE" || name == "PUBLIC") { next(); continue; }
                std::vector<std::pair<std::string, size_t>> l;
                do { const size_t w = from; l.push_back({ident(), w}); } while (take(',') && !bad);
                need(':');
                Type* f = type();
                for (auto& x : l) { if (member(t->parent, x.first)) errorAt("There's already something called " + x.first + " in this", x.second); addField(t, x.first, f, x.second); }
                if (!take(';')) break;
            }
        };
        fields();
        while (!bad && (is(PROCEDURE) || is(FUNCTION) || is(CONSTRUCTOR) || is(DESTRUCTOR))) {
            const Word w = word;
            next();
            const size_t m = from;
            const std::string n = ident();
            for (Sym* s = t->fields; s; s = s->older) if (s->name == n) errorAt("There's already something called " + n + " in this", m);
            Proc* p = newProc();
            p->of = t; p->builds = w == CONSTRUCTOR; p->destroys = w == DESTRUCTOR; p->isForward = true; p->line = int(m); p->level = 1;
            const int l = level; level = 1;
            heading(p, w == FUNCTION, false);
            level = l;
            if (p->builds) p->result = tBool;
            need(';');
            Sym* s = newSym(n, PROCEDURE_, p->result); s->p = p;
            s->older = t->fields; t->fields = s;
            promised.push_back({s, m, src});
            Sym* was = member(t->parent, n);
            const bool v = tok == IDENT && name == "VIRTUAL";
            if (v) {
                next(); need(';');
                p->isVirtual = true;
                if (t->vmtAt < 0) { t->size = rounded(t->size, 4); t->align = 4; t->vmtAt = int(t->size); t->size += 4; }
                if (was && was->c == PROCEDURE_ && was->p->isVirtual) { p->slot = was->p->slot; if (!sameHeading(p, was->p)) errorAt("This has to be just like the one that it takes the place of", m); t->virtuals[size_t(p->slot)] = s; }
                else { p->slot = int(t->virtuals.size()); t->virtuals.push_back(s); }
            } else if (was && was->c == PROCEDURE_ && was->p->isVirtual) errorAt("This has to be virtual, as the one that it takes the place of is", m);
            fields();
        }
        need(ENDW);
        t->size = rounded(std::max<uint32_t>(t->size, 1), t->align);
        if (self) { Sym** b = &buckets[hash(called)]; while (*b != self) b = &(*b)->next; *b = self->next; }
        if (t->vmtAt >= 0) { align(4); t->vmt = int(out.data.size()); out.data.append(8 + t->virtuals.size() * 4, '\0'); poke(size_t(t->vmt), t->size, 4); tables.push_back(t); }
        return t;
    }
    std::vector<Type*> tables;                       // of virtual procedures, to be filled in at the end
    struct Promise { Sym* s; size_t at; Source* in; };
    std::vector<Promise> promised;

    static bool sameType(const Type* a, const Type* b) {
        if (a == b) return true;
        if (!a || !b || a->k != b->k) return false;
        if (a->k == STR) return a->size == b->size;
        if (a->k == REAL) return a->size == b->size;
        if (a->k == INT) return a->lo == b->lo && a->hi == b->hi;
        if (a->k == CHAR || a->k == BOOL) return a->lo == b->lo && a->hi == b->hi;
        if (a->k == ENUM) return a->base && a->base == b->base && a->lo == b->lo && a->hi == b->hi;
        if (a->k == PTR) return a->base == b->base || (!a->base && !b->base);
        return false;
    }
    static bool sameHeading(const Proc* a, const Proc* b) {
        if (a->params.size() != b->params.size() || !a->result != !b->result || (a->result && !sameType(a->result, b->result))) return false;
        for (size_t i = 0; i < a->params.size(); i++) if ((a->params[i]->c == VARPARAM) != (b->params[i]->c == VARPARAM) || !sameType(a->params[i]->t, b->params[i]->t)) return false;
        return true;
    }
    static bool within(const Type* t, const Type* of) { for (; t; t = t->parent) if (t == of) return true; return false; }
    static bool letters(const Type* t) { return t->k == ARR && t->base->k == CHAR && t->index->k == INT; }

    // Whether something of one type can go where there's another.
    static bool fits(const Type* to, const Type* x) {
        if (sameType(to, x)) return true;
        if (ordinal(to) && ordinal(x)) return to->k == x->k && (to->k != ENUM || rootOf(const_cast<Type*>(to)) == rootOf(const_cast<Type*>(x)));
        if (isReal(to)) return isReal(x) || x->k == INT;
        if (to->k == STR) return x->k == STR || x->k == CHAR || letters(x);
        if (to->k == SETT && x->k == SETT) return !x->base || !to->base || rootOf(to->base) == rootOf(x->base) || (to->base->k == x->base->k && to->base->k != ENUM);
        if (to->k == PTR && x->k == PTR) return !to->base || !x->base || (to->base->k == OBJ && within(x->base, to->base));
        if (to->k == OBJ && x->k == OBJ) return within(x, to);
        if (to->k == PROC && x->k == PROC) return sameHeading(to->proc, x->proc);
        return false;
    }
