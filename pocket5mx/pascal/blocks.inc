// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of compiler.cpp: declarations, procedures, units and the program itself.

    // ------------------------------------------------ what a procedure is given

    void heading(Proc* p, bool function, bool) {
        const bool d = declaring; declaring = true;
        if (take('(')) {
            while (!bad) {
                const bool v = take(VAR_), c = !v && take(CONST_);
                std::vector<std::pair<std::string, size_t>> l;
                do { const size_t at = from; l.push_back({ident(), at}); } while (take(',') && !bad);
                Type* t = tUntyped;
                if (is(':')) {
                    next();
                    const size_t at = from;
                    if (is(STRING)) { next(); t = tString; if (is('[')) error("Give this sort of string a name with TYPE first"); }
                    else if (is(FILE_)) { next(); t = tFile; }
                    else { Sym* s = tok == IDENT ? lookup(name) : nullptr; if (s && s->c == UNIT_) { next(); need('.'); s = lookup(name); } if (!s || s->c != TYPE_) error(tok == IDENT ? "There's no type called " + spelt : "The name of a type was expected here"); else { t = s->t; next(); } }
                    if (t->k == FIL && !v) errorAt("A file can only be given to something as a VAR", at);
                } else if (!v && !c) wanted(":");
                for (auto& x : l) {
                    for (Sym* q : p->params) if (q->name == x.first) errorAt("There's already something called " + x.first + " in this", x.second);
                    Sym* s = newSym(x.first, v || (c && !inRegister(t) && !isReal(t)) ? VARPARAM : VARIABLE, t);
                    s->fixed = c;
                    p->params.push_back(s);
                }
                if (!take(';')) break;
            }
            need(')');
            if (p->params.size() > 100) error("That's too many");
        }
        if (function) {
            need(':');
            const size_t at = from;
            if (take(STRING)) p->result = tString;
            else { Sym* s = tok == IDENT ? lookup(name) : nullptr; if (s && s->c == UNIT_) { next(); need('.'); s = lookup(name); } if (!s || s->c != TYPE_) error(tok == IDENT ? "There's no type called " + spelt : "The name of a type was expected here"); else { p->result = s->t; next(); } }
            if (p->result && p->result->k == FIL) errorAt("A function can't give a file", at);
            if (p->result && isReal(p->result)) p->result = tReal;
        }
        declaring = d;
    }

    // ------------------------------------------------ things with a value to begin with

    void initial(Type* t, size_t to) {
        const size_t at = from;
        if (bad) return;
        if (letters(t) && !is('(')) {
            Item x = constant();
            if (bad) return;
            if (x.m != Item::CONST || !wordy(x.t)) { errorAt("Some text was expected here", at); return; }
            asString(x);
            const std::string& s = strings[size_t(x.v)];
            if (s.size() != t->size) { errorAt("This text isn't as long as the array is", at); return; }
            for (size_t i = 0; i < s.size(); i++) out.data[to + i] = s[i];
            return;
        }
        if (t->k == ARR) {
            need('(');
            const uint32_t n = t->base->size ? t->size / t->base->size : 0;
            for (uint32_t i = 0; i < n && !bad; i++) { if (i) need(','); initial(t->base, to + size_t(i) * t->base->size); }
            need(')');
            return;
        }
        if (t->k == REC || t->k == OBJ) {
            need('(');
            while (!is(')') && !bad) {
                Sym* f = member(t, tok == IDENT ? name : "");
                if (!f || f->c != FIELD) { error("One of its fields was expected here"); return; }
                next(); need(':');
                initial(f->t, to + size_t(f->v));
                if (!take(';')) break;
            }
            need(')');
            if (t->k == OBJ && t->vmtAt >= 0) { poke(to + size_t(t->vmtAt), uint32_t(t->vmt), 4); out.moves.push_back({uint32_t(to) + uint32_t(t->vmtAt), false}); }
            return;
        }
        if (t->k == FIL) { errorAt("A file can't be given a value", at); return; }
        if (t->k == PROC || (t->k == PTR && is('@'))) {
            const bool a = t->k == PTR;
            if (a) next();
            if (t->k == PROC && take(NIL)) return;
            Sym* s = tok == IDENT ? lookup(name) : nullptr;
            if (s && s->c == PROCEDURE_ && s->p->ext < 0 && s->p->level <= 1 && (a || sameHeading(t->proc, s->p))) { next(); if (to % 4) error("This is packed, so it can't have where something is in it"); places.push_back({s->p, int(to)}); return; }
            if (a && s && s->c == VARIABLE && s->level == 0) { next(); poke(to, uint32_t(s->v), 4); out.moves.push_back({uint32_t(to), false}); return; }
            error("This has to be something that's always in the same place");
            return;
        }
        Item x = constant();
        if (bad) return;
        if (x.m != Item::CONST) { errorAt("This has to be known before the program's run", at); return; }
        if (!fits(t, x.t)) { errorAt("This isn't the right type to go in there", at); return; }
        if (isReal(t)) { const double d = isReal(x.t) ? x.d : x.v; if (t->size == 4) { const float f = float(d); memcpy(&out.data[to], &f, 4); } else memcpy(&out.data[to], &d, 8); }
        else if (t->k == STR) { asString(x); std::string s = strings[size_t(x.v)]; if (s.size() > size_t(t->hi)) s.resize(size_t(t->hi)); out.data[to] = char(s.size()); for (size_t i = 0; i < s.size(); i++) out.data[to + 1 + i] = s[i]; }
        else if (t->k == SETT) { for (size_t i = 0; i < t->size; i++) out.data[to + i] = char(sets[size_t(x.v)][i]); }
        else { if (ordinal(t) && (x.v < t->lo || x.v > t->hi)) { errorAt("This is too big or too small to go in there", at); return; } poke(to, uint32_t(x.v), int(t->size)); }
    }

    int variableSpace(Type* t) {                     // for one of this block's: where it is
        // Small ones are kept near, where one instruction can get at them, whatever big ones there are.
        if (level) {
            if (t->size > 4) { if (!nearEnd) { near_ = -locals; nearEnd = near_ - 64; locals += 64; most = std::max(most, locals); } return temp(t->size); }
            if (nearEnd && near_ > nearEnd) return near_ -= 4;
            return temp(t->size);
        }
        if (t->size <= 4 && externals < 0 && small_ < 252) { small_ += 4; return -int(small_); }
        vars = rounded(vars + t->size, std::max<uint32_t>(4, t->align));
        if (vars > 6u << 20) error("The program's variables take up too much room");
        return -int(vars);
    }

    int near_ = 0, nearEnd = 0;
    uint32_t small_ = 0;

    // ------------------------------------------------ declarations

    struct Loaded { std::string name; std::vector<Sym*> syms; };
    std::vector<Loaded> units;
    std::vector<std::string> loading;
    std::vector<int> starts;                         // the parts of units that are done before anything else
    size_t below_ = 0;                               // how many of what's visible are the system's own

    void declarations(bool system_, bool headings = false) {
        const size_t firstPromise = promised.size();
        declaring = true;
        for (;;) {
            if (bad) break;
            if (is(LABEL)) {
                next();
                do {
                    const std::string n = tok == NUMBER ? std::to_string(number) : name;
                    if (tok != NUMBER && tok != IDENT) { wanted("A label"); break; }
                    if (labelCalled(n)) error("There's already a label called " + n);
                    labels.push_back({newSym(n, LABEL_, tVoid), -1, 0, from});
                    next();
                } while (take(',') && !bad);
                need(';');
            } else if (is(CONST_)) {
                next();
                if (tok != IDENT) wanted("A name");
                while (tok == IDENT && !bad) {
                    const std::string n = name;
                    const size_t at = from;
                    declare(n, CONSTANT, tInteger);
                    Sym* s = visible.back();
                    s->name = "";                    // (it can't be used to say what it is itself)
                    next();
                    if (is(':')) {
                        next();
                        Type* t = type();
                        declaring = false; need('='); 
                        align(std::max<uint32_t>(4, t->align));
                        const size_t to = out.data.size();
                        out.data.append(t->size, '\0');
                        initial(t, to);
                        declaring = true;
                        s->c = VARIABLE; s->t = t; s->v = int32_t(to); s->level = 0;
                    } else {
                        declaring = false; need('=');
                        const int codeWas = here();
                        Item x = constant();
                        declaring = true;
                        if (!bad && (x.m != Item::CONST || here() != codeWas)) errorAt("This has to be known before the program's run", at);
                        s->t = x.t; s->v = x.v; s->d = x.d;
                    }
                    rename(s, n);
                    need(';');
                }
            } else if (is(TYPE)) {
                next();
                if (tok != IDENT) wanted("A name");
                inTypes = true;
                while (tok == IDENT && !bad) {
                    const std::string n = name;
                    declare(n, TYPE_, tInteger);
                    Sym* s = visible.back();
                    s->name = "";
                    next(); need('=');
                    s->t = type(n);
                    if (s->t->name.empty()) s->t->name = n;
                    rename(s, n);
                    need(';');
                }
                inTypes = false;
                settle();
            } else if (is(VAR_)) {
                next();
                if (tok != IDENT) wanted("A name");
                while (tok == IDENT && !bad) {
                    std::vector<Sym*> l;
                    do { if (tok != IDENT) { wanted("A name"); break; } l.push_back(declare(name, VARIABLE, tInteger)); next(); } while (take(',') && !bad);
                    need(':');
                    Type* t = type();
                    if (is(ABSOLUTE_)) {
                        next();
                        Sym* o = tok == IDENT ? lookup(name) : nullptr;
                        if (!o || (o->c != VARIABLE && o->c != VARPARAM)) { error("This can only be in the same place as another variable"); break; }
                        next();
                        for (Sym* s : l) { s->c = o->c; s->v = o->v; s->level = o->level; s->t = t; }
                    } else for (Sym* s : l) { s->t = t; s->v = variableSpace(t); if (externals >= 0) out.known.push_back({s->name, s->v}); }
                    need(';');
                }
            } else if (is(PROCEDURE) || is(FUNCTION) || is(CONSTRUCTOR) || is(DESTRUCTOR)) routine(headings);
            else break;
        }
        declaring = false;
        if (system_ || headings) return;
        for (size_t i = firstPromise; i < promised.size() && !bad; i++) if (promised[i].s->p->isForward) { if (promised[i].in == src) errorAt("This is promised here, but it's never written", promised[i].at); else error(promised[i].s->name + " is promised, but it's never written"); }
        promised.resize(firstPromise);
    }
    // It's been declared with no name, so that nothing could find it.
    void rename(Sym* s, const std::string& n) {
        Sym** b = &buckets[hash(n)];
        while (*b && *b != s) b = &(*b)->next;
        s->name = n;
        if (*b) return;                              // declare() put it where its name would be
        s->next = buckets[hash(n)]; buckets[hash(n)] = s;
    }

    void routine(bool headings) {
        const Word w = word;
        const bool function = w == FUNCTION;
        next();
        const size_t at = from;
        std::string n = ident();
        if (bad) return;
        Sym* s = nullptr;
        for (size_t i = visible.size(); i-- > scope;) if (visible[i]->name == n) { s = visible[i]; break; }
        if (is('.')) {
            if (!s) s = lookup(n);
            if (!s || s->c != TYPE_ || s->t->k != OBJ) { errorAt("There's no object called " + n, at); return; }
            next();
            const size_t m = from;
            Type* t = s->t;
            n = ident();
            Sym* f = nullptr;
            for (Sym* q = t->fields; q; q = q->older) if (q->name == n && q->c == PROCEDURE_) f = q;
            if (!f) { errorAt("There's nothing called " + n + " in " + t->name, m); return; }
            Proc* p = f->p;
            if (!p->isForward) { errorAt("This has already been written", m); return; }
            if (function != (p->result && !p->builds) || p->builds != (w == CONSTRUCTOR) || p->destroys != (w == DESTRUCTOR)) { errorAt("This isn't what it was said to be", at); return; }
            again(p, function, m);
            need(';');
            body(p);
            need(';');
            return;
        }
        if (w == CONSTRUCTOR || w == DESTRUCTOR) { errorAt("This has to belong to an object", at); return; }
        Proc* p;
        if (s) {
            if (s->c != PROCEDURE_ || !s->p->isForward || headings) { errorAt("There's already something called " + n + " here", at); return; }
            p = s->p;
            if (function != !!p->result) { errorAt("This isn't what it was said to be", at); return; }
            again(p, function, at);
        } else {
            s = declare(n, PROCEDURE_, nullptr);
            p = s->p = newProc();
            p->level = level + 1;
            heading(p, function, false);
            s->t = p->result ? p->result : tVoid;
        }
        need(';');
        while (tok == IDENT && (name == "FAR" || name == "NEAR")) { next(); need(';'); }
        if (tok == IDENT && name == "INTERRUPT") { error("There's no way of doing this here"); return; }
        if (externals >= 0) { need(EXTERNAL); need(';'); p->ext = externals++; externs.push_back({n, p}); return; }
        if (is(EXTERNAL) || is(INLINE)) { error("This is machine code for a PC, which won't work here"); return; }
        if (headings || is(FORWARD)) {
            if (!headings) { next(); need(';'); }
            if (p->isForward) { errorAt("This has been promised already", at); return; }
            p->isForward = true;
            promised.push_back({s, at, src});
            return;
        }
        body(p);
        need(';');
    }
    // What something's given can be said again when it's written, or not.
    void again(Proc* p, bool function, size_t at) {
        if (!is('(') && !is(':')) return;
        Proc q;
        heading(&q, function, false);
        if (bad) return;
        Type* r = p->result; if (p->builds) p->result = nullptr;
        const bool same = sameHeading(p, &q);
        p->result = r;
        if (!same) { errorAt("This isn't given the same things as it was said to be", at); return; }
        p->params = q.params;
    }

    void body(Proc* p) {
        // What was being done is put by for now.
        const int levelWas = level, localsWas = locals;
        const size_t scopeWas = scope, visibleWas = visible.size();
        Proc* methodWas = method;
        auto labelsWas = std::move(labels); labels.clear();
        const int nearWas = near_, nearEndWas = nearEnd;
        level = p->level; scope = visible.size(); locals = 0; near_ = nearEnd = 0;
        if (level > 12) error("Procedures are inside one another too deeply here");
        p->isForward = false;
        // It's given everything in order, with the last at the bottom, and then itself, and then the frame of what it's in.
        int o = level > 1 ? 12 : 8;
        if (p->of) { method = p; p->self = newSym("SELF", VARPARAM, p->of); p->self->v = o; o += 4; show(p->self); }
        struct Copy { Sym* s; int at; };
        std::vector<Copy> copies;
        for (size_t i = p->params.size(); i--;) {
            Sym* s = p->params[i];
            s->level = level; s->v = o;
            o += s->c == VARIABLE && isReal(s->t) ? 8 : 4;
            if (s->c == VARIABLE && !inRegister(s->t) && !isReal(s->t)) { if (!nearEnd) { near_ = -locals; nearEnd = near_ - 64; locals += 64; } copies.push_back({s, s->v}); s->v = temp(s->t->size); }
        }
        for (Sym* s : p->params) show(s);
        Sym* result = nullptr;
        if (p->result) {
            const bool simple_ = inRegister(p->result) || isReal(p->result);
            result = newSym("", simple_ ? VARIABLE : VARPARAM, p->result);
            result->v = simple_ ? temp(p->result->size) : o;
        }
        making.push_back({p, result});
        declarations(false);
        if (bad) return;
        lineHere();
        p->entry = here();
        for (int c : p->calls) code()[size_t(c)] = 0xEB000000 | (uint32_t(p->entry - c - 2) & 0xFFFFFF);
        p->calls.clear();
        enterFrame();
        for (auto& c : copies) {
            const bool str = c.s->t->k == STR;
            transfer(false, 1, FRAME, c.at, 4, false); add(0, FRAME, c.s->v);
            load(2, str ? uint32_t(c.s->t->hi) : c.s->t->size); call(str ? c_stringCopy : c_copyBytes);
        }
        // A real that's to be a single is still given as a whole one.
        for (Sym* s : p->params) if (s->c == VARIABLE && isReal(s->t) && s->t->size == 4) { transfer(false, 0, FRAME, s->v, 4, false); transfer(false, 1, FRAME, s->v + 4, 4, false); call(c_realToSingle); transfer(true, 0, FRAME, s->v, 4, false); }
        if (p->builds) { load(0, 1); transfer(true, 0, FRAME, result->v, 1, false); }
        need(BEGIN);
        block(ENDW);
        finishLabels();
        lineHere();
        leaveFrame();
        if (result && result->c == VARIABLE) {
            transfer(false, 0, FRAME, result->v, isReal(p->result) ? 4 : p->result->size, p->result->isSigned);
            if (isReal(p->result)) transfer(false, 1, FRAME, result->v + 4, 4, false);
        }
        goBack();
        making.pop_back();
        if (careful) routines.push_back({uint32_t(p->entry), uint32_t(here()), p, result, {visible.begin() + long(visibleWas), visible.end()}});
        hide(visibleWas);
        near_ = nearWas; nearEnd = nearEndWas;
        level = levelWas; scope = scopeWas; locals = localsWas; method = methodWas; labels = std::move(labelsWas);
        declaring = true;
    }
    void finishLabels() { for (auto& l : labels) if (l.chain) errorAt("This label isn't anywhere", l.from); }

    // ------------------------------------------------ units

    void showCopies(const Loaded& u) {
        for (Sym* s : u.syms) { Sym* c = newSym("", CONSTANT, nullptr); *c = *s; c->next = c->older = nullptr; show(c); }
    }
    void usesClause() {
        if (!take(USES)) return;
        do {
            const size_t at = from;
            if (tok != IDENT) { wanted("The name of a unit"); return; }
            use(name, at);
            if (bad) return;
            next();
        } while (take(','));
        need(';');
        scope = visible.size();
    }
    void use(const std::string n, size_t at) {
        if (n == "SYSTEM") return;
        auto found = [&] { for (auto& u : units) if (u.name == n) return &u; return static_cast<Loaded*>(nullptr); };
        if (!found()) {
            if (std::find(loading.begin(), loading.end(), n) != loading.end()) { errorAt(n + " uses something that uses " + n, at); return; }
            // Nothing that's been used so far is anything to do with it.
            std::vector<Sym*> above(visible.begin() + long(below_), visible.end());
            hide(below_);
            const size_t scopeWas = scope;
            scope = below_;
            struct Ours { const char *name, *text; int first; };
            static const Ours OURS[] = {{"CRT", CRT_UNIT, 100}, {"DOS", DOS_UNIT, 150}, {"WINDOS", DOS_UNIT, 150}, {"GRAPH", GRAPH_UNIT, 200}, {"POCKET", POCKET_UNIT, 300}};
            const Ours* ours = nullptr;
            for (auto& o : OURS) if (n == o.name) ours = &o;
            if (ours) {
                systemUnit(ours->text, ours->first);
                units.push_back({n, {visible.begin() + long(below_), visible.end()}});
            } else {
                std::string t;
                if (!reader || !reader(who, n + ".PAS", t)) { errorAt("There's no unit called " + n, at); return; }
                loading.push_back(n);
                readUnit(n, t);
                loading.pop_back();
            }
            if (bad) return;
            hide(below_);
            for (Sym* s : above) show(s);
            scope = scopeWas;
        }
        Sym* u = newSym(n, UNIT_, tVoid);
        show(u);
        showCopies(*found());
    }
    void readUnit(const std::string& n, const std::string& t) {
        auto keep = std::move(sources); Source* was = src; const size_t b = bottom;
        const bool r = ranges, rs = rangesSaid, io = ioCheck, st = strict, wh = whole, pk = packs;
        const auto def = defines;
        sources.clear(); bottom = 1;
        open(n + ".PAS", t);
        next();
        need(UNIT); ident(); need(';'); need(INTERFACE);
        usesClause();
        const size_t first = visible.size(), promises = promised.size();
        declarations(false, true);
        std::vector<Sym*> l(visible.begin() + long(first), visible.end());
        need(IMPLEMENTATION);
        // What it uses from here on is hidden again after, and what's declared already mustn't be hidden by it.
        if (is(USES)) { hide(first); usesClause(); for (Sym* s : l) show(s); scope = visible.size() - l.size(); }
        // (what was promised above has to be kept)
        declarations(true);
        for (size_t i = promises; i < promised.size() && !bad; i++) if (promised[i].s->p->isForward) errorAt("This is promised here, but it's never written", promised[i].at);
        promised.resize(promises);
        if (is(BEGIN)) {
            next();
            starts.push_back(here());
            locals = 0; enterFrame();
            block(ENDW);
            finishLabels(); labels.clear();
            leaveFrame(); goBack();
        } else need(ENDW);
        if (!bad && !is('.')) wanted(".");
        if (bad) return;
        units.push_back({n, l});
        sources = std::move(keep); src = was; bottom = b;
        ranges = r; rangesSaid = rs; ioCheck = io; strict = st; whole = wh; packs = pk; defines = def;
        tok = IDENT; word = NOWORD; name = n;
    }

    void program() {
        below_ = visible.size();
        if (take(PROGRAM)) { ident(); if (take('(')) { do ident(); while (take(',')); need(')'); } need(';'); }
        if (is(UNIT)) { error("This is a unit, which is used by a program. Run the program instead"); return; }
        usesClause();
        declarations(false);
        if (bad) return;
        lineHere();
        out.entry = uint32_t(here());
        locals = 0; enterFrame();
        for (int s : starts) link(s);
        need(BEGIN);
        block(ENDW);
        if (!bad && !is('.')) wanted(".");
        finishLabels();
        if (bad) return;
        leaveFrame();
        load(0, 0); push(0); mov(1, SP); load(0, uint32_t(named("HALT_")->ext)); call(c_call);
        // Where each procedure is can be said now.
        for (Type* t : tables) for (size_t i = 0; i < t->virtuals.size(); i++) places.push_back({t->virtuals[i]->p, t->vmt + 8 + int(i) * 4});
        for (auto& x : places) { if (x.first->entry < 0) { error("Something that's used was never written"); return; } poke(size_t(x.second), uint32_t(x.first->entry) * 4, 4); out.moves.push_back({uint32_t(x.second), true}); }
        if (here() > 1 << 20) error("The program's too big");
        if (careful) globals.assign(visible.begin() + long(scope), visible.end());
    }
