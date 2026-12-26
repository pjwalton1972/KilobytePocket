// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Words' files: what's written has to be read back the same, and rubbish must do no harm.
// document: tries that. document IN OUT: turns one into another. document make OUT: a sample. document show IN: what's in one.
#include "../pocket5mx/document.h"
#include "../pocket5mx/zip.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

static uint32_t seed = 5;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::string load(const char* n) { std::ifstream f(n, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static void save(const char* n, const std::string& s) { std::ofstream(n, std::ios::binary) << s; }

static std::string str(int64_t n) { return std::to_string(n) + ","; }
static std::string shape(const Document& d, const Document::Shape& s) {
    std::string o = str(s.left) + str(s.right) + str(s.first) + str(s.before) + str(s.after) + str(s.line) + str(s.line == Document::UNSET ? 0 : s.rule) + str(s.align) + str(s.keep) + str(s.shade) + "tabs ";
    for (auto& t : d.tabs[s.tabs]) o += str(t.at) + str(t.way) + str(t.leader);
    if (s.border) for (auto& e : d.borders[s.border].side) o += "side " + str(e.line) + (e.line ? str(e.size) + str(e.space) + str(e.colour) : "");
    return o;
}
static std::string ink(const Document& d, const Document::Ink& i) { return d.fonts[i.font] + "," + str(i.size) + str(i.colour) + str(i.behind) + d.links[i.link]; }
static std::string all(const Document& d, const std::vector<Document::Para>& l);
// Everything that there is to a document, whatever order its lists are in.
static std::string all(const Document& d) {
    std::string o = str(d.page.w) + str(d.page.h) + str(d.page.top) + str(d.page.left) + "\n";
    for (auto& s : d.styles) o += "style " + s.name + " " + d.styles[s.based].name + " " + str(s.outline) + str(s.all.on) + ink(d, s.all.ink) + shape(d, s.all.shape) + "\n";
    o += all(d, d.paras) + "HEAD\n" + all(d, d.header) + "FOOT\n" + all(d, d.footer);
    return o;
}
static std::string all(const Document& d, const std::vector<Document::Para>& l) {
    std::string o;
    for (auto& p : l) {
        if (p.object && p.object->isTable()) {
            o += "table " + str(p.object->table.lines);
            for (int w : p.object->table.widths) o += str(w);
            o += "\n";
            for (auto& row : p.object->table.rows) { o += "row\n"; for (auto& c : row) o += "cell " + str(c.span) + str(c.joined) + str(c.shade) + "\n" + (c.joined ? "" : all(d, c.paras)); }
        } else if (p.object) o += "picture " + p.object->picture.kind + " " + str(p.object->picture.w) + str(p.object->picture.h) + p.object->picture.data + "\n";
        o += d.styles[p.kind].name + " " + str(p.list) + str(p.level) + str(p.page) + shape(d, [&] { auto w = p.own; w.tabs = d.shapeOf(p).tabs; return w; }()) + " ";
        int was = -1;
        for (size_t i = 0; i < p.text.size(); i++) { if (p.marks[i] != was) { was = p.marks[i]; o += "{" + str(d.marksIn(p.kind, uint16_t(was))) + ink(d, d.inkIn(p.kind, uint16_t(was))) + "}"; } o += p.text[i]; }
        o += "\n";
    }
    return o;
}
static Document::Ink someInk(Document& d) {
    static const char* const FONTS[] = {"Arial", "Times New Roman", "Courier New", "Odd & Co's", "Calibri"};
    static const int32_t COLOURS[] = {0, 0xFF0000, 0x123456, 0xFFFF00, 0xC0C0C0, Document::AUTO};
    Document::Ink k;
    if (rnd() % 2) k.font = d.addFont(FONTS[rnd() % 5]);
    if (rnd() % 2) k.size = uint16_t(rnd() % 60 + 10);
    if (rnd() % 3 == 0) k.colour = COLOURS[rnd() % 6];
    if (rnd() % 3 == 0) k.behind = COLOURS[rnd() % 6];
    if (rnd() % 6 == 0) k.link = d.addLink(rnd() % 2 ? "https://example.com/?a=1&b=2" : "#place");
    return k;
}
static Document::Shape someShape(Document& d) {
    Document::Shape s;
    if (rnd() % 3 == 0) s.left = int16_t(rnd() % 3000);
    if (rnd() % 4 == 0) s.right = int16_t(rnd() % 3000);
    if (rnd() % 4 == 0) s.first = int16_t(int(rnd() % 2000) - 1000);
    if (rnd() % 4 == 0) s.before = int16_t(rnd() % 500);
    if (rnd() % 4 == 0) s.after = int16_t(rnd() % 500);
    if (rnd() % 4 == 0) { s.rule = uint8_t(rnd() % 3); s.line = int16_t(s.rule ? rnd() % 800 + 20 : 240 + rnd() % 10 * 12); }
    if (rnd() % 4 == 0) s.align = uint8_t(rnd() % 4);
    if (rnd() % 5 == 0) s.shade = rnd() % 2 ? 0xDDDDDD : 0xFFEE00;
    if (rnd() % 6 == 0) s.keep = uint8_t(rnd() % 4);
    if (rnd() % 6 == 0) { std::vector<Document::Tab> t; for (int i = 1, n = int(rnd() % 4); i <= n; i++) t.push_back({int16_t(i * 1000 + int(rnd() % 900)), uint8_t(rnd() % 4), " .-_"[rnd() % 4]}); for (auto& x : t) if (x.leader == ' ') x.leader = 0; s.tabs = d.addTabs(t); }
    if (rnd() % 6 == 0) { Document::Border b; for (auto& e : b.side) if (rnd() % 2) e = {uint8_t(rnd() % 4 + 1), uint8_t(rnd() % 24 + 2), uint8_t(rnd() % 12), rnd() % 2 ? 0x336699 : int32_t(Document::AUTO)}; s.border = d.addBorder(b); }
    return s;
}
static uint16_t someMark(Document& d) { uint16_t m = uint16_t(rnd() % 16); if (rnd() % 8 == 0) m |= rnd() % 2 ? Document::RAISED : Document::LOWERED; if (rnd() % 3 == 0) m |= d.addInk(someInk(d)); return m; }

static std::vector<Document::Para> some(Document& d, int paras, int depth);
static Document some(int paras) {
    Document d;
    d.page.left = int(rnd() % 3000);
    if (rnd() % 2) std::swap(d.page.w, d.page.h);
    for (int n = int(rnd() % 4); n--;) {
        Document::Style s;
        s.name = "My <style> " + std::to_string(n);
        s.based = uint8_t(rnd() % d.styles.size()); s.outline = uint8_t(rnd() % 4 ? 0 : rnd() % 9 + 1);
        s.own.on = uint8_t(rnd() % 16); s.own.off = uint8_t(rnd() % 16 & ~s.own.on); s.own.ink = someInk(d); s.own.ink.link = 0; s.own.shape = someShape(d);
        d.styles.push_back(s);
        if (rnd() % 2) { auto& t = d.styles[rnd() % 5]; const auto k = someInk(d); if (k.size) t.own.ink.size = k.size; t.own.shape.before = 60; t.own.on ^= 1; }
        d.settle();
    }
    d.paras = some(d, paras, 0);
    if (rnd() % 3 == 0) d.header = some(d, 1 + int(rnd() % 2), 2);
    if (rnd() % 3 == 0) d.footer = some(d, 1, 2);
    for (auto* l : {&d.header, &d.footer}) { for (auto& p : *l) p.page = false; if (!l->empty() && l->front().text.empty()) { l->front().text = "x"; l->front().marks.assign(1, 0); } }
    return d;
}
static std::vector<Document::Para> some(Document& d, int paras, int depth) {
    static const char* const BITS[] = {"word", " ", "  ", "longer words ", "\t", "\n", "caf\u00e9", "\u20ac5 & <up> \"q\" 'a'", "x", "\u4f60", " \U0001F600", "\uE000", "\uE001"};
    std::vector<Document::Para> l;
    for (int i = 0; i < paras; i++) {
        Document::Para p;
        for (uint32_t k = rnd() % 5 ? rnd() % 12 : 0; k--;) { const std::string s = BITS[rnd() % 13]; p.text += s; p.marks.append(s.size(), char16_t(rnd() % 3 ? 0 : someMark(d))); }
        if (!(rnd() % 5)) p.kind = uint8_t(rnd() % d.styles.size());
        if (!(rnd() % 3)) p.own = someShape(d);
        if (p.kind != 4 && !d.styles[p.kind].outline && rnd() % 3 == 0) { p.list = uint8_t(rnd() % 3); if (p.list) p.level = uint8_t(rnd() % 4); }
        p.page = !depth && !(rnd() % 20);
        if (depth < 2 && rnd() % 12 == 0) {
            auto o = std::make_shared<Document::Object>();
            const int columns = int(1 + rnd() % 4), rows = int(1 + rnd() % 4);
            for (int c = 0; c < columns; c++) o->table.widths.push_back(uint16_t(500 + rnd() % 3000));
            o->table.lines = rnd() % 2;
            for (int w = 0; w < rows; w++) {
                std::vector<Document::Cell> row;
                for (int c = 0; c < columns;) {
                    Document::Cell e;
                    int k = 0;
                    if (w && rnd() % 5 == 0) for (auto& a : o->table.rows.back()) { if (k == c) { e.joined = true; e.span = a.span; } k += a.span; }
                    if (!e.joined && c + 1 < columns && rnd() % 5 == 0) e.span = 2;
                    if (rnd() % 4 == 0 && !e.joined) e.shade = 0xDDEEFF;
                    if (e.joined) e.paras.emplace_back(); else e.paras = some(d, int(1 + rnd() % 2), depth + 1);
                    c += e.span;
                    row.push_back(e);
                }
                o->table.rows.push_back(row);
            }
            p.object = o;
        } else if (rnd() % 12 == 0) { auto o = std::make_shared<Document::Object>(); o->picture = {"not really a picture", rnd() % 2 ? "png" : "jpeg", int(200 + rnd() % 5000), int(200 + rnd() % 5000)}; p.object = o; }
        l.push_back(p);
    }
    return l;
}

int main(int argc, char** argv) {
    if (argc == 3 && !strcmp(argv[1], "make")) { save(argv[2], some(120).write(Document::typeOf(argv[2]), 0x5D995000)); return 0; }
    if (argc == 3) {
        Document d;
        const std::string f = load(!strcmp(argv[1], "show") ? argv[2] : argv[1]);
        if (const char* why = d.read(f, Document::typeOf(!strcmp(argv[1], "show") ? argv[2] : argv[1]))) { puts(why); return 1; }
        if (strcmp(argv[1], "show")) { save(argv[2], d.write(Document::typeOf(argv[2]), 0x5D995000)); return 0; }
        printf("lost: %s\n", d.lost.c_str());
        for (auto& p : d.paras) {
            printf("%s %c%c%d%s ", d.styles[p.kind].name.c_str(), "LCRJ"[d.shapeOf(p).align], " *#"[p.list], p.level, p.page ? "|" : "");
            uint16_t m = 0;
            for (size_t i = 0; i < p.text.size(); i++) { if (uint16_t(p.marks[i]) != m) { m = uint16_t(p.marks[i]); printf("{%d %s}", d.marksIn(p.kind, m), ink(d, d.inkIn(p.kind, m)).c_str()); } if (p.text[i] == '\n') printf("\\n"); else if (p.text[i] == '\t') printf("\\t"); else putchar(p.text[i]); }
            puts("");
        }
        return 0;
    }
    for (int i = 0; i < 300; i++) {
        const Document d = some(int(1 + rnd() % 40));
        for (auto t : {Document::DOCX, Document::ODT}) {
            Document e;
            const std::string f = d.write(t, 0x5D995000);
            const char* why = e.read(f, t);
            const std::string was = all(d), is = all(e);
            if (why || was != is || !e.lost.empty()) {
                printf("%s comes back wrong: %s, %zu paragraphs of %zu, lost %s\n", t == Document::DOCX ? "docx" : "odt", why ? why : "", e.paras.size(), d.paras.size(), e.lost.c_str());
                for (size_t a = 0, b = 0; a < was.size() && b < is.size();) { const size_t x = was.find('\n', a), y = is.find('\n', b); if (was.compare(a, x - a, is, b, y - b)) { printf("%s\n%s\n", was.substr(a, x - a).c_str(), is.substr(b, y - b).c_str()); break; } a = x + 1; b = y + 1; }
                save("/tmp/bad.zip", f);
                return 1;
            }
            // Damaged ones: spoiled in the zip, and then in the XML with the zip put right.
            for (int k = 0; k < 6; k++) { std::string g = f; for (int n = int(1 + rnd() % 8); n--;) g[rnd() % g.size()] = char(rnd()); if (!(rnd() % 4)) g.resize(rnd() % g.size()); Document().read(g, t); }
            Unzip z; z.open(f);
            for (int k = 0; k < 6; k++) {
                Zip o(0);
                for (const char* n : {"word/document.xml", "word/styles.xml", "word/numbering.xml", "content.xml", "styles.xml"}) {
                    std::string s;
                    if (!z.get(n, s, 5000000)) continue;
                    for (int m = int(rnd() % 6); m--;) { const size_t a = rnd() % s.size(); if (rnd() % 2) s.erase(a, rnd() % 40); else s[a] = "<>/\"& x"[rnd() % 7]; if (s.empty()) s = " "; }
                    o.add(n, s);
                }
                Document().read(o.done(), t);
            }
        }
    }
    Document d;
    d.read("one\r\n\r\ntwo\twith tab\r\n", Document::TXT);
    if (d.paras.size() != 3 || d.paras[2].text != "two\twith tab" || d.write(Document::TXT, 0) != "one\r\n\r\ntwo\twith tab\r\n") { puts("plain text"); return 1; }
    if (Document::tidy("caf\xE9 \x93q\x94") != "caf\u00e9 \u201cq\u201d") { puts("older text"); return 1; }
    puts("documents come back as they went");
}
