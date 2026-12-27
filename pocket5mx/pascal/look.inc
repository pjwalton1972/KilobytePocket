// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of compiler.cpp: what a program's variables are, while it's stopped.

public:
    std::vector<Seen> look(const Place& w, std::string& where) {
        const uint32_t at = w.at, frame = w.frame, data = w.data;
        low = w.low; high = w.high;
        std::vector<Seen> l;
        const Routine* r = nullptr;
        for (auto& x : routines) if (at >= x.from && at < x.to) r = &x;
        where = "the program";
        if (r) {
            where = nameOf(r->p);
            for (Sym* s : r->own) if (s->name != "SELF") seen(l, s, s->level ? frame : data, s->level != 0);
            if (r->p->self) for (Type* t = r->p->of; t; t = t->parent) for (Sym* f = t->fields; f; f = f->older) if (f->c == FIELD) l.push_back({pretty(f->name), value(f->t, wordAt(frame + uint32_t(r->p->self->v)) + uint32_t(f->v), 0), true});
            if (r->result && !r->p->builds) l.push_back({where + " so far", value(r->result->t, (r->result->c == VARPARAM ? wordAt(frame + uint32_t(r->result->v)) : frame + uint32_t(r->result->v)), 0), true});
        }
        for (Sym* s : globals) seen(l, s, data, false);
        return l;
    }
private:
    struct Routine { uint32_t from, to; Proc* p; Sym* result; std::vector<Sym*> own; };
    std::vector<Routine> routines;
    std::vector<Sym*> globals;
    uint32_t low = 0, high = 0;                      // where a pointer can be pointing

    static uint32_t wordAt(uint32_t a) { uint32_t v; memcpy(&v, reinterpret_cast<const void*>(uintptr_t(a)), 4); return v; }
    // They're kept in capitals: as people write them, more or less.
    static std::string pretty(const std::string& s) { std::string o = s; for (size_t i = 1; i < o.size(); i++) if (o[i] >= 'A' && o[i] <= 'Z' && o[i - 1] != '_') o[i] = char(o[i] + 32); return o; }
    std::string nameOf(const Proc* p) const { for (auto& s : syms) if (s->c == PROCEDURE_ && s->p == p && !s->name.empty()) return p->of ? pretty(p->of->name) + "." + pretty(s->name) : pretty(s->name); return "?"; }
    void seen(std::vector<Seen>& l, Sym* s, uint32_t base, bool own) {
        if ((s->c != VARIABLE && s->c != VARPARAM) || s->name.empty() || !s->t) return;
        const uint32_t a = base + uint32_t(s->v);
        l.push_back({pretty(s->name), value(s->t, s->c == VARPARAM ? wordAt(a) : a, 0), own});
    }
    std::string value(const Type* t, uint32_t a, int deep_) const {
        constexpr size_t MOST = 90;
        if (!a) return "nowhere";
        const uint8_t* p = reinterpret_cast<const uint8_t*>(uintptr_t(a));
        auto counted = [&](const Type* u, int32_t v) {
            if (u->k == CHAR) return v >= 32 && v < 127 ? "'" + std::string(1, char(v)) + "'" : "#" + std::to_string(v);
            if (u->k == BOOL) return std::string(v ? "True" : "False");
            if (u->k == ENUM) for (auto& s : syms) if (s->c == CONSTANT && s->t == rootOf(const_cast<Type*>(u)) && s->v == v) return pretty(s->name);
            return std::to_string(v);
        };
        char b[40];
        if (ordinal(t)) { uint32_t v = 0; memcpy(&v, p, t->size); return counted(t, t->size == 4 ? int32_t(v) : t->size == 2 ? t->isSigned ? int16_t(v) : int32_t(v) : t->isSigned ? int8_t(v) : int32_t(v)); }
        switch (t->k) {
            case REAL: { double d; if (t->size == 4) { float f; memcpy(&f, p, 4); d = f; } else memcpy(&d, p, 8); snprintf(b, sizeof b, "%.10g", d); return b; }
            case STR: { std::string s = "'"; for (int i = 1; i <= *p && s.size() < MOST; i++) s += p[i] >= 32 && p[i] < 127 ? char(p[i]) : '?'; return s + "'"; }
            case PTR: { const uint32_t v = wordAt(a); if (!v) return "nil"; if (t->base && deep_ < 1 && t->base->k != UNTYPED && t->base->k != VOID && !(v & 3) && v >= low && v < high && t->base->size <= high - v) return "to " + value(t->base, v, deep_ + 1); snprintf(b, sizeof b, "$%X", unsigned(v)); return b; }
            case PROC: { const uint32_t v = wordAt(a); if (!v) return "nil"; return "a procedure"; }
            case FIL: return "a file";
            case SETT: {
                std::string s = "[";
                const int n = int(t->size) * 8;
                for (int i = 0; i < n && s.size() < MOST; i++) if (p[i >> 3] >> (i & 7) & 1) { int e = i; while (e + 1 < n && p[(e + 1) >> 3] >> ((e + 1) & 7) & 1) e++; if (s.size() > 1) s += ", "; const Type* u = t->base ? t->base : tByte; s += counted(u, i); if (e > i) s += (e > i + 1 ? ".." : ", ") + counted(u, e); i = e; }
                return s + "]";
            }
            case ARR: {
                if (letters(t)) { std::string s = "'"; for (uint32_t i = 0; i < t->size && s.size() < MOST; i++) s += p[i] >= 32 && p[i] < 127 ? char(p[i]) : '?'; return s + "'"; }
                std::string s = "(";
                const uint32_t n = t->base->size ? t->size / t->base->size : 0;
                for (uint32_t i = 0; i < n; i++) { if (i) s += ", "; if (s.size() > MOST || deep_ > 3) { s += "\u2026"; break; } s += value(t->base, a + i * t->base->size, deep_ + 1); }
                return s + ")";
            }
            case REC: case OBJ: {
                std::vector<const Sym*> f;
                for (const Type* u = t; u; u = u->parent) for (const Sym* s = u->fields; s; s = s->older) if (s->c == FIELD) f.push_back(s);
                std::string s = "(";
                for (size_t i = f.size(); i--;) { if (s.size() > MOST || deep_ > 3) { s += "\u2026"; break; } s += pretty(f[i]->name) + ": " + value(f[i]->t, a + uint32_t(f[i]->v), deep_ + 1); if (i) s += "; "; }
                return s + ")";
            }
            default: return "?";
        }
    }
