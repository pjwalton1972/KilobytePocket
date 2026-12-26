// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "document.h"
#include "zip.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
using D = Document;
constexpr size_t XML_MOST = 1500000;

int number(const std::string& s) { return atoi(s.c_str()); }
int16_t twips(int n) { return int16_t(std::clamp(n, -31680, 31680)); }           // 22 inches, as Word has it
void (*nothing)() = [] {};
uint8_t deep(int n) { return uint8_t(std::clamp(n, 0, 3)); }
bool off(const std::string& v) { return v == "0" || v == "false" || v == "none" || v == "off"; }

// Puts a document together from what a reader finds.
struct Build {
    D& d;
    D::Para now;
    size_t total = 0;
    bool full = false;
    std::vector<D::Para>* out = &d.paras;            // where paragraphs go: a cell of a table has its own
    void put(std::string_view s, uint16_t marks) {
        if (total + s.size() > D::MOST) { full = true; return; }
        total += s.size();
        now.text += s; now.marks.append(s.size(), char16_t(marks));
    }
    void end() { out->push_back(std::move(now)); now = {}; if (++total > D::MOST) full = true; }
    void trim() { while (!now.text.empty() && now.text.back() == ' ') { now.text.pop_back(); now.marks.pop_back(); } }
    void lose(const char* what) { if (d.lost.find(what) == std::string::npos) { if (!d.lost.empty()) d.lost += ", "; d.lost += what; } }
    void letter(char32_t c, uint16_t marks) { std::string t; t += char(0xE0 | c >> 12); t += char(0x80 | (c >> 6 & 63)); t += char(0x80 | (c & 63)); put(t, marks); }
    // What letters that a file says look like l are here, where the style is kind.
    uint16_t mark(const D::Looks& l) {
        const uint8_t has = d.styles[now.kind].all.on;
        return uint16_t(d.addInk(l.ink) | ((l.on & ~has) | (l.off & has)));
    }
};
void lay(D::Looks& a, const D::Looks& b) {           // b on top of a
    a.on = uint8_t((a.on & ~b.off) | b.on); a.off = uint8_t((a.off & ~b.on) | b.off);
    if (b.on & (D::RAISED | D::LOWERED)) a.on = uint8_t((a.on & ~(D::RAISED | D::LOWERED)) | (b.on & (D::RAISED | D::LOWERED)));
    a.ink = D::over(a.ink, b.ink); a.shape = D::over(a.shape, b.shape);
}

int32_t colourOf(std::string_view s) {               // RRGGBB, or AUTO
    if (!s.empty() && s[0] == '#') s.remove_prefix(1);
    if (s.size() != 6) return D::AUTO;
    int32_t v = 0;
    for (char c : s) { const int n = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (n < 0) return D::AUTO; v = v << 4 | n; }
    return v;
}
void hex(std::string& s, int32_t v) { for (int i = 20; i >= 0; i -= 4) s += "0123456789ABCDEF"[v >> i & 15]; }

struct Named { const char* name; int32_t colour; };
constexpr Named HIGHLIGHTS[] = {{"yellow", 0xFFFF00}, {"green", 0x00FF00}, {"cyan", 0x00FFFF}, {"magenta", 0xFF00FF}, {"blue", 0x0000FF}, {"red", 0xFF0000}, {"darkBlue", 0x000080}, {"darkCyan", 0x008080},
    {"darkGreen", 0x008000}, {"darkMagenta", 0x800080}, {"darkRed", 0x800000}, {"darkYellow", 0x808000}, {"darkGray", 0x808080}, {"lightGray", 0xC0C0C0}, {"black", 0x000000}, {"white", 0xFFFFFF}};

// A style as it's found in a file, before it's known whether the document needs it.
struct Found { std::string id, name, based; bool words = false, own = false, first = false; int kind = -1, list = -1, number = -1, outline = 0; bool page = false; D::Looks l; int here = -1; };

struct Styles {
    D& d;
    std::vector<Found> all;
    Found* find(const std::string& id, bool words) { for (size_t i = all.size(); i--;) if (all[i].words == words && all[i].id == id) return &all[i]; return nullptr; }
    // Which of the document's it is, once it and what it's based on are among them.
    int need(Found* f, int depth = 0) {
        if (!f || depth > 9) return D::BODY;
        if (f->here >= 0) return f->here;
        if (f->kind >= 0) f->here = f->kind;
        else {
            f->here = D::BODY;                       // (in case it goes round)
            const int based = need(find(f->based, false), depth + 1);
            if (d.styles.size() >= D::STYLES) return f->here = based;
            D::Style s;
            s.name = f->name; s.based = uint8_t(based);
            for (auto& o : d.styles) if (o.name == s.name) s.name += " 2";
            f->here = int(d.styles.size());
            d.styles.push_back(s);
        }
        D::Style& s = d.styles[size_t(f->here)];
        s.own = f->l; s.outline = uint8_t(f->outline);
        if (f->here != D::BODY) {
            // The usual ones are based on the ordinary one here, whatever they were there.
            if (f->kind > 0) { D::Looks l; for (Found* b = find(f->based, false); b && b->kind != D::BODY && depth < 9; b = find(b->based, false), depth++) { D::Looks m = b->l; lay(m, l); l = m; } lay(l, s.own); s.own = l; }
        } else if (Found* b = find(f->based, false); b && b != f && depth < 9) { D::Looks l = b->l; lay(l, s.own); s.own = l; }
        d.settle();
        return f->here;
    }
    D::Looks words(const std::string& id) {          // for one that's only for letters
        D::Looks l;
        std::string at = id;
        for (int n = 0; n < 8 && !at.empty(); n++) { Found* f = find(at, true); if (!f) break; D::Looks m = f->l; lay(m, l); l = m; at = f->based; }
        return l;
    }
};
// Whether what's been read about the ordinary style leaves something out.
void complete(D& d) {
    D::Looks& l = d.styles[D::BODY].own;
    if (!l.ink.font) l.ink.font = d.addFont("Times New Roman");
    if (!l.ink.size) l.ink.size = 20;
    if (l.ink.colour == D::SAME) l.ink.colour = D::AUTO;
    l.ink.behind = D::AUTO;
    D::Shape& s = l.shape;
    for (int16_t* v : {&s.left, &s.right, &s.first, &s.before, &s.after}) if (*v == D::UNSET) *v = 0;
    if (s.line == D::UNSET) { s.line = 240; s.rule = 0; }
    if (s.align == 255) s.align = D::LEFT;
    if (s.shade == D::SAME) s.shade = D::AUTO;
    d.settle();
}

// ------------------------------------------------------------ Word's

uint8_t alignOf(const std::string& v) { return v == "center" ? D::CENTRE : v == "right" || v == "end" ? D::RIGHT : v == "both" || v == "justify" || v == "distribute" ? D::BOTH : D::LEFT; }
std::string either(const Xml& x, const char* a, const char* b) { return x.has(a) ? x.at(a) : x.at(b); }
bool has(const Xml& x, const char* a, const char* b) { return x.has(a) || x.has(b); }

struct Themes { std::string heads, words; };

// Something about letters. False if it isn't.
bool lettersOf(const Xml& x, D& d, D::Looks& l, const Themes& t) {
    const std::string_view n = x.name;
    auto mark = [&](uint8_t m) { if (off(x.at("w:val"))) { l.off |= m; l.on = uint8_t(l.on & ~m); } else { l.on |= m; l.off = uint8_t(l.off & ~m); } };
    if (n == "w:b") mark(D::BOLD);
    else if (n == "w:i") mark(D::SLOPE);
    else if (n == "w:u") mark(D::UNDER);
    else if (n == "w:strike" || n == "w:dstrike") mark(D::STRUCK);
    else if (n == "w:vertAlign") {
        const std::string v = x.at("w:val");
        l.on = uint8_t(l.on & ~(D::RAISED | D::LOWERED));
        if (v == "superscript") l.on |= D::RAISED; else if (v == "subscript") l.on |= D::LOWERED; else l.off |= D::RAISED | D::LOWERED;
    } else if (n == "w:rFonts") {
        const std::string theme = x.at("w:asciiTheme");
        std::string f = theme.empty() ? either(x, "w:ascii", "w:hAnsi") : theme[1] == 'a' ? t.heads : t.words;
        if (!f.empty()) l.ink.font = d.addFont(f);
    } else if (n == "w:sz") l.ink.size = uint16_t(std::clamp(number(x.at("w:val")), 2, 1000));
    else if (n == "w:color") l.ink.colour = colourOf(x.at("w:val"));
    else if (n == "w:highlight") { l.ink.behind = D::AUTO; for (auto& h : HIGHLIGHTS) if (x.at("w:val") == h.name) l.ink.behind = h.colour; }
    else if (n == "w:shd") { if (l.ink.behind == D::SAME) l.ink.behind = colourOf(x.at("w:fill")); }
    else return false;
    return true;
}
// And about paragraphs. was: the tabs there are already.
bool shapeOf(Xml& x, D& d, D::Looks& l, uint8_t was) {
    const std::string_view n = x.name;
    D::Shape& s = l.shape;
    if (n == "w:jc") s.align = alignOf(x.at("w:val"));
    else if (n == "w:ind") {
        if (has(x, "w:left", "w:start")) s.left = twips(number(either(x, "w:left", "w:start")));
        if (has(x, "w:right", "w:end")) s.right = twips(number(either(x, "w:right", "w:end")));
        if (x.has("w:hanging")) s.first = twips(-number(x.at("w:hanging"))); else if (x.has("w:firstLine")) s.first = twips(number(x.at("w:firstLine")));
    } else if (n == "w:spacing") {
        if (x.has("w:before")) s.before = int16_t(std::clamp(number(x.at("w:before")), 0, 31680));
        if (x.has("w:after")) s.after = int16_t(std::clamp(number(x.at("w:after")), 0, 31680));
        if (x.has("w:line")) { s.line = int16_t(std::clamp(number(x.at("w:line")), 1, 31680)); const std::string r = x.at("w:lineRule"); s.rule = r == "exact" ? 1 : r == "atLeast" ? 2 : 0; }
    } else if (n == "w:keepNext") { if (!off(x.at("w:val"))) s.keep |= 1; }
    else if (n == "w:keepLines") { if (!off(x.at("w:val"))) s.keep |= 2; }
    else if (n == "w:shd") s.shade = colourOf(x.at("w:fill"));
    else if (n == "w:tabs") {
        std::vector<D::Tab> t = d.tabs[was];
        for (int k = 1; k && x.next() != Xml::END;) {
            if (x.kind == Xml::CLOSE) { k--; continue; }
            if (x.kind != Xml::OPEN) continue;
            k++;
            if (!x.is("w:tab")) continue;
            const std::string v = x.at("w:val"), lead = x.at("w:leader");
            const D::Tab one{twips(number(x.at("w:pos"))), uint8_t(v == "center" ? D::CENTRE : v == "right" || v == "end" ? D::RIGHT : v == "decimal" ? D::BOTH : D::LEFT), lead == "dot" || lead == "middleDot" ? '.' : lead == "hyphen" ? '-' : lead == "underscore" || lead == "heavy" ? '_' : '\0'};
            std::erase_if(t, [&](const D::Tab& o) { return o.at == one.at; });
            if (v != "clear" && v != "bar" && t.size() < 40) t.push_back(one);
        }
        std::sort(t.begin(), t.end(), [](const D::Tab& a, const D::Tab& b) { return a.at < b.at; });
        s.tabs = d.addTabs(t);
    } else if (n == "w:pBdr") {
        D::Border b;
        for (int k = 1; k && x.next() != Xml::END;) {
            if (x.kind == Xml::CLOSE) { k--; continue; }
            if (x.kind != Xml::OPEN) continue;
            k++;
            const int i = x.is("w:top") ? 0 : x.is("w:left") || x.is("w:start") ? 1 : x.is("w:bottom") ? 2 : x.is("w:right") || x.is("w:end") ? 3 : -1;
            if (i < 0) continue;
            const std::string v = x.at("w:val");
            if (v.empty() || v == "nil" || v == "none") continue;
            b.side[i] = {uint8_t(v == "double" ? 2 : v == "dotted" ? 3 : v == "dashed" || v == "dashSmallGap" ? 4 : 1), uint8_t(std::clamp(number(x.at("w:sz")), 2, 96)), uint8_t(std::clamp(number(x.at("w:space")), 0, 31)), colourOf(x.at("w:color"))};
        }
        s.border = d.addBorder(b);
    } else return false;
    return true;
}

struct Docx {
    const Unzip& z;
    D& d;
    Build b;
    Styles& styles;
    const Themes& themes;
    struct Kindof { int id; uint8_t levels; };       // which numbers mean bullets: a bit for each level that has them
    std::vector<Kindof> lists;
    struct Rel { std::string id, target; };
    std::vector<Rel> rels;
    std::string headerId = {}, footerId = {};
    bool cellLines = false;
    bool outer = true;                               // in the document itself, not what's at the top or bottom

    const Rel* find(const std::string& id) const { for (auto& r : rels) if (r.id == id) return &r; return nullptr; }
    void readRels(const char* name) { readRels(std::string(name)); }
    void readRels(const std::string& name) {
        std::string s;
        if (!z.get(name, s, XML_MOST)) return;
        Xml x(s);
        while (x.next() != Xml::END) if (x.kind == Xml::OPEN && x.is("Relationship")) { std::string t = x.at("Target"); if (t.compare(0, 6, "/word/") == 0) t = t.substr(6); rels.push_back({x.at("Id"), t}); }
    }
    void readLists() {
        std::string s;
        if (!z.get("word/numbering.xml", s, XML_MOST)) return;
        std::vector<Kindof> abstract;
        Xml x(s);
        int level = 0;
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("w:abstractNum")) abstract.push_back({number(x.at("w:abstractNumId")), 0});
            else if (x.is("w:lvl")) level = number(x.at("w:ilvl"));
            else if (x.is("w:numFmt") && !abstract.empty() && level >= 0 && level < 8 && x.at("w:val") == "bullet") abstract.back().levels |= uint8_t(1 << level);
            else if (x.is("w:num")) lists.push_back({number(x.at("w:numId")), 0});
            else if (x.is("w:abstractNumId") && !lists.empty()) { const int id = number(x.at("w:val")); for (auto& a : abstract) if (a.id == id) lists.back().levels = a.levels; }
        }
    }

    // A picture, from a w:drawing that's just been opened. Nothing if it's something else that's drawn.
    std::shared_ptr<const D::Object> picture(Xml& x) {
        auto o = std::make_shared<D::Object>();
        for (int n = 1; n && x.next() != Xml::END;) {
            if (x.kind == Xml::CLOSE) { n--; continue; }
            if (x.kind != Xml::OPEN) continue;
            n++;
            if (x.is("wp:anchor")) b.lose("where pictures sit");
            else if (x.is("wp:extent")) { o->picture.w = std::clamp(number(x.at("cx")) / 635, 20, 31680); o->picture.h = std::clamp(number(x.at("cy")) / 635, 20, 31680); }
            else if (x.is("a:blip")) if (const Rel* rel = find(x.at("r:embed"))) {
                const size_t dot = rel->target.rfind('.');
                if (dot != std::string::npos && z.get("word/" + rel->target, o->picture.data, 1000000)) o->picture.kind = rel->target.substr(dot + 1);
            }
        }
        if (o->picture.data.empty() || !o->picture.w) { b.lose("drawings"); return nullptr; }
        return o;
    }

    std::shared_ptr<const D::Object> table(Xml& x, int depth) {
        auto o = std::make_shared<D::Object>();
        D::Table& t = o->table;
        t.lines = false;
        std::string style;
        for (int n = 1; n && x.next() != Xml::END && !b.full;) {
            if (x.kind == Xml::CLOSE) { n--; continue; }
            if (x.kind != Xml::OPEN) continue;
            n++;
            if (x.is("w:tblStyle")) { style = x.at("w:val"); if (style != "TableNormal") t.lines = true; if (style != "TableNormal" && style != "TableGrid") b.lose("a table's own look"); }
            else if (x.is("w:tblBorders")) {
                bool any = false, none = false;
                for (int k = 1; k && x.next() != Xml::END;) { if (x.kind == Xml::CLOSE) k--; else if (x.kind == Xml::OPEN) { k++; const std::string v = x.at("w:val"); (v == "nil" || v == "none" ? none : any) = true; } }
                n--;
                t.lines = any;
                if (any && none) b.lose("some of a table's lines");
            } else if (x.is("w:gridCol")) { if (t.widths.size() < 63) t.widths.push_back(uint16_t(std::clamp(number(x.at("w:w")), 100, 31680))); }
            else if (x.is("w:tr")) { if (t.rows.size() < 1000) t.rows.emplace_back(); }
            else if (x.is("w:tc")) {
                n--;
                D::Cell c;
                D::Para was = std::move(b.now);
                b.now = {};
                auto* to = b.out;
                b.out = &c.paras;
                cellLines = false;
                body(x, "w:tc", depth + 1, &c);
                t.lines |= cellLines;
                b.out = to; b.now = std::move(was);
                if (c.paras.empty()) c.paras.emplace_back();
                if (!t.rows.empty() && t.rows.back().size() < 63) t.rows.back().push_back(std::move(c));
            } else if (x.is("w:tblPrChange") || x.is("w:trPrChange")) { x.skip(); n--; }
        }
        std::erase_if(t.rows, [](auto& row) { return row.empty(); });
        if (t.rows.empty()) return nullptr;
        size_t wide = 1;
        for (auto& row : t.rows) { size_t k = 0; for (auto& c : row) k += c.span; wide = std::max(wide, k); }
        if (wide > 63) return nullptr;
        while (t.widths.size() < wide) t.widths.push_back(uint16_t(9000 / wide));
        t.widths.resize(wide);
        return o;
    }

    // Everything up to where until closes. cell: what it's in, if that's a table.
    void body(Xml& x, std::string_view until, int depth, D::Cell* cell = nullptr) {
        D::Looks run;
        uint16_t marks = 0;
        bool known = true;                           // whether marks is what run comes to
        int num = -1, level = 0, stList = -1, stNumber = -1;
        bool inShape = false, inLetters = false, inRun = false, inPara = false;
        bool turn = false;                           // the page has, and it's what comes next that's on the new one
        bool afterPicture = false;
        uint8_t link = 0;
        std::shared_ptr<const D::Object> waiting;    // a table that the next paragraph's under
        struct Field { std::string what; bool shown = false, ours = false; uint8_t was = 0; };
        std::vector<Field> fields;
        auto finish = [&] {                          // what its style and its list come to
            if (num < 0) num = stNumber;
            if (num > 0) {
                b.now.list = D::NUMBER; b.now.level = deep(level);
                for (auto& l : lists) if (l.id == num) b.now.list = l.levels >> std::clamp(level, 0, 7) & 1 ? D::BULLET : D::NUMBER;
            } else if (num < 0 && stList >= 0) b.now.list = uint8_t(stList);
            if (d.styles[b.now.kind].outline || b.now.kind == D::TITLE) b.now.list = D::NONE;
            if (!b.now.list) b.now.level = 0;
        };
        auto split = [&] { const auto was = b.now; finish(); b.end(); b.now.kind = was.kind; b.now.own = was.own; };
        auto markNow = [&] { if (!known) { known = true; D::Looks l = run; if (link) l.ink.link = link; marks = b.mark(l); } return marks; };
        auto muted = [&] { for (auto& f : fields) if (f.ours || !f.shown) return true; return false; };
        auto put = [&](std::string_view t) {
            if (muted()) return;
            if (turn && !t.empty()) { turn = false; if (!b.now.text.empty() || b.now.object) split(); b.now.page = true; }
            if (afterPicture && t == "\n") { afterPicture = false; return; }          // (which is only there to put the words under it)
            afterPicture = false;
            b.put(t, markNow());
        };
        // What a field shows is worked out here, if it's one of these.
        auto field = [&](const std::string& what) {
            std::string w;
            for (char c : what) { if (c == ' ') { if (!w.empty()) break; } else w += c; }
            const char32_t c = w == "PAGE" ? D::PAGE : w == "NUMPAGES" ? D::PAGES : (w == "DATE" || w == "TIME") && !outer ? D::DATE : U'\0';
            if (c) b.letter(c, markNow());
            if (w == "TOC") b.lose("a list of contents that keeps itself up");
            if (w == "HYPERLINK") { const size_t a = what.find('"'), e = what.find('"', a + 1); if (a != what.npos && e != what.npos) { link = d.addLink(what.substr(a + 1, e - a - 1)); known = false; } }
            return c != 0;
        };
        auto style = [&](const std::string& id) {
            Found* f = styles.find(id, false);
            if (f) b.now.kind = uint8_t(styles.need(f));
            stList = stNumber = -1;
            for (int n = 0; f && n < 8; n++) { if (stList < 0) stList = f->list; if (stNumber < 0) stNumber = f->number; f = styles.find(f->based, false); }
        };
        while (x.next() != Xml::END && !b.full) {
            if (x.kind == Xml::CLOSE) {
                if (x.is(until)) break;
                if (x.is("w:p")) {
                    finish();
                    if (waiting) { if (b.now.object) { D::Para p = std::move(b.now); b.now = {}; b.now.object = std::move(waiting); b.end(); b.now = std::move(p); } else b.now.object = std::move(waiting); waiting = nullptr; }
                    b.end();
                    inPara = false; link = 0;
                } else if (x.is("w:pPr")) inShape = false;
                else if (x.is("w:rPr")) inLetters = false;
                else if (x.is("w:r")) inRun = false;
                else if (x.is("w:hyperlink")) { link = 0; known = false; }
                else if (x.is("w:fldSimple")) { if (!fields.empty()) fields.pop_back(); }
                continue;
            }
            if (x.kind != Xml::OPEN) continue;
            const std::string_view n = x.name;
            if (n == "w:t") {
                while (x.next() == Xml::TEXT) { std::string t; Xml::plain(x.raw, t); for (char& c : t) if (uint8_t(c) < 32) c = ' '; put(t); }
            } else if (n == "w:p") {
                inPara = true; inShape = inLetters = inRun = afterPicture = false;
                if (turn && b.now.text.empty()) { turn = false; b.now.page = true; }
                num = stList = stNumber = -1; level = 0; run = {}; known = false;
            } else if (n == "w:r") { inRun = true; run = {}; known = false; }
            else if (n == "w:pPr") inShape = inPara;
            else if (n == "w:rPr") inLetters = true;
            else if (n == "w:pStyle") { if (inShape) style(x.at("w:val")); }
            else if (n == "w:rStyle") { if (inRun) { D::Looks l = styles.words(x.at("w:val")); lay(l, run); run = l; known = false; } }
            else if (n == "w:numId" && inShape) num = number(x.at("w:val"));
            else if (n == "w:ilvl" && inShape) level = number(x.at("w:val"));
            else if (n == "w:tab" && !inShape) put("\t");
            else if (n == "w:br") { if (x.at("w:type") == "page") { if (outer && !depth) turn = true; } else put("\n"); }
            else if (n == "w:cr") put("\n");
            else if (n == "w:noBreakHyphen") put("-");
            else if (n == "w:pageBreakBefore" && inShape) b.now.page = !off(x.at("w:val"));
            else if (n == "w:tbl") {
                if (depth > 1) { b.lose("a table inside a table's table"); x.skip(); continue; }
                if (waiting) { b.now = {}; b.now.object = std::move(waiting); b.end(); }
                D::Para was = std::move(b.now);
                b.now = {};
                waiting = table(x, depth);
                b.now = std::move(was);
            } else if (n == "w:drawing") {
                if (muted()) { x.skip(); continue; }
                if (auto p = picture(x)) {
                    if (!b.now.text.empty() || b.now.object) split();
                    if (turn) { turn = false; b.now.page = true; }
                    b.now.object = std::move(p);
                    afterPicture = true;
                }
            }
            else if (n == "w:pict" || n == "w:object") { b.lose("older drawings"); x.skip(); }
            else if (n == "mc:Fallback") x.skip();
            else if (n == "w:del" || n == "w:moveFrom") { if (inPara && !inShape) { b.lose("changes someone suggested"); x.skip(); } }
            else if (n == "w:ins") { if (inPara && !inShape) b.lose("changes someone suggested"); }
            else if (n == "w:footnoteReference" || n == "w:endnoteReference") b.lose("footnotes");
            else if (n == "w:commentReference") b.lose("comments");
            else if (n == "w:headerReference" || n == "w:footerReference") { const std::string v = x.at("w:type"); if (v == "default") (n == "w:headerReference" ? headerId : footerId) = x.at("r:id"); }
            else if (n == "w:titlePg") { if (!off(x.at("w:val"))) b.lose("a first page that's different"); }
            else if (n == "w:sectPr") { if (inPara) b.lose("sections"); }
            else if (n == "w:hyperlink") {
                if (const Rel* rel = find(x.at("r:id"))) link = d.addLink(rel->target); else if (x.has("w:anchor")) link = d.addLink("#" + x.at("w:anchor"));
                known = false;
            }
            else if (n == "w:fldSimple") { fields.push_back({"", true, false, 0}); fields.back().ours = field(x.at("w:instr")); }
            else if (n == "w:fldChar") {
                const std::string v = x.at("w:fldCharType");
                if (v == "begin") fields.push_back({"", false, false, link});
                else if (v == "separate") { if (!fields.empty()) { Field f = fields.back(); fields.pop_back(); const bool quiet = muted(); f.shown = true; f.ours = !quiet && field(f.what); fields.push_back(f); } }
                else if (v == "end" && !fields.empty()) { const Field f = fields.back(); fields.pop_back(); if (!f.shown && !muted()) field(f.what); link = f.was; known = false; }
            }
            else if (n == "w:instrText") { while (x.next() == Xml::TEXT) if (!fields.empty()) Xml::plain(x.raw, fields.back().what); }
            else if (n == "w:delText") x.skip();
            else if (n == "m:oMath") b.lose("equations");
            else if (n == "w:caps" || n == "w:smallCaps") { if (inRun && !off(x.at("w:val"))) b.lose("capitals from a look"); }
            else if (n == "w:sdtPr" || n == "w:sectPrChange" || n == "w:pPrChange" || n == "w:rPrChange" || n == "w:tcPrChange") x.skip();
            else if (n == "w:gridSpan" && cell) cell->span = uint8_t(std::clamp(number(x.at("w:val")), 1, 63));
            else if (n == "w:vMerge" && cell) cell->joined = x.at("w:val") != "restart";
            else if (n == "w:cols") { if (number(x.at("w:num")) > 1) b.lose("columns"); }
            else if (n == "w:pgSz") { d.page.w = std::clamp(number(x.at("w:w")), 1000, 31680); d.page.h = std::clamp(number(x.at("w:h")), 1000, 31680); }
            else if (n == "w:pgMar") { d.page.top = std::clamp(std::abs(number(x.at("w:top"))), 0, 10000); d.page.right = std::clamp(number(x.at("w:right")), 0, 10000); d.page.bottom = std::clamp(std::abs(number(x.at("w:bottom"))), 0, 10000); d.page.left = std::clamp(number(x.at("w:left")), 0, 10000); }
            else if (n == "w:tcBorders" && cell) { bool none = false, any = false; for (int k = 1; k && x.next() != Xml::END;) { if (x.kind == Xml::CLOSE) k--; else if (x.kind == Xml::OPEN) { k++; const std::string v = x.at("w:val"); (v == "nil" || v == "none" ? none : any) = true; } } cellLines |= any; if (none && any) b.lose("some of a table's lines"); }
            else if (n == "w:shd" && cell && !inPara) cell->shade = colourOf(x.at("w:fill"));
            else if (inLetters && inRun) { if (lettersOf(x, d, run, themes)) known = false; }
            else if (inShape && !inLetters) { D::Looks l; l.shape = b.now.own; if (shapeOf(x, d, l, d.shapeOf(b.now).tabs)) b.now.own = l.shape; }
        }
        if (!b.now.text.empty() || b.now.object) { finish(); b.end(); }
        if (waiting) { b.now = {}; b.now.object = std::move(waiting); b.end(); }
        b.now = {};
    }
};

const char* readDocx(const Unzip& z, D& d) {
    std::string s;
    Themes themes;
    if (z.get("word/theme/theme1.xml", s, XML_MOST)) {
        Xml x(s);
        std::string* to = nullptr;
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("a:majorFont")) to = &themes.heads; else if (x.is("a:minorFont")) to = &themes.words;
            else if (x.is("a:latin") && to) { *to = x.at("typeface"); to = nullptr; }
        }
    }
    Styles styles{d, {}};
    D::Looks usual;                                  // for the whole document
    std::string ordinary = "Normal";
    if (z.get("word/styles.xml", s, XML_MOST)) {
        for (auto& st : d.styles) st.own = {};       // the file has its own ideas
        Xml x(s);
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("w:docDefaults")) {
                for (int n = 1; n && x.next() != Xml::END;) { if (x.kind == Xml::CLOSE) n--; else if (x.kind == Xml::OPEN) { n++; if (!lettersOf(x, d, usual, themes) && shapeOf(x, d, usual, 0) && (x.is("w:tabs") || x.is("w:pBdr"))) n--; } }
                continue;
            }
            if (!x.is("w:style")) continue;
            Found st;
            st.id = st.name = x.at("w:styleId");
            const std::string type = x.at("w:type");
            st.words = type == "character"; st.own = x.at("w:customStyle") == "1";
            const bool first = x.at("w:default") == "1" || x.at("w:default") == "true";
            if (type == "table" || type == "numbering") { x.skip(); continue; }
            bool inPara = false;
            for (int n = 1; n && x.next() != Xml::END;) {
                if (x.kind == Xml::CLOSE) { n--; if (x.is("w:pPr")) inPara = false; continue; }
                if (x.kind != Xml::OPEN) continue;
                n++;
                if (x.is("w:pPr")) inPara = true;
                else if (x.is("w:name")) {
                    std::string v = st.name = x.at("w:val");
                    for (char& c : v) if (c >= 'A' && c <= 'Z') c = char(c + 32);
                    if (!st.words) {
                        if (v == "title") st.kind = D::TITLE;
                        else if (v == "heading 1" || v == "heading 2" || v == "heading 3") st.kind = v[8] - '0';
                        else if (v == "normal") st.kind = D::BODY;
                        else if (v.compare(0, 11, "list bullet") == 0) st.list = D::BULLET;
                        else if (v.compare(0, 11, "list number") == 0) st.list = D::NUMBER;
                    }
                } else if (x.is("w:basedOn")) st.based = x.at("w:val");
                else if (x.is("w:numId")) st.number = number(x.at("w:val"));
                else if (x.is("w:outlineLvl")) st.outline = std::clamp(number(x.at("w:val")), 0, 9) % 9 + 1;
                else if (x.is("w:rPrChange") || x.is("w:pPrChange")) { x.skip(); n--; }
                else if (inPara) { if (shapeOf(x, d, st.l, 0) && (x.is("w:tabs") || x.is("w:pBdr"))) n--; }
                else lettersOf(x, d, st.l, themes);
            }
            if (first && !st.words) { st.kind = D::BODY; ordinary = st.id; }
            if (st.id == st.based) st.based.clear();
            styles.all.push_back(std::move(st));
        }
        Found* f = styles.find(ordinary, false);
        if (!f) { styles.all.push_back({}); f = &styles.all.back(); f->id = ordinary; f->kind = D::BODY; }
        lay(usual, f->l); f->l = usual;
        styles.need(f);
        complete(d);
        for (size_t i = 0; i < styles.all.size(); i++) if (!styles.all[i].words && (styles.all[i].own || styles.all[i].kind > 0)) styles.need(&styles.all[i]);
        // (Any that it hasn't got are as they are in a new one.)
        D fresh;
        for (int k = D::HEAD1; k < D::OWN; k++) { bool there = false; for (auto& a : styles.all) there |= a.here == k; if (!there) { d.styles[size_t(k)].own = fresh.styles[size_t(k)].own; d.styles[size_t(k)].own.ink.font = 0; } }
        d.settle();
    }
    Docx o{z, d, {d, {}}, styles, themes, {}, {}};
    o.readLists();
    if (!z.get("word/document.xml", s, XML_MOST)) return z.has("word/document.xml") ? "It's too big, or damaged" : "It isn't a Word document";
    o.readRels("word/_rels/document.xml.rels");
    Xml x(s);
    o.body(x, "w:document", 0);
    // What's at the top and bottom of every page.
    for (auto [id, to] : {std::pair{&o.headerId, &d.header}, std::pair{&o.footerId, &d.footer}}) {
        const Docx::Rel* rel = o.find(*id);
        std::string h;
        if (id->empty() || !rel || !z.get("word/" + rel->target, h, XML_MOST)) continue;
        const std::string part = rel->target;
        o.rels.clear(); o.readRels("word/_rels/" + part + ".rels");
        o.b.out = to; o.b.now = {}; o.outer = false;
        Xml y(h);
        o.body(y, "", 0);
        o.outer = true;
        o.rels.clear(); o.readRels("word/_rels/document.xml.rels");
        if (std::all_of(to->begin(), to->end(), [](const D::Para& p) { return p.text.empty() && !p.object; })) to->clear();
    }
    return o.b.full ? "It's too long to open here" : nullptr;
}

// ------------------------------------------------------------ OpenOffice's

int measure(const std::string& s) {                  // "2.54cm" in 20ths of a point
    char* e = nullptr;
    const char* p = s.c_str();
    // (By hand, as the Psion's sums with fractions are slow and this is all it needs.)
    long whole = strtol(p, &e, 10);
    const bool minus = *p == '-';
    long part = 0;
    if (*e == '.') { e++; for (int i = 0; i < 4; i++) { part *= 10; if (*e >= '0' && *e <= '9') part += *e++ - '0'; } while (*e >= '0' && *e <= '9') e++; }
    whole = std::clamp(minus ? -whole : whole, 0L, 20000L);
    const int64_t v = int64_t(whole) * 10000 + part;             // in 10000ths
    const std::string_view u = e;
    const int64_t r = u == "cm" ? (v * 144000 / 254 + 500000) / 1000000 : u == "mm" ? (v * 14400 / 254 + 500000) / 1000000 : u == "in" ? (v * 1440 + 5000) / 10000 : (v * 20 + 5000) / 10000;
    return int(minus ? -std::min<int64_t>(r, 31680) : std::min<int64_t>(r, 31680));
}

struct Face { std::string name, family; };
void bare(std::string& v) { if (v.size() > 1 && (v[0] == '\'' || v[0] == '"') && v.back() == v[0]) v = v.substr(1, v.size() - 2); }

struct Odt {
    Build& b;
    Styles styles;
    std::vector<Found> own;                          // those that are only there to say what one paragraph or a few letters look like
    std::vector<std::pair<std::string, uint8_t>> lists;           // a bit for each level that has numbers
    std::vector<Face> faces;
    D::Looks usual;
    std::string layout;
    struct Wide { std::string name; uint16_t w; };
    struct CellLook { std::string name; int32_t shade; bool lines, none; };
    std::vector<Wide> wide = {};
    std::vector<CellLook> cells = {};
    std::string header = {}, footer = {};                 // as they're written
    int heads = 0, tall = 0, topBy = 0, bottomBy = 0;
    int* edge = nullptr;
    const Unzip* z = nullptr;

    static std::string whole(Xml& x) { const char* from = x.place(); x.skip(); return {from, size_t(x.place() - from)}; }

    D::Side side(const std::string& v) {             // "0.5pt solid #000000"
        D::Side s;
        if (v.empty() || v == "none" || v == "hidden") return s;
        s.line = v.find("double") != v.npos ? 2 : v.find("dotted") != v.npos ? 3 : v.find("dashed") != v.npos ? 4 : 1;
        s.size = uint8_t(std::clamp(measure(v.substr(0, v.find(' '))) * 8 / 20, 2, 96));
        const size_t h = v.find('#');
        s.colour = h == v.npos ? int32_t(D::AUTO) : colourOf(std::string_view(v).substr(h, 7));
        if (!s.colour) s.colour = D::AUTO;
        return s;
    }

    // looks: only what paragraphs and letters look like, from a file that's been read already.
    void read(std::string_view s, bool content, bool looks = false) {
        D& d = b.d;
        Xml x(s);
        Found f;
        bool in = false, table = false, list = false, ordinary = false;
        while (x.next() != Xml::END) {
            if (x.kind == Xml::CLOSE) {
                if (x.is("style:style") && in) {
                    in = false;
                    if (ordinary) own.push_back(std::move(f)); else if (!looks) styles.all.push_back(std::move(f));
                } else if (x.is("style:default-style") && in) { in = false; if (f.first) usual = f.l; }
                else if (x.is("text:list-style")) list = false;
                else if (x.is("office:automatic-styles")) ordinary = false;
                continue;
            }
            if (x.kind != Xml::OPEN) continue;
            if (x.is("office:body") || (looks && x.is("office:master-styles"))) return;
            if (x.is("office:automatic-styles")) ordinary = true;
            else if (x.is("style:font-face")) { std::string v = x.at("svg:font-family"); v = v.substr(0, v.find(',')); bare(v); faces.push_back({x.at("style:name"), v}); }
            else if (x.is("style:style") || x.is("style:default-style")) {
                f = {};
                f.id = x.at("style:name"); f.based = x.at("style:parent-style-name");
                f.name = x.has("style:display-name") ? x.at("style:display-name") : f.id;
                const std::string family = x.at("style:family"), &v = f.id;
                in = family == "paragraph" || family == "text"; table = family == "table-cell" || family == "table-column";
                f.words = family == "text"; f.first = !f.words;          // (which says that it's the usual for paragraphs)
                f.own = !x.has("style:class");
                if (!content || !ordinary) {
                    if (!f.words) f.kind = v == "Title" ? int(D::TITLE) : v == "Heading_20_1" ? 1 : v == "Heading_20_2" ? 2 : v == "Heading_20_3" ? 3 : v == "Standard" ? 0 : -1;
                    f.outline = std::clamp(number(x.at("style:default-outline-level")), 0, 9);
                    if (f.kind > 0 && f.kind < 4) f.outline = f.kind;
                }
                if (f.id == f.based) f.based.clear();
            } else if (in && x.is("style:text-properties")) letters(x, f.l);
            else if (in && x.is("style:paragraph-properties")) {
                D::Shape& p = f.l.shape;
                if (x.has("fo:text-align")) p.align = alignOf(x.at("fo:text-align"));
                f.page = x.at("fo:break-before") == "page";
                auto length = [&](const char* a, int16_t& to, bool least) { if (!x.has(a)) return; const std::string v = x.at(a); if (!v.empty() && v.back() != '%') to = int16_t(std::max(measure(v), least ? 0 : -31680)); };
                if (x.has("fo:margin")) { length("fo:margin", p.left, false); p.right = p.left; length("fo:margin", p.before, true); p.after = p.before; }
                length("fo:margin-left", p.left, false); length("fo:margin-right", p.right, false); length("fo:margin-top", p.before, true); length("fo:margin-bottom", p.after, true); length("fo:text-indent", p.first, false);
                if (x.has("fo:line-height")) {
                    const std::string v = x.at("fo:line-height");
                    if (v == "normal" || v.empty()) { p.line = 240; p.rule = 0; }
                    else if (v.back() == '%') { p.line = int16_t(std::clamp((number(v) * 240 + 50) / 100, 1, 31680)); p.rule = 0; }
                    else { p.line = int16_t(std::max(1, measure(v))); p.rule = 1; }
                }
                if (x.has("style:line-height-at-least")) { p.line = int16_t(std::max(1, measure(x.at("style:line-height-at-least")))); p.rule = 2; }
                if (x.has("fo:background-color")) p.shade = colourOf(x.at("fo:background-color"));
                if (x.at("fo:keep-with-next") == "always") p.keep |= 1;
                if (x.at("fo:keep-together") == "always") p.keep |= 2;
                static const char* const SIDES[] = {"fo:border-top", "fo:border-left", "fo:border-bottom", "fo:border-right"};
                static const char* const PADS[] = {"fo:padding-top", "fo:padding-left", "fo:padding-bottom", "fo:padding-right"};
                D::Border o;
                bool any = false;
                for (int i = 0; i < 4; i++) {
                    const char* a = x.has(SIDES[i]) ? SIDES[i] : "fo:border";
                    if (!x.has(a)) continue;
                    any = true;
                    o.side[i] = side(x.at(a));
                    if (o.side[i].line) o.side[i].space = uint8_t(std::clamp((measure(either(x, PADS[i], "fo:padding")) + 10) / 20, 0, 31));
                }
                if (any) p.border = d.addBorder(o);
            } else if (in && x.is("style:tab-stops")) {
                std::vector<D::Tab> t;
                for (int k = 1; k && x.next() != Xml::END;) {
                    if (x.kind == Xml::CLOSE) { k--; continue; }
                    if (x.kind != Xml::OPEN) continue;
                    k++;
                    if (!x.is("style:tab-stop") || t.size() >= 40) continue;
                    const std::string v = x.at("style:type"), lead = x.at("style:leader-text"), line = x.at("style:leader-style");
                    t.push_back({twips(measure(x.at("style:position"))), uint8_t(v == "center" ? D::CENTRE : v == "right" ? D::RIGHT : v == "char" ? D::BOTH : D::LEFT), !lead.empty() && lead[0] != ' ' ? (lead[0] == '-' || lead[0] == '_' ? lead[0] : '.') : line == "dotted" ? '.' : line == "solid" && lead.empty() ? '_' : '\0'});
                }
                std::sort(t.begin(), t.end(), [](const D::Tab& p, const D::Tab& q) { return p.at < q.at; });
                f.l.shape.tabs = d.addTabs(t);
            } else if (table && x.is("style:table-column-properties")) { wide.push_back({f.id, uint16_t(std::clamp(measure(x.at("style:column-width")), 100, 31680))}); }
            else if (table && x.is("style:table-cell-properties")) {
                CellLook c{f.id, x.has("fo:background-color") ? colourOf(x.at("fo:background-color")) : int32_t(D::AUTO), false, false};
                for (const char* a : {"fo:border", "fo:border-top", "fo:border-left", "fo:border-bottom", "fo:border-right"}) if (x.has(a)) (x.at(a) == "none" ? c.none : c.lines) = true;
                cells.push_back(c);
            } else if (x.is("text:list-style")) { lists.push_back({x.at("style:name"), 0}); list = true; }
            else if (list && x.is("text:list-level-style-number")) { const int n = number(x.at("text:level")); if (n > 0 && n < 9) lists.back().second |= uint8_t(1 << (n - 1)); }
            else if (x.is("style:header") || x.is("style:footer")) { if (!content && heads < 2) { heads++; const bool top = x.is("style:header"); (top ? header : footer) = whole(x); } }
            else if (x.is("style:header-first") || x.is("style:footer-first") || x.is("style:header-left") || x.is("style:footer-left")) { if (x.at("style:display") != "false") b.lose("a first page that's different"); }
            else if (!content && (x.is("style:header-style") || x.is("style:footer-style"))) edge = x.is("style:header-style") ? &d.page.top : &d.page.bottom;
            else if (!content && edge && x.is("style:header-footer-properties")) { if (tall < 2) { tall++; const bool top = edge == &d.page.top; (top ? topBy : bottomBy) = measure(x.has("svg:height") ? x.at("svg:height") : x.at("fo:min-height")) + measure(x.at(top ? "fo:margin-bottom" : "fo:margin-top")); } edge = nullptr; }
            else if (x.is("style:page-layout-properties") && !content && layout.empty()) {
                layout = "1";
                auto get = [&](const char* a, int& to, int least) { if (x.has(a)) to = std::clamp(measure(x.at(a)), least, 31680); else if (least == 0 && x.has("fo:margin")) to = std::clamp(measure(x.at("fo:margin")), 0, 31680); };
                get("fo:page-width", d.page.w, 1000); get("fo:page-height", d.page.h, 1000); get("fo:margin-top", d.page.top, 0); get("fo:margin-right", d.page.right, 0); get("fo:margin-bottom", d.page.bottom, 0); get("fo:margin-left", d.page.left, 0);
            } else if (x.is("style:columns") && number(x.at("fo:column-count")) > 1) b.lose("columns");
        }
    }
    void letters(const Xml& x, D::Looks& l) {
        auto mark = [&](const char* a, uint8_t m, const char* no) { if (!x.has(a)) return; if (x.at(a) == no) { l.off |= m; l.on = uint8_t(l.on & ~m); } else { l.on |= m; l.off = uint8_t(l.off & ~m); } };
        mark("fo:font-weight", D::BOLD, "normal"); mark("fo:font-style", D::SLOPE, "normal");
        mark("style:text-underline-style", D::UNDER, "none"); mark("style:text-line-through-style", D::STRUCK, "none");
        if (x.has("style:text-position")) {
            const std::string v = x.at("style:text-position");
            const int n = number(v);
            l.on = uint8_t(l.on & ~(D::RAISED | D::LOWERED));
            if (v.compare(0, 5, "super") == 0 || n > 0) l.on |= D::RAISED; else if (v.compare(0, 3, "sub") == 0 || n < 0) l.on |= D::LOWERED; else l.off |= D::RAISED | D::LOWERED;
        }
        std::string f = x.at("fo:font-family");
        bare(f);
        if (x.has("style:font-name")) { f = x.at("style:font-name"); for (auto& k : faces) if (k.name == f && !k.family.empty()) { f = k.family; break; } }
        if (!f.empty()) l.ink.font = b.d.addFont(f);
        if (x.has("fo:font-size")) { const std::string v = x.at("fo:font-size"); if (!v.empty() && v.back() != '%') l.ink.size = uint16_t(std::clamp((measure(v) + 5) / 10, 2, 1000)); }
        if (x.has("fo:color") && x.at("style:use-window-font-color") != "true") l.ink.colour = colourOf(x.at("fo:color")); else if (x.at("style:use-window-font-color") == "true") l.ink.colour = D::AUTO;
        if (x.has("fo:background-color")) l.ink.behind = colourOf(x.at("fo:background-color"));
    }
    Found* mine(const std::string& id, bool words) { for (size_t i = own.size(); i--;) if (own[i].words == words && own[i].id == id) return &own[i]; return nullptr; }
    std::shared_ptr<const D::Object> table(Xml& x, int depth) {
        auto o = std::make_shared<D::Object>();
        D::Table& t = o->table;
        t.lines = false;
        for (int n = 1; n && x.next() != Xml::END && !b.full;) {
            if (x.kind == Xml::CLOSE) { n--; continue; }
            if (x.kind != Xml::OPEN) continue;
            n++;
            auto times = [&](const char* a) { return x.has(a) ? std::clamp(number(x.at(a)), 1, 63) : 1; };
            if (x.is("table:table-column")) {
                uint16_t w = 1500;
                const std::string v = x.at("table:style-name");
                for (auto& k : wide) if (k.name == v) w = k.w;
                for (int k = times("table:number-columns-repeated"); k-- && t.widths.size() < 63;) t.widths.push_back(w);
            } else if (x.is("table:table-row")) { if (t.rows.size() < 1000) t.rows.emplace_back(); }
            else if (x.is("table:table-cell")) {
                n--;
                D::Cell c;
                c.span = uint8_t(times("table:number-columns-spanned"));
                const int down = x.has("table:number-rows-spanned") ? std::clamp(number(x.at("table:number-rows-spanned")), 1, 1000) : 1, again = times("table:number-columns-repeated");
                const std::string v = x.at("table:style-name");
                for (auto& k : cells) if (k.name == v) { c.shade = k.shade; t.lines |= k.lines; if (k.lines && k.none) b.lose("some of a table's lines"); }
                D::Para was = std::move(b.now);
                b.now = {};
                auto* to = b.out;
                b.out = &c.paras;
                text(x, "table:table-cell", depth + 1);
                b.out = to; b.now = std::move(was);
                if (c.paras.empty()) c.paras.emplace_back();
                if (t.rows.empty()) continue;
                auto& row = t.rows.back();
                if (down > 1) { size_t k = 0; for (auto& e : row) k += e.span; under.push_back({int(t.rows.size()), int(k), c.span, down - 1}); }
                for (int k = again; k-- && row.size() < 63;) row.push_back(c);
            } else if (x.is("table:covered-table-cell")) {
                // Covered from above, or by the one to its left, which has said so already.
                int column = 0;
                if (!t.rows.empty()) for (auto& e : t.rows.back()) column += e.span;
                int k = times("table:number-columns-repeated");
                for (auto& u : under) if (!t.rows.empty() && u.column == column && int(t.rows.size()) > u.row && int(t.rows.size()) <= u.row + u.down && k-- > 0) { D::Cell c; c.span = uint8_t(u.span); c.joined = true; c.paras.emplace_back(); t.rows.back().push_back(c); column += u.span; }
                x.skip(); n--;
            }
        }
        std::erase_if(t.rows, [](auto& row) { return row.empty(); });
        under.clear();
        if (t.rows.empty()) return nullptr;
        size_t most = 1;
        for (auto& row : t.rows) { size_t k = 0; for (auto& c : row) k += c.span; most = std::max(most, k); }
        if (most > 63) return nullptr;
        while (t.widths.size() < most) t.widths.push_back(uint16_t(9000 / most));
        t.widths.resize(most);
        return o;
    }
    struct Under { int row, column, span, down; };
    std::vector<Under> under = {};

    void text(Xml& x, std::string_view until, int depth) {
        D& d = b.d;
        std::vector<D::Looks> on;                    // the looks of each span that's open
        std::vector<uint8_t> numbered;               // and which kind each list is
        D::Looks run;
        uint16_t marks = 0;
        bool para = false, first = false, afterPicture = false;
        std::shared_ptr<const D::Object> waiting;    // a table that the next paragraph's under
        while (x.next() != Xml::END && !b.full) {
            if (x.kind == Xml::TEXT) {
                if (!para) continue;
                std::string t, q;
                Xml::plain(x.raw, t);
                for (char c : t) {                   // any number of spaces and new lines are one space
                    if (c == '\n' || c == '\t' || c == '\r') c = ' ';
                    if (c == ' ' && (q.empty() ? b.now.text.empty() || b.now.text.back() == ' ' : q.back() == ' ')) continue;
                    q += c;
                }
                if (!q.empty()) afterPicture = false;
                b.put(q, marks);
                continue;
            }
            const std::string_view n = x.name;
            if (x.kind == Xml::CLOSE) {
                if (n == until) break;
                if (n == "text:p" || n == "text:h") {
                    para = false;
                    if (waiting) { if (b.now.object) { D::Para p = std::move(b.now); b.now = {}; b.now.object = std::move(waiting); b.end(); b.now = std::move(p); } else b.now.object = std::move(waiting); waiting = nullptr; }
                    b.end();
                } else if (n == "text:span" || n == "text:a") { if (!on.empty()) { run = on.back(); on.pop_back(); marks = b.mark(run); } }
                else if (n == "text:list") { if (!numbered.empty()) numbered.pop_back(); }
                continue;
            }
            if (n == "text:p" || n == "text:h") {
                para = true; on.clear(); run = {}; marks = 0; afterPicture = false;
                const std::string name = x.at("text:style-name");
                Found* f = mine(name, false);
                Found* st = styles.find(f ? f->based : name, false);
                b.now.kind = uint8_t(st ? styles.need(st) : 0);
                if (n == "text:h" && !d.styles[b.now.kind].outline) b.now.kind = uint8_t(std::clamp(number(x.at("text:outline-level")), 1, 3));
                b.now.page = f ? f->page : st && st->page;
                if (f) { b.now.own = f->l.shape; run = f->l; run.shape = {}; marks = b.mark(run); }
                if (first && !numbered.empty() && !d.styles[b.now.kind].outline && b.now.kind != D::TITLE) { b.now.list = numbered.back(); b.now.level = deep(int(numbered.size()) - 1); }
                first = false;
            } else if (n == "text:span") { on.push_back(run); lay(run, words(x.at("text:style-name"))); marks = b.mark(run); }
            else if (n == "text:a") { on.push_back(run); run.ink.link = d.addLink(x.at("xlink:href")); marks = b.mark(run); }
            else if (n == "text:s") { const int c = x.has("text:c") ? std::clamp(number(x.at("text:c")), 0, 200) : 1; b.put(std::string(size_t(c), ' '), marks); }
            else if (n == "text:tab") b.put("\t", marks);
            else if (n == "text:line-break") { if (afterPicture) afterPicture = false; else b.put("\n", marks); }
            else if (n == "text:page-number") { b.letter(D::PAGE, marks); x.skip(); }
            else if (n == "text:page-count") { b.letter(D::PAGES, marks); x.skip(); }
            else if (n == "text:date" && b.out != &d.paras) { b.letter(D::DATE, marks); x.skip(); }
            else if (n == "text:list") {
                uint8_t kind = numbered.empty() ? uint8_t(D::BULLET) : numbered.back();
                const std::string v = x.at("text:style-name");
                for (auto& l : lists) if (l.first == v) kind = l.second >> std::min<size_t>(numbered.size(), 7) & 1 ? D::NUMBER : D::BULLET;
                numbered.push_back(kind);
            } else if (n == "text:list-item") first = true;
            else if (n == "table:table") {
                if (depth > 1) { b.lose("a table inside a table's table"); x.skip(); continue; }
                if (waiting) { b.now = {}; b.now.object = std::move(waiting); b.end(); }
                auto kept = std::move(under);
                under.clear();
                waiting = table(x, depth);
                under = std::move(kept);
            } else if (n == "draw:frame") {
                auto o = std::make_shared<D::Object>();
                o->picture.w = std::clamp(measure(x.at("svg:width")), 20, 31680); o->picture.h = std::clamp(measure(x.at("svg:height")), 20, 31680);
                if (x.at("text:anchor-type") != "as-char") b.lose("where pictures sit");
                bool other = false;
                for (int k = 1; k && x.next() != Xml::END;) {
                    if (x.kind == Xml::CLOSE) { k--; continue; }
                    if (x.kind != Xml::OPEN) continue;
                    k++;
                    if (x.is("draw:image") && o->picture.data.empty()) {
                        std::string h = x.at("xlink:href");
                        if (h.compare(0, 2, "./") == 0) h = h.substr(2);
                        const size_t dot = h.rfind('.');
                        if (dot != h.npos && z && z->get(h, o->picture.data, 1000000)) o->picture.kind = h.substr(dot + 1);
                    } else if (x.is("draw:object") || x.is("draw:text-box")) other = true;
                }
                if (other) b.lose("drawings");
                if (o->picture.data.empty() || !para) { b.lose("drawings"); continue; }
                if (!b.now.text.empty() || b.now.object) { const auto was = b.now; b.end(); b.now.kind = was.kind; b.now.own = was.own; }
                b.now.object = std::move(o);
                afterPicture = true;
            }
            else if (n == "draw:custom-shape" || n == "draw:g" || n == "draw:line") { b.lose("drawings"); x.skip(); }
            else if (n == "office:annotation") { b.lose("comments"); x.skip(); }
            else if (n == "text:note") { b.lose("footnotes"); x.skip(); }
            else if (n == "text:tracked-changes") { b.lose("changes someone suggested"); x.skip(); }
            else if (n == "text:table-of-content") b.lose("a list of contents that keeps itself up");
            else if (n == "text:sequence-decls" || n == "text:variable-decls" || n == "office:forms") x.skip();
        }
        if (!b.now.text.empty() || b.now.object) b.end();
        if (waiting) { b.now = {}; b.now.object = std::move(waiting); b.end(); }
        b.now = {};
    }
    D::Looks words(const std::string& id) { if (Found* f = mine(id, true)) { D::Looks l = styles.words(f->based); lay(l, f->l); return l; } return styles.words(id); }
};

const char* readOdt(const Unzip& z, D& d) {
    std::string s, body;
    Build b{d, {}};
    Odt o{b, {d, {}}, {}, {}, {}, {}, {}};
    const bool styled = z.get("styles.xml", s, XML_MOST);
    if (styled) o.read(s, false);
    o.own.clear();                                   // those are for its headers
    if (!z.get("content.xml", body, XML_MOST)) return z.has("content.xml") ? "It's too big, or damaged" : "It isn't an OpenOffice document";
    o.read(body, true);
    if (styled) {
        for (auto& st : d.styles) st.own = {};
        Found* f = o.styles.find("Standard", false);
        if (!f) { o.styles.all.push_back({}); f = &o.styles.all.back(); f->id = "Standard"; f->kind = D::BODY; }
        D::Looks l = o.usual; lay(l, f->l); f->l = l;
        o.styles.need(f);
        complete(d);
        for (size_t i = 0; i < o.styles.all.size(); i++) if (!o.styles.all[i].words && o.styles.all[i].kind > 0) o.styles.need(&o.styles.all[i]);
        for (size_t i = 0; i < o.styles.all.size(); i++) if (!o.styles.all[i].words && o.styles.all[i].own) o.styles.need(&o.styles.all[i]);
        D fresh;
        for (int k = D::HEAD1; k < D::OWN; k++) { bool there = false; for (auto& a : o.styles.all) there |= a.here == k; if (!there) { d.styles[size_t(k)].own = fresh.styles[size_t(k)].own; d.styles[size_t(k)].own.ink.font = 0; } }
        d.settle();
    }
    const size_t from = body.find("<office:text");
    if (from == body.npos) return "It isn't a document of words";
    o.z = &z;
    Xml x(std::string_view(body).substr(from));
    o.text(x, "office:text", 0);
    for (auto [h, to, by, room] : {std::tuple{&o.header, &d.header, o.topBy, &d.page.top}, std::tuple{&o.footer, &d.footer, o.bottomBy, &d.page.bottom}}) {
        if (h->empty()) continue;
        o.own.clear();
        o.read(s, false, true);                      // the looks that are only for these
        b.out = to; b.now = {};
        Xml y(*h);
        o.text(y, "", 0);
        *room = std::min(*room + by, 10000);
        if (std::all_of(to->begin(), to->end(), [](const D::Para& p) { return p.text.empty() && !p.object; })) to->clear();
    }
    return b.full ? "It's too long to open here" : nullptr;
}

// ------------------------------------------------------------ and writing them

const char HEAD[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
std::string str(int n) { return std::to_string(n); }

// Calls f for each stretch with the same marks, and g for tabs and new lines.
template <class F, class G> void stretches(const D::Para& p, F f, G g) {
    for (size_t i = 0; i < p.text.size();) {
        const uint16_t m = uint16_t(p.marks[i]);
        if (p.text[i] == '\t' || p.text[i] == '\n') { g(p.text[i], m); i++; continue; }
        size_t e = i + 1;
        while (e < p.text.size() && uint16_t(p.marks[e]) == m && p.text[e] != '\t' && p.text[e] != '\n') e++;
        f(std::string_view(p.text).substr(i, e - i), m);
        i = e;
    }
}

// The order that these go in matters to Word.
void lettersDocx(std::string& s, const D& d, uint8_t on, uint8_t off, const D::Ink& k) {
    auto mark = [&](const char* n, uint8_t m) { if (on & m) { s += "<w:"; s += n; s += "/>"; } else if (off & m) { s += "<w:"; s += n; s += " w:val=\"0\"/>"; } };
    if (k.font) { std::string f; Xml::put(f, d.fonts[k.font]); s += "<w:rFonts w:ascii=\"" + f + "\" w:hAnsi=\"" + f + "\" w:cs=\"" + f + "\"/>"; }
    mark("b", D::BOLD); mark("i", D::SLOPE); mark("strike", D::STRUCK);
    if (k.colour != D::SAME) { s += "<w:color w:val=\""; if (k.colour == D::AUTO) s += "auto"; else hex(s, k.colour); s += "\"/>"; }
    if (k.size) { const std::string z = str(k.size); s += "<w:sz w:val=\"" + z + "\"/><w:szCs w:val=\"" + z + "\"/>"; }
    const char* bright = nullptr;
    for (auto& h : HIGHLIGHTS) if (h.colour == k.behind) bright = h.name;
    if (bright) { s += "<w:highlight w:val=\""; s += bright; s += "\"/>"; }
    if (on & D::UNDER) s += "<w:u w:val=\"single\"/>"; else if (off & D::UNDER) s += "<w:u w:val=\"none\"/>";
    if (k.behind != D::SAME && !bright) { s += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\""; if (k.behind == D::AUTO) s += "auto"; else hex(s, k.behind); s += "\"/>"; }
    if (on & D::RAISED) s += "<w:vertAlign w:val=\"superscript\"/>"; else if (on & D::LOWERED) s += "<w:vertAlign w:val=\"subscript\"/>"; else if (off & (D::RAISED | D::LOWERED)) s += "<w:vertAlign w:val=\"baseline\"/>";
}
// was: the tabs that the style has. numbers: what goes with a list.
void shapeDocx(std::string& s, const D& d, const D::Shape& p, bool page, const std::string& numbers, uint8_t was) {
    if (p.keep & 1) s += "<w:keepNext/>";
    if (p.keep & 2) s += "<w:keepLines/>";
    if (page) s += "<w:pageBreakBefore/>";
    s += numbers;
    if (p.border) {
        static const char* const SIDES[] = {"top", "left", "bottom", "right"};
        static const char* const LINES[] = {"nil", "single", "double", "dotted", "dashed"};
        s += "<w:pBdr>";
        for (int i = 0; i < 4; i++) {
            const D::Side& e = d.borders[p.border].side[i];
            s += "<w:"; s += SIDES[i]; s += " w:val=\""; s += LINES[e.line]; s += "\"";
            if (e.line) { s += " w:sz=\"" + str(e.size) + "\" w:space=\"" + str(e.space) + "\" w:color=\""; if (e.colour < 0) s += "auto"; else hex(s, e.colour); s += "\""; }
            s += "/>";
        }
        s += "</w:pBdr>";
    }
    if (p.shade != D::SAME) { s += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\""; if (p.shade == D::AUTO) s += "auto"; else hex(s, p.shade); s += "\"/>"; }
    if (p.tabs) {
        static const char* const WAYS[] = {"left", "center", "right", "decimal"};
        const auto &t = d.tabs[p.tabs], &old = d.tabs[was];
        std::string in;
        for (auto& o : old) if (std::none_of(t.begin(), t.end(), [&](const D::Tab& k) { return k.at == o.at; })) in += "<w:tab w:val=\"clear\" w:pos=\"" + str(o.at) + "\"/>";
        for (auto& k : t) in += std::string("<w:tab w:val=\"") + WAYS[k.way & 3] + "\"" + (k.leader == '.' ? " w:leader=\"dot\"" : k.leader == '-' ? " w:leader=\"hyphen\"" : k.leader ? " w:leader=\"underscore\"" : "") + " w:pos=\"" + str(k.at) + "\"/>";
        if (!in.empty()) s += "<w:tabs>" + in + "</w:tabs>";
    }
    if (p.before != D::UNSET || p.after != D::UNSET || p.line != D::UNSET) {
        s += "<w:spacing";
        if (p.before != D::UNSET) s += " w:before=\"" + str(p.before) + "\"";
        if (p.after != D::UNSET) s += " w:after=\"" + str(p.after) + "\"";
        if (p.line != D::UNSET) s += " w:line=\"" + str(p.line) + "\" w:lineRule=\"" + (p.rule == 1 ? "exact" : p.rule == 2 ? "atLeast" : "auto") + "\"";
        s += "/>";
    }
    if (p.left != D::UNSET || p.right != D::UNSET || p.first != D::UNSET) {
        s += "<w:ind";
        if (p.left != D::UNSET) s += " w:left=\"" + str(p.left) + "\"";
        if (p.right != D::UNSET) s += " w:right=\"" + str(p.right) + "\"";
        if (p.first != D::UNSET) s += p.first < 0 ? " w:hanging=\"" + str(-p.first) + "\"" : " w:firstLine=\"" + str(p.first) + "\"";
        s += "/>";
    }
    if (p.align != 255) s += p.align == D::CENTRE ? "<w:jc w:val=\"center\"/>" : p.align == D::RIGHT ? "<w:jc w:val=\"right\"/>" : p.align == D::BOTH ? "<w:jc w:val=\"both\"/>" : "<w:jc w:val=\"left\"/>";
}

std::string idOf(const D& d, size_t i, bool odt) {   // a style's, which has to be plain and its own
    static const char* const WORD[] = {"Normal", "Heading1", "Heading2", "Heading3", "Title"};
    static const char* const OFFICE[] = {"Standard", "Heading_20_1", "Heading_20_2", "Heading_20_3", "Title"};
    if (i < D::OWN) return (odt ? OFFICE : WORD)[i];
    std::string s;
    for (char c : d.styles[i].name) if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z')) s += c;
    return s + "_" + str(int(i));
}

// The words of a stretch, and what's worked out on the page itself.
template <class F, class G> void pieces(std::string_view t, F f, G g) {
    size_t from = 0;
    for (size_t i = 0; i + 2 < t.size(); i++) if (t[i] == '\xEE' && t[i + 1] == '\x80' && uint8_t(t[i + 2]) >= 0x80 && uint8_t(t[i + 2]) <= 0x82) {
        if (i > from) f(t.substr(from, i - from));
        g(char32_t(0xE000 + (uint8_t(t[i + 2]) & 63)));
        i += 2; from = i + 1;
    }
    if (from < t.size()) f(t.substr(from));
}
// The cell that starts at a column of a row, or nullptr.
const D::Cell* cellAt(const D::Table& t, size_t row, int column) {
    if (row >= t.rows.size()) return nullptr;
    int k = 0;
    for (auto& c : t.rows[row]) { if (k == column) return &c; k += c.span; }
    return nullptr;
}

struct DocxOut {
    const D& d;
    int& lists;
    std::string s, rels;                             // what goes in the file, and what goes with it
    std::vector<const D::Picture*>& media;
    int drawn = 0;

    void picture(const D::Picture& p) {
        media.push_back(&p);
        const std::string n = str(int(media.size())), cx = std::to_string(int64_t(p.w) * 635), cy = std::to_string(int64_t(p.h) * 635), name = "image" + n + "." + p.kind;
        rels += "<Relationship Id=\"rIdP" + n + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"media/" + name + "\"/>";
        s += "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\"><wp:extent cx=\"" + cx + "\" cy=\"" + cy + "\"/><wp:docPr id=\"" + n + "\" name=\"Picture " + n + "\"/><a:graphic xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
             "<pic:pic xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:nvPicPr><pic:cNvPr id=\"" + n + "\" name=\"" + name + "\"/><pic:cNvPicPr/></pic:nvPicPr><pic:blipFill><a:blip r:embed=\"rIdP" + n + "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>"
             "<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" + cx + "\" cy=\"" + cy + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic></a:graphicData></a:graphic></wp:inline></w:drawing></w:r>";
    }
    void table(const D::Table& t) {
        s += "<w:tbl><w:tblPr><w:tblW w:w=\"0\" w:type=\"auto\"/>";
        if (t.lines) { s += "<w:tblBorders>"; for (const char* e : {"top", "left", "bottom", "right", "insideH", "insideV"}) s += std::string("<w:") + e + " w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/>"; s += "</w:tblBorders>"; }
        s += "<w:tblLayout w:type=\"fixed\"/></w:tblPr><w:tblGrid>";
        for (uint16_t w : t.widths) s += "<w:gridCol w:w=\"" + str(w) + "\"/>";
        s += "</w:tblGrid>";
        for (size_t r = 0; r < t.rows.size(); r++) {
            s += "<w:tr>";
            size_t k = 0;
            for (auto& c : t.rows[r]) {
                int w = 0;
                for (size_t i = k; i < std::min(k + c.span, t.widths.size()); i++) w += t.widths[i];
                s += "<w:tc><w:tcPr><w:tcW w:w=\"" + str(w) + "\" w:type=\"dxa\"/>";
                if (c.span > 1) s += "<w:gridSpan w:val=\"" + str(c.span) + "\"/>";
                const D::Cell* below = cellAt(t, r + 1, int(k));
                if (c.joined) s += "<w:vMerge/>"; else if (below && below->joined) s += "<w:vMerge w:val=\"restart\"/>";
                if (c.shade >= 0) { s += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\""; hex(s, c.shade); s += "\"/>"; }
                s += "</w:tcPr>";
                paras(c.paras);
                s += "</w:tc>";
                k += c.span;
            }
            s += "</w:tr>";
        }
        s += "</w:tbl>";
    }
    void paras(const std::vector<D::Para>& l) {
        static const D::Shape NOTHING;
        // Each run of numbers is a list of its own, so that it starts from 1.
        bool counting = false;
        int n = 0;
        for (auto& p : l) {
            if (!(++n & 15)) D::breathe();
            if (p.object && p.object->isTable()) table(p.object->table);
            if (p.list == D::NUMBER) { if (!counting) { counting = true; lists++; } } else if (p.list == D::NONE) counting = false;
            s += "<w:p>";
            if (p.kind || p.list || p.page || !(p.own == NOTHING)) {
                s += "<w:pPr>";
                if (p.kind) s += "<w:pStyle w:val=\"" + idOf(d, p.kind, false) + "\"/>";
                shapeDocx(s, d, p.own, p.page, p.list ? "<w:numPr><w:ilvl w:val=\"" + str(p.level) + "\"/><w:numId w:val=\"" + str(p.list == D::BULLET ? 1 : lists) + "\"/></w:numPr>" : "", d.styles[p.kind].all.shape.tabs);
                s += "</w:pPr>";
            }
            if (p.object && !p.object->isTable()) { picture(p.object->picture); if (!p.text.empty()) s += "<w:r><w:br/></w:r>"; }
            const uint8_t has = d.styles[p.kind].all.on;
            auto run = [&](uint16_t m, auto inside) {
                const uint8_t link = d.inkOf(m).link;
                if (link) {
                    std::string to; Xml::put(to, d.links[link]);
                    if (d.links[link][0] == '#') s += "<w:hyperlink w:anchor=\"" + to.substr(1) + "\">";
                    else {
                        const std::string id = "rIdL" + str(link);
                        if (rels.find("\"" + id + "\"") == rels.npos) rels += "<Relationship Id=\"" + id + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\" Target=\"" + to + "\" TargetMode=\"External\"/>";
                        s += "<w:hyperlink r:id=\"" + id + "\">";
                    }
                }
                s += "<w:r>";
                if (m) { const uint8_t differ = uint8_t(m & D::MARKS); s += "<w:rPr>"; lettersDocx(s, d, uint8_t(differ & ~has), uint8_t(differ & has), d.inkOf(m)); s += "</w:rPr>"; }
                inside();
                s += "</w:r>";
                if (link) s += "</w:hyperlink>";
            };
            stretches(p, [&](std::string_view t, uint16_t m) {
                pieces(t, [&](std::string_view w) { run(m, [&] { s += "<w:t xml:space=\"preserve\">"; Xml::put(s, w); s += "</w:t>"; }); },
                       [&](char32_t c) { run(m, [&] { s += "<w:fldChar w:fldCharType=\"begin\"/><w:instrText xml:space=\"preserve\"> "; s += c == D::PAGE ? "PAGE" : c == D::PAGES ? "NUMPAGES" : "DATE"; s += " </w:instrText><w:fldChar w:fldCharType=\"separate\"/><w:t>1</w:t><w:fldChar w:fldCharType=\"end\"/>"; }); });
            }, [&](char c, uint16_t m) { run(m, [&] { s += c == '\t' ? "<w:tab/>" : "<w:br/>"; }); });
            s += "</w:p>";
        }
    }
};
// What kind of file a picture's is, as mail has it.
std::string mimeOf(const std::string& kind) { std::string k = kind; for (char& c : k) if (c >= 'A' && c <= 'Z') c = char(c + 32); return "image/" + (k == "jpg" ? std::string("jpeg") : k == "svg" ? std::string("svg+xml") : k == "emf" || k == "wmf" ? "x-" + k : k == "tif" ? std::string("tiff") : k); }

#define WORD_NAMES "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\""
#define RELS "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"

std::string writeDocx(const D& d, uint32_t when) {
    Zip z(when);
    std::vector<const D::Picture*> media;
    int lists = 1;
    DocxOut body{d, lists, HEAD, "", media};
    body.s.reserve(d.size() * 5 / 4 + d.paras.size() * 60 + 4000);
    body.s += "<w:document " WORD_NAMES "><w:body>";
    body.paras(d.paras);
    std::string more, ends;                          // what's at the top and bottom of pages
    for (int i = 0; i < 2; i++) {
        const auto& l = i ? d.footer : d.header;
        if (l.empty()) continue;
        const std::string n = i ? "footer" : "header", tag = i ? "ftr" : "hdr";
        DocxOut o{d, lists, HEAD, "", media};
        o.s += "<w:" + tag + " " WORD_NAMES ">";
        o.paras(l);
        z.add("word/" + n + "1.xml", o.s + "</w:" + tag + ">");
        if (!o.rels.empty()) z.add("word/_rels/" + n + "1.xml.rels", std::string(HEAD) + RELS + o.rels + "</Relationships>");
        more += "<Override PartName=\"/word/" + n + "1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml." + n + "+xml\"/>";
        body.rels += "<Relationship Id=\"rId" + n + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/" + n + "\" Target=\"" + n + "1.xml\"/>";
        ends += "<w:" + n + "Reference w:type=\"default\" r:id=\"rId" + n + "\"/>";
    }
    std::string kinds;
    for (size_t i = 0; i < media.size(); i++) {
        const std::string e = "<Default Extension=\"" + media[i]->kind + "\" ContentType=\"" + mimeOf(media[i]->kind) + "\"/>";
        if (kinds.find(e) == kinds.npos) kinds += e;
        z.add("word/media/image" + str(int(i + 1)) + "." + media[i]->kind, media[i]->data);
    }
    z.add("[Content_Types].xml", std::string(HEAD) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>" + kinds +
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/><Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/>" + more + "</Types>");
    z.add("_rels/.rels", std::string(HEAD) + RELS "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>");
    z.add("word/_rels/document.xml.rels", std::string(HEAD) + RELS "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/>" + body.rels + "</Relationships>");
    std::string s = HEAD;
    s += "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:docDefaults><w:rPrDefault><w:rPr><w:lang w:val=\"en-GB\"/></w:rPr></w:rPrDefault><w:pPrDefault/></w:docDefaults>";
    for (size_t i = 0; i < d.styles.size(); i++) {
        const D::Style& t = d.styles[i];
        std::string name;
        if (i == 0) name = "Normal"; else if (i < 4) name = "heading " + str(int(i)); else if (i == 4) name = "Title"; else Xml::put(name, t.name);
        s += "<w:style w:type=\"paragraph\"" + std::string(i ? "" : " w:default=\"1\"") + (i < D::OWN ? "" : " w:customStyle=\"1\"") + " w:styleId=\"" + idOf(d, i, false) + "\"><w:name w:val=\"" + name + "\"/>";
        if (i) s += "<w:basedOn w:val=\"" + idOf(d, t.based, false) + "\"/>";
        if (i && (i < D::OWN || t.outline)) s += "<w:next w:val=\"Normal\"/>";
        s += "<w:qFormat/><w:pPr>";
        shapeDocx(s, d, t.own.shape, false, "", i ? d.styles[t.based].all.shape.tabs : 0);
        if (t.outline) s += "<w:outlineLvl w:val=\"" + str(t.outline - 1) + "\"/>";
        s += "</w:pPr><w:rPr>";
        lettersDocx(s, d, t.own.on, t.own.off, t.own.ink);
        s += "</w:rPr></w:style>";
    }
    z.add("word/styles.xml", s + "</w:styles>");
    const D::Page& g = d.page;
    body.s += "<w:sectPr>" + ends + "<w:pgSz w:w=\"" + str(g.w) + "\" w:h=\"" + str(g.h) + (g.w > g.h ? "\" w:orient=\"landscape" : "") + "\"/><w:pgMar w:top=\"" + str(g.top) + "\" w:right=\"" + str(g.right) + "\" w:bottom=\"" + str(g.bottom) + "\" w:left=\"" + str(g.left) + "\" w:header=\"708\" w:footer=\"708\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>";
    s = HEAD;
    s += "<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">";
    for (int k = 0; k < 2; k++) {
        s += "<w:abstractNum w:abstractNumId=\"" + str(k) + "\"><w:multiLevelType w:val=\"hybridMultilevel\"/>";
        for (int l = 0; l < 4; l++) {
            const std::string v = str(l);
            s += "<w:lvl w:ilvl=\"" + v + "\"><w:start w:val=\"1\"/><w:numFmt w:val=\"" + (k ? "decimal" : "bullet") + "\"/><w:lvlText w:val=\"" + (k ? "%" + str(l + 1) + "." : l % 2 ? "\u2013" : "\u2022") + "\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"" + str(l * 360 + 720) + "\" w:hanging=\"360\"/></w:pPr></w:lvl>";
        }
        s += "</w:abstractNum>";
    }
    s += "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
    for (int i = 2; i <= lists; i++) {
        s += "<w:num w:numId=\"" + str(i) + "\"><w:abstractNumId w:val=\"1\"/>";
        for (int l = 0; l < 4; l++) s += "<w:lvlOverride w:ilvl=\"" + str(l) + "\"><w:startOverride w:val=\"1\"/></w:lvlOverride>";
        s += "</w:num>";
    }
    z.add("word/numbering.xml", s + "</w:numbering>");
    z.add("word/document.xml", body.s);
    return std::move(z.done());
}

#define NAMESPACES "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\" xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" office:version=\"1.2\""

std::string points(int t) {                          // 20ths of one, exactly
    std::string s = t < 0 ? "-" : "";
    t = std::abs(t);
    s += str(t / 20);
    if (t % 20) { const int c = t % 20 * 5; s += '.'; s += char('0' + c / 10); if (c % 10) s += char('0' + c % 10); }
    return s + "pt";
}
void lettersOdt(std::string& s, const D& d, uint8_t on, uint8_t off, const D::Ink& k) {
    s += "<style:text-properties";
    if (k.font) { std::string f; Xml::put(f, d.fonts[k.font]); s += " style:font-name=\"" + f + "\""; }
    if (k.size) s += " fo:font-size=\"" + points(k.size * 10) + "\"";
    if (k.colour == D::AUTO) s += " style:use-window-font-color=\"true\""; else if (k.colour >= 0) { s += " fo:color=\"#"; hex(s, k.colour); s += "\""; }
    if (k.behind == D::AUTO) s += " fo:background-color=\"transparent\""; else if (k.behind >= 0) { s += " fo:background-color=\"#"; hex(s, k.behind); s += "\""; }
    if ((on | off) & D::BOLD) s += on & D::BOLD ? " fo:font-weight=\"bold\"" : " fo:font-weight=\"normal\"";
    if ((on | off) & D::SLOPE) s += on & D::SLOPE ? " fo:font-style=\"italic\"" : " fo:font-style=\"normal\"";
    if (on & D::UNDER) s += " style:text-underline-style=\"solid\" style:text-underline-width=\"auto\" style:text-underline-color=\"font-color\""; else if (off & D::UNDER) s += " style:text-underline-style=\"none\"";
    if ((on | off) & D::STRUCK) s += on & D::STRUCK ? " style:text-line-through-style=\"solid\"" : " style:text-line-through-style=\"none\"";
    if ((on | off) & (D::RAISED | D::LOWERED)) s += on & D::RAISED ? " style:text-position=\"super 58%\"" : on & D::LOWERED ? " style:text-position=\"sub 58%\"" : " style:text-position=\"0% 100%\"";
    s += "/>";
}
void shapeOdt(std::string& s, const D& d, const D::Shape& p, bool page) {
    s += "<style:paragraph-properties";
    auto length = [&](const char* n, int16_t v) { if (v != D::UNSET) { s += ' '; s += n; s += "=\"" + points(v) + "\""; } };
    length("fo:margin-left", p.left); length("fo:margin-right", p.right); length("fo:margin-top", p.before); length("fo:margin-bottom", p.after); length("fo:text-indent", p.first);
    if (p.line != D::UNSET) { if (p.rule == 2) length("style:line-height-at-least", p.line); else if (p.rule == 1) length("fo:line-height", p.line); else s += " fo:line-height=\"" + str((p.line * 100 + 120) / 240) + "%\""; }
    static const char* const ALIGN[] = {"start", "center", "end", "justify"};
    if (p.align != 255) { s += " fo:text-align=\""; s += ALIGN[p.align & 3]; s += "\""; }
    if (p.shade == D::AUTO) s += " fo:background-color=\"transparent\""; else if (p.shade >= 0) { s += " fo:background-color=\"#"; hex(s, p.shade); s += "\""; }
    if (p.keep & 1) s += " fo:keep-with-next=\"always\"";
    if (p.keep & 2) s += " fo:keep-together=\"always\"";
    if (p.border) {
        static const char* const SIDES[] = {"top", "left", "bottom", "right"};
        static const char* const LINES[] = {"none", "solid", "double", "dotted", "dashed"};
        for (int i = 0; i < 4; i++) {
            const D::Side& e = d.borders[p.border].side[i];
            s += " fo:border-"; s += SIDES[i]; s += "=\"";
            if (!e.line) { s += "none\""; continue; }
            // (In hundredths of a point: an 8th is 12.5 of them.)
            const int c = (e.size * 25 + 1) / 2;
            s += str(c / 100) + "." + char('0' + c / 10 % 10) + char('0' + c % 10) + "pt " + LINES[e.line] + " #"; hex(s, std::max<int32_t>(0, e.colour)); s += "\"";
            s += " fo:padding-"; s += SIDES[i]; s += "=\"" + str(e.space) + "pt\"";
        }
    }
    if (page) s += " fo:break-before=\"page\"";
    if (!p.tabs) { s += "/>"; return; }
    static const char* const WAYS[] = {"left", "center", "right", "char"};
    s += "><style:tab-stops>";
    for (auto& t : d.tabs[p.tabs]) {
        s += "<style:tab-stop style:position=\"" + points(t.at) + "\"";
        if (t.way) { s += " style:type=\""; s += WAYS[t.way & 3]; s += "\""; if (t.way == D::BOTH) s += " style:char=\".\""; }
        if (t.leader) { s += t.leader == '.' ? " style:leader-style=\"dotted\"" : " style:leader-style=\"solid\""; s += " style:leader-text=\""; s += t.leader; s += "\""; }
        s += "/>";
    }
    s += "</style:tab-stops></style:paragraph-properties>";
}

struct OdtOut {
    const D& d;
    std::string pre;                                 // what the names of its looks begin with
    std::vector<const D::Picture*>& media;
    std::string s = {};
    // A look for each way that letters, paragraphs and cells are.
    struct Way { uint8_t differ, has; uint16_t ink; bool operator==(const Way&) const = default; };
    std::vector<Way> ways = {};
    struct Form { uint8_t kind; bool page; D::Shape own; };
    std::vector<Form> forms = {};
    struct Box { bool lines; int32_t shade; bool operator==(const Box&) const = default; };
    std::vector<Box> boxes = {};
    std::vector<uint16_t> widths = {};
    int tables = 0;

    template <class T> static size_t among(std::vector<T>& v, const T& x) { for (size_t i = v.size(); i--;) if (v[i] == x) return i; v.push_back(x); return v.size() - 1; }
    std::string wayOf(uint16_t m, uint8_t has) { return pre + "T" + str(int(among(ways, Way{uint8_t(m & D::MARKS), uint8_t(m & D::MARKS & has), uint16_t(m >> 6)}))); }
    std::string formOf(const D::Para& p) {
        static const D::Shape NOTHING;
        if (!p.page && p.own == NOTHING) return idOf(d, p.kind, true);
        size_t i = forms.size();
        while (i && !(forms[i - 1].kind == p.kind && forms[i - 1].page == p.page && forms[i - 1].own == p.own)) i--;
        if (!i) { forms.push_back({p.kind, p.page, p.own}); i = forms.size(); }
        return pre + "P" + str(int(i - 1));
    }
    std::string looks() const {                      // which are only known at the end
        std::string s;
        for (size_t i = 0; i < ways.size(); i++) {
            s += "<style:style style:name=\"" + pre + "T" + str(int(i)) + "\" style:family=\"text\">";
            lettersOdt(s, d, uint8_t(ways[i].differ & ~ways[i].has), ways[i].has, d.inks[ways[i].ink]);
            s += "</style:style>";
        }
        for (size_t i = 0; i < forms.size(); i++) {
            s += "<style:style style:name=\"" + pre + "P" + str(int(i)) + "\" style:family=\"paragraph\" style:parent-style-name=\"" + idOf(d, forms[i].kind, true) + "\">";
            shapeOdt(s, d, forms[i].own, forms[i].page);
            s += "</style:style>";
        }
        for (size_t i = 0; i < widths.size(); i++) s += "<style:style style:name=\"" + pre + "C" + str(int(i)) + "\" style:family=\"table-column\"><style:table-column-properties style:column-width=\"" + points(widths[i]) + "\"/></style:style>";
        for (size_t i = 0; i < boxes.size(); i++) {
            s += "<style:style style:name=\"" + pre + "B" + str(int(i)) + "\" style:family=\"table-cell\"><style:table-cell-properties fo:padding=\"0.1cm\" fo:border=\"" + (boxes[i].lines ? "0.5pt solid #000000" : "none") + "\"";
            if (boxes[i].shade >= 0) { s += " fo:background-color=\"#"; hex(s, boxes[i].shade); s += "\""; }
            s += "/></style:style>";
        }
        return s;
    }

    void table(const D::Table& t) {
        s += "<table:table table:name=\"" + pre + "Table" + str(++tables) + "\">";
        for (uint16_t w : t.widths) s += "<table:table-column table:style-name=\"" + pre + "C" + str(int(among(widths, w))) + "\"/>";
        for (size_t r = 0; r < t.rows.size(); r++) {
            s += "<table:table-row>";
            int k = 0;
            for (auto& c : t.rows[r]) {
                if (c.joined) { for (int i = 0; i < c.span; i++) s += "<table:covered-table-cell/>"; k += c.span; continue; }
                int down = 1;
                for (const D::Cell* e; (e = cellAt(t, r + size_t(down), k)) && e->joined && e->span == c.span;) down++;
                s += "<table:table-cell table:style-name=\"" + pre + "B" + str(int(among(boxes, Box{t.lines, c.shade}))) + "\" office:value-type=\"string\"";
                if (c.span > 1) s += " table:number-columns-spanned=\"" + str(c.span) + "\"";
                if (down > 1) s += " table:number-rows-spanned=\"" + str(down) + "\"";
                s += ">";
                paras(c.paras);
                s += "</table:table-cell>";
                for (int i = 1; i < c.span; i++) s += "<table:covered-table-cell/>";
                k += c.span;
            }
            s += "</table:table-row>";
        }
        s += "</table:table>";
    }
    void paras(const std::vector<D::Para>& l) {
        // Lists are inside each other here: each level's open for as long as it's needed. The kind of each that's open:
        std::vector<uint8_t> open;
        auto shut = [&](size_t to) { while (open.size() > to) { s += "</text:list-item></text:list>"; open.pop_back(); } };
        int n = 0;
        for (auto& p : l) {
            if (!(++n & 15)) D::breathe();
            const uint8_t has = d.styles[p.kind].all.on;
            if (!p.list || (p.object && p.object->isTable())) shut(0);
            if (p.object && p.object->isTable()) table(p.object->table);
            if (p.list) {
                const size_t want = size_t(p.level) + 1;
                shut(want);
                if (open.size() == want && open.back() != p.list) shut(want - 1);
                if (open.size() == want) s += "</text:list-item><text:list-item>";
                while (open.size() < want) { s += p.list == D::NUMBER ? "<text:list text:style-name=\"L2\"><text:list-item>" : "<text:list text:style-name=\"L1\"><text:list-item>"; open.push_back(p.list); }
            }
            const int head = d.styles[p.kind].outline;
            s += head ? "<text:h text:style-name=\"" : "<text:p text:style-name=\""; s += formOf(p); s += '"';
            if (head) { s += " text:outline-level=\""; s += str(head); s += '"'; }
            s += '>';
            if (p.object && !p.object->isTable()) {
                const D::Picture& q = p.object->picture;
                media.push_back(&q);
                const std::string k = str(int(media.size()));
                s += "<draw:frame draw:name=\"Picture " + k + "\" text:anchor-type=\"as-char\" svg:width=\"" + points(q.w) + "\" svg:height=\"" + points(q.h) + "\"><draw:image xlink:href=\"Pictures/" + k + "." + q.kind + "\" xlink:type=\"simple\" xlink:show=\"embed\" xlink:actuate=\"onLoad\"/></draw:frame>";
                if (!p.text.empty()) s += "<text:line-break/>";
            }
            auto around = [&](uint16_t m, auto inside) {
                const uint8_t link = d.inkOf(m).link;
                if (link) { s += "<text:a xlink:type=\"simple\" xlink:href=\""; Xml::put(s, d.links[link]); s += "\">"; }
                if (m) s += "<text:span text:style-name=\"" + wayOf(m, has) + "\">";
                inside();
                if (m) s += "</text:span>";
                if (link) s += "</text:a>";
            };
            stretches(p, [&](std::string_view all, uint16_t m) {
                around(m, [&] { pieces(all, [&](std::string_view t) {
                    // Only the first of several spaces counts, and none at the start does.
                    const size_t at = size_t(t.data() - p.text.data());
                    for (size_t i = 0; i < t.size();) {
                        if (t[i] == ' ' && (at + i == 0 || p.text[at + i - 1] == ' ' || p.text[at + i - 1] == '\n' || at + i + 1 == p.text.size())) {
                            size_t e = i;
                            while (e < t.size() && t[e] == ' ') e++;
                            s += "<text:s text:c=\"" + str(int(e - i)) + "\"/>";
                            i = e;
                            continue;
                        }
                        size_t e = i + 1;
                        while (e < t.size() && !(t[e] == ' ' && (t[e - 1] == ' ' || at + e + 1 == p.text.size()))) e++;
                        Xml::put(s, t.substr(i, e - i));
                        i = e;
                    }
                }, [&](char32_t c) { s += c == D::PAGE ? "<text:page-number text:select-page=\"current\">1</text:page-number>" : c == D::PAGES ? "<text:page-count>1</text:page-count>" : "<text:date>today</text:date>"; }); });
            }, [&](char c, uint16_t m) { around(m, [&] { s += c == '\t' ? "<text:tab/>" : "<text:line-break/>"; }); });
            s += head ? "</text:h>" : "</text:p>";
        }
        shut(0);
    }
};

std::string writeOdt(const D& d, uint32_t when) {
    Zip z(when);
    z.add("mimetype", "application/vnd.oasis.opendocument.text");
    std::vector<const D::Picture*> media;
    OdtOut body{d, "", media}, top{d, "Top", media}, bottom{d, "Bottom", media};
    body.s.reserve(d.size() * 5 / 4 + d.paras.size() * 60 + 6000);
    body.paras(d.paras); top.paras(d.header); bottom.paras(d.footer);
    std::string files;
    for (size_t i = 0; i < media.size(); i++) {
        const std::string n = "Pictures/" + str(int(i + 1)) + "." + media[i]->kind;
        z.add(n, media[i]->data);
        files += "<manifest:file-entry manifest:full-path=\"" + n + "\" manifest:media-type=\"" + mimeOf(media[i]->kind) + "\"/>";
    }
    z.add("META-INF/manifest.xml", std::string(HEAD) + "<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" manifest:version=\"1.2\"><manifest:file-entry manifest:full-path=\"/\" manifest:version=\"1.2\" manifest:media-type=\"application/vnd.oasis.opendocument.text\"/>"
        "<manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/><manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/>" + files + "</manifest:manifest>");
    std::string faces = "<office:font-face-decls>";
    for (size_t i = 1; i < d.fonts.size(); i++) { std::string f; Xml::put(f, d.fonts[i]); faces += "<style:font-face style:name=\"" + f + "\" svg:font-family=\"'" + f + "'\"/>"; }
    faces += "</office:font-face-decls>";
    std::string s = HEAD;
    s += "<office:document-styles " NAMESPACES ">" + faces + "<office:styles><style:default-style style:family=\"paragraph\"><style:text-properties fo:language=\"en\" fo:country=\"GB\"/></style:default-style>";
    for (size_t i = 0; i < d.styles.size(); i++) {
        const D::Style& t = d.styles[i];
        std::string name;
        if (i == 0) name = "Default Paragraph Style"; else if (i < 4) name = "Heading " + str(int(i)); else if (i == 4) name = "Title"; else Xml::put(name, t.name);
        s += "<style:style style:name=\"" + idOf(d, i, true) + "\" style:display-name=\"" + name + "\" style:family=\"paragraph\"" + (i < D::OWN ? " style:class=\"text\"" : "");
        if (i) s += " style:parent-style-name=\"" + idOf(d, t.based, true) + "\"";
        if (i && (i < D::OWN || t.outline)) s += " style:next-style-name=\"Standard\"";
        if (t.outline) s += " style:default-outline-level=\"" + str(t.outline) + "\"";
        s += ">";
        shapeOdt(s, d, t.own.shape, false);
        lettersOdt(s, d, t.own.on, t.own.off, t.own.ink);
        s += "</style:style>";
    }
    const D::Page& g = d.page;
    // What's at the top is inside the edge here: Word's is 35.4 points from the paper's own.
    const int up = top.s.empty() ? g.top : std::min(g.top, 708), down = bottom.s.empty() ? g.bottom : std::min(g.bottom, 708);
    z.add("styles.xml", s + "</office:styles><office:automatic-styles><style:page-layout style:name=\"Page\"><style:page-layout-properties fo:page-width=\"" + points(g.w) + "\" fo:page-height=\"" + points(g.h) + "\" style:print-orientation=\"" + (g.w > g.h ? "landscape" : "portrait") + "\" fo:margin-top=\"" + points(up) + "\" fo:margin-bottom=\"" + points(down) + "\" fo:margin-left=\"" + points(g.left) + "\" fo:margin-right=\"" + points(g.right) + "\"/>" + (top.s.empty() ? "" : "<style:header-style><style:header-footer-properties fo:min-height=\"" + points(g.top - up) + "\" fo:margin-bottom=\"0pt\"/></style:header-style>") + (bottom.s.empty() ? "" : "<style:footer-style><style:header-footer-properties fo:min-height=\"" + points(g.bottom - down) + "\" fo:margin-top=\"0pt\"/></style:footer-style>") + "</style:page-layout>" + top.looks() + bottom.looks() + "</office:automatic-styles><office:master-styles><style:master-page style:name=\"Standard\" style:page-layout-name=\"Page\">" + (top.s.empty() ? "" : "<style:header>" + top.s + "</style:header>") + (bottom.s.empty() ? "" : "<style:footer>" + bottom.s + "</style:footer>") + "</style:master-page></office:master-styles></office:document-styles>");

    s = HEAD;
    s += "<office:document-content " NAMESPACES ">" + faces + "<office:automatic-styles>";
    s += body.looks();
    for (int k = 0; k < 2; k++) {
        s += k ? "<text:list-style style:name=\"L2\">" : "<text:list-style style:name=\"L1\">";
        for (int l = 1; l < 5; l++) {
            const std::string n = std::to_string(l);
            s += k ? "<text:list-level-style-number text:level=\"" + n + "\" style:num-suffix=\".\" style:num-format=\"1\">" : "<text:list-level-style-bullet text:level=\"" + n + "\" text:bullet-char=\"" + (l % 2 ? "\u2022" : "\u2013") + "\">";
            s += "<style:list-level-properties text:list-level-position-and-space-mode=\"label-alignment\"><style:list-level-label-alignment text:label-followed-by=\"listtab\" fo:text-indent=\"-0.635cm\" fo:margin-left=\"" + std::to_string(l * 635 + 635) + "mm\"/></style:list-level-properties>";
            s.replace(s.rfind("mm\"/>"), 2, "cm");
            const size_t c = s.rfind("cm\"/>");
            s.insert(c - 3, ".");                    // thousandths of a centimetre
            s += k ? "</text:list-level-style-number>" : "</text:list-level-style-bullet>";
        }
        s += "</text:list-style>";
    }
    s += "</office:automatic-styles><office:body><office:text>";
    z.add("content.xml", s + body.s + "</office:text></office:body></office:document-content>");
    return std::move(z.done());
}
}

void (*Document::breathe)() = nothing;

Document::Type Document::typeOf(const std::string& n) {
    std::string e = n.substr(std::min(n.size(), n.rfind('.')));
    for (char& c : e) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return e == ".docx" ? DOCX : e == ".odt" ? ODT : e == ".txt" ? TXT : OTHER;
}

Document::Ink Document::over(Ink a, const Ink& b) {
    if (b.font) a.font = b.font;
    if (b.size) a.size = b.size;
    if (b.colour != SAME) a.colour = b.colour;
    if (b.behind != SAME) a.behind = b.behind;
    if (b.link) a.link = b.link;
    return a;
}
Document::Shape Document::over(Shape a, const Shape& b) {
    if (b.left != UNSET) a.left = b.left;
    if (b.right != UNSET) a.right = b.right;
    if (b.first != UNSET) a.first = b.first;
    if (b.before != UNSET) a.before = b.before;
    if (b.after != UNSET) a.after = b.after;
    if (b.line != UNSET) { a.line = b.line; a.rule = b.rule; }
    if (b.align != 255) a.align = b.align;
    if (b.tabs) a.tabs = b.tabs;
    if (b.border) a.border = b.border;
    if (b.shade != SAME) a.shade = b.shade;
    a.keep |= b.keep;
    return a;
}
void Document::plain() {
    paras.clear(); lost.clear();
    inks.assign(1, {}); fonts.assign(1, ""); tabs.assign(1, {}); borders.assign(1, {}); links.assign(1, "");
    page = {}; header.clear(); footer.clear();
    styles.assign(OWN, {});
    static const char* const NAMES[] = {"Ordinary", "Heading 1", "Heading 2", "Heading 3", "Title"};
    static const uint8_t SIZES[] = {22, 32, 26, 24, 40};
    for (int i = 0; i < OWN; i++) {
        Style& s = styles[size_t(i)];
        s.name = NAMES[i];
        s.own.ink.size = SIZES[i];
        if (!i) continue;
        s.outline = uint8_t(i < TITLE ? i : 0);
        s.own.on = uint8_t(i == HEAD3 ? BOLD | SLOPE : BOLD);
        s.own.shape.before = i == TITLE ? 0 : 240; s.own.shape.after = 80; s.own.shape.keep = 1;
    }
    Looks& l = styles[0].own;
    l.ink = {addFont("Calibri"), 22, AUTO, AUTO};
    l.shape.left = l.shape.right = l.shape.first = l.shape.before = 0; l.shape.after = 120; l.shape.line = 264; l.shape.align = LEFT; l.shape.shade = AUTO;
    settle();
}
void Document::settle() {
    // A style can only be based on one that isn't based on it.
    for (size_t i = 1; i < styles.size(); i++) { size_t at = i, n = 0; while (at && n++ <= styles.size()) at = styles[at].based < styles.size() ? styles[at].based : 0; if (at) styles[i].based = 0; }
    for (size_t i = 0; i < styles.size(); i++) {
        Style& s = styles[i];
        s.own.off = uint8_t(s.own.off & ~s.own.on);
        s.all = {};
        for (size_t at = i, n = 0; n++ <= styles.size(); at = styles[at].based) {
            const Looks& o = styles[at].own;
            // (From itself down, so what's there already stays.)
            const uint8_t known = uint8_t(s.all.on | s.all.off);
            const uint8_t high = known & (RAISED | LOWERED) ? uint8_t(known | RAISED | LOWERED) : known;
            s.all.on = uint8_t(s.all.on | (o.on & ~high)); s.all.off = uint8_t(s.all.off | (o.off & ~high));
            s.all.ink = over(o.ink, s.all.ink); s.all.shape = over(o.shape, s.all.shape);
            if (!at) break;
        }
    }
}
uint8_t Document::addFont(const std::string& name) {
    for (size_t i = 1; i < fonts.size(); i++) if (fonts[i] == name) return uint8_t(i);
    if (name.empty() || fonts.size() > 250) return 0;
    fonts.push_back(name);
    return uint8_t(fonts.size() - 1);
}
template <class T> static uint8_t among(std::vector<T>& v, const T& x) {
    for (size_t i = 1; i < v.size(); i++) if (v[i] == x) return uint8_t(i);
    if (v.size() > 250) return 0;
    v.push_back(x);
    return uint8_t(v.size() - 1);
}
uint8_t Document::addTabs(const std::vector<Tab>& t) { return among(tabs, t); }
uint8_t Document::addBorder(const Border& b) { return among(borders, b); }
uint8_t Document::addLink(const std::string& to) { return to.empty() ? uint8_t(0) : among(links, to); }
uint16_t Document::addInk(const Ink& k) {
    for (size_t i = inks.size(); i--;) if (inks[i] == k) return uint16_t(i << 6);
    if (inks.size() > 1022) return 0;
    inks.push_back(k);
    return uint16_t((inks.size() - 1) << 6);
}
void Document::adopt(const Document& from, Para& p) {
    const Style& s = from.styles[p.kind];
    size_t k = p.kind;
    if (k >= OWN) {
        k = 0;
        for (size_t i = OWN; i < styles.size(); i++) if (styles[i].name == s.name) k = i;
        if (!k && styles.size() < STYLES) {          // it comes too
            Style t = s;
            t.based = 0; t.own = s.all;
            t.own.ink.font = addFont(from.fonts[s.all.ink.font]);
            if (s.all.shape.tabs) t.own.shape.tabs = addTabs(from.tabs[s.all.shape.tabs]);
            if (s.all.shape.border) t.own.shape.border = addBorder(from.borders[s.all.shape.border]);
            styles.push_back(t);
            settle();
            k = styles.size() - 1;
        }
    }
    uint16_t was = 0, is = 0;
    for (char16_t& m : p.marks) {
        const uint16_t w = uint16_t(m >> 6);
        if (!w) continue;
        if (w != was) { Ink n = from.inks[w]; n.font = addFont(from.fonts[n.font]); n.link = addLink(from.links[n.link]); was = w; is = addInk(n); }
        m = char16_t(is | (m & MARKS));
    }
    p.kind = uint8_t(k);
    if (p.own.tabs) p.own.tabs = addTabs(from.tabs[p.own.tabs]);
    if (p.own.border) p.own.border = addBorder(from.borders[p.own.border]);
    if (p.object && p.object->isTable()) {
        auto o = std::make_shared<Object>(*p.object);
        for (auto& row : o->table.rows) for (auto& c : row) for (auto& q : c.paras) adopt(from, q);
        p.object = std::move(o);
    }
}

size_t Document::size() const { return sizeOf(paras); }
size_t Document::sizeOf(const std::vector<Para>& l) { size_t n = 0; for (auto& p : l) { n += p.text.size() + 1; if (p.object) for (auto& row : p.object->table.rows) for (auto& c : row) n += sizeOf(c.paras); } return n; }

std::string Document::tidy(const std::string& s) {
    auto length = [&](size_t i) -> size_t {          // of the character there, or 0 if it's wrong
        const uint8_t a = uint8_t(s[i]);
        const size_t n = a < 0x80 ? 1 : a < 0xC2 ? 0 : a < 0xE0 ? 2 : a < 0xF0 ? 3 : a < 0xF5 ? 4 : 0;
        if (i + n > s.size()) return 0;
        for (size_t k = 1; k < n; k++) if ((uint8_t(s[i + k]) & 0xC0) != 0x80) return 0;
        return n;
    };
    size_t i = 0;
    while (i < s.size()) { const size_t n = length(i); if (!n) break; i += n; }
    if (i == s.size()) return s;
    // It isn't UTF-8, so it's from an older Windows most likely.
    static const uint16_t W[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
    std::string o;
    for (char ch : s) {
        const uint8_t a = uint8_t(ch);
        const uint32_t c = a >= 0x80 && a < 0xA0 ? W[a - 0x80] : a;
        if (c < 0x80) o += ch; else if (c < 0x800) { o += char(0xC0 | c >> 6); o += char(0x80 | (c & 63)); } else { o += char(0xE0 | c >> 12); o += char(0x80 | (c >> 6 & 63)); o += char(0x80 | (c & 63)); }
    }
    return o;
}

// Rubbish in a file mustn't be anywhere that isn't expecting it.
static void mend(std::vector<Document::Para>& l) {
    for (auto& p : l) {
        const std::string t = Document::tidy(p.text);
        if (t.size() != p.text.size()) { p.text = t; p.marks.assign(t.size(), 0); }
        if (p.object && p.object->isTable()) for (auto& row : p.object->table.rows) for (auto& c : row) mend(const_cast<std::vector<Document::Para>&>(c.paras));          // (nobody else has it yet)
    }
}

const char* Document::read(const std::string& file, Type type) {
    plain();
    const char* why = nullptr;
    if (type == TXT) {
        const std::string s = tidy(file.compare(0, 3, "\xEF\xBB\xBF") ? file : file.substr(3));
        if (s.size() > MOST) why = "It's too long to open here";
        else for (size_t i = 0; i <= s.size();) {
            size_t e = s.find('\n', i);
            if (e == s.npos) { if (i == s.size() && i) break; e = s.size(); }
            Para p;
            for (size_t k = i; k < e; k++) if (uint8_t(s[k]) >= 32 || s[k] == '\t') p.text += s[k];
            p.marks.assign(p.text.size(), 0);
            paras.push_back(std::move(p));
            i = e + 1;
        }
    } else {
        Unzip z;
        if (file.compare(0, 4, "\xD0\xCF\x11\xE0") == 0) why = "It has a password, or it's from an older Word";
        else if (!z.open(file)) why = "It's damaged, or not what it says it is";
        else {
            why = type == DOCX ? readDocx(z, *this) : readOdt(z, *this);
            for (auto* l : {&paras, &header, &footer}) mend(*l);
        }
    }
    if (paras.empty()) paras.emplace_back();
    return why;
}

static void writeText(std::string& s, const std::vector<Document::Para>& l) {
    for (auto& p : l) {
        if (p.object) for (auto& row : p.object->table.rows) { bool first = true; for (auto& c : row) { if (!first) s += '\t'; first = false; std::string in; writeText(in, c.paras); while (!in.empty() && uint8_t(in.back()) <= ' ') in.pop_back(); for (char& k : in) if (uint8_t(k) < ' ') k = ' '; s += in; } s += "\r\n"; }
        for (char c : p.text) if (c == '\n') s += "\r\n"; else s += c;
        s += "\r\n";
    }
}

std::string Document::write(Type type, uint32_t when) const {
    if (type == DOCX) return writeDocx(*this, when);
    if (type == ODT) return writeOdt(*this, when);
    std::string s;
    s.reserve(size() + paras.size());
    writeText(s, paras);
    return s;
}
