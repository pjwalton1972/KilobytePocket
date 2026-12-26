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

static Document some(int paras) {
    static const char* const BITS[] = {"word", " ", "  ", "longer words ", "\t", "\n", "caf\u00e9", "\u20ac5 & <up> \"q\" 'a'", "x", "\u4f60", " \U0001F600"};
    Document d;
    for (int i = 0; i < paras; i++) {
        Document::Para p;
        for (uint32_t k = rnd() % 5 ? rnd() % 12 : 0; k--;) { const std::string s = BITS[rnd() % 11]; p.text += s; p.marks.append(s.size(), char(rnd() % 3 ? 0 : rnd() % 16)); }
        if (!(rnd() % 5)) p.kind = uint8_t(rnd() % 5);
        if (!(rnd() % 4)) p.align = uint8_t(rnd() % 4);
        if (!p.kind && rnd() % 3 == 0) { p.list = uint8_t(rnd() % 3); if (p.list) p.level = uint8_t(rnd() % 4); }
        p.page = !(rnd() % 20);
        d.paras.push_back(p);
    }
    return d;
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
            printf("%c%c%c%d%s ", "b123T"[p.kind], "LCRJ"[p.align], " *#"[p.list], p.level, p.page ? "|" : "");
            uint8_t m = 0;
            for (size_t i = 0; i < p.text.size(); i++) { if (uint8_t(p.marks[i]) != m) { m = uint8_t(p.marks[i]); printf("{%d}", m); } if (p.text[i] == '\n') printf("\\n"); else if (p.text[i] == '\t') printf("\\t"); else putchar(p.text[i]); }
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
            if (why || e.paras != d.paras || !e.lost.empty()) {
                printf("%s comes back wrong: %s, %zu paragraphs of %zu, lost %s\n", t == Document::DOCX ? "docx" : "odt", why ? why : "", e.paras.size(), d.paras.size(), e.lost.c_str());
                for (size_t k = 0; k < std::min(d.paras.size(), e.paras.size()); k++) if (!(d.paras[k] == e.paras[k])) { printf("%zu\n[%s]\n[%s] page %d/%d marks %d %d/%d %d/%d %d/%d %d/%d\n", k, d.paras[k].text.c_str(), e.paras[k].text.c_str(), d.paras[k].page, e.paras[k].page, d.paras[k].marks == e.paras[k].marks, d.paras[k].kind, e.paras[k].kind, d.paras[k].align, e.paras[k].align, d.paras[k].list, e.paras[k].list, d.paras[k].level, e.paras[k].level); break; }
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
