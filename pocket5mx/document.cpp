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

// Puts a document together from what a reader finds.
struct Build {
    D& d;
    D::Para now;
    size_t total = 0;
    bool full = false;
    void put(std::string_view s, uint8_t marks) {
        if (total + s.size() > D::MOST) { full = true; return; }
        total += s.size();
        now.text += s; now.marks.append(s.size(), char(marks));
    }
    void end() { d.paras.push_back(std::move(now)); now = {}; if (++total > D::MOST) full = true; }
    void trim() { while (!now.text.empty() && now.text.back() == ' ') { now.text.pop_back(); now.marks.pop_back(); } }
    void lose(const char* what) { if (d.lost.find(what) == std::string::npos) { if (!d.lost.empty()) d.lost += ", "; d.lost += what; } }
};

bool off(const std::string& v) { return v == "0" || v == "false" || v == "none" || v == "off"; }
int number(const std::string& s) { return atoi(s.c_str()); }
void (*nothing)() = [] {};
uint8_t deep(int n) { return uint8_t(std::clamp(n, 0, 3)); }

// ------------------------------------------------------------ Word's

struct Style { std::string id, based; int kind = -1, list = -1, align = -1, number = -1; };

int alignOf(const std::string& v) { return v == "center" ? D::CENTRE : v == "right" || v == "end" ? D::RIGHT : v == "both" || v == "justify" || v == "distribute" ? D::BOTH : D::LEFT; }

const char* readDocx(const Unzip& z, D& d) {
    std::string s;
    std::vector<Style> styles;
    if (z.get("word/styles.xml", s, XML_MOST)) {
        Xml x(s);
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN || !x.is("w:style")) continue;
            Style st{x.at("w:styleId"), ""};
            for (int n = 1; n && x.next() != Xml::END;) {
                if (x.kind == Xml::CLOSE) { n--; continue; }
                if (x.kind != Xml::OPEN) continue;
                n++;
                if (x.is("w:name")) {
                    std::string v = x.at("w:val");
                    for (char& c : v) if (c >= 'A' && c <= 'Z') c = char(c + 32);
                    if (v == "title") st.kind = D::TITLE;
                    else if (v.compare(0, 8, "heading ") == 0) st.kind = std::clamp(number(v.substr(8)), 1, 3);
                    else if (v == "normal") st.kind = D::BODY;
                    else if (v.compare(0, 11, "list bullet") == 0) st.list = D::BULLET;
                    else if (v.compare(0, 11, "list number") == 0) st.list = D::NUMBER;
                } else if (x.is("w:basedOn")) st.based = x.at("w:val");
                else if (x.is("w:jc")) st.align = alignOf(x.at("w:val"));
                else if (x.is("w:numId")) st.number = number(x.at("w:val"));
            }
            styles.push_back(std::move(st));
        }
    }
    auto style = [&](const std::string& id) {
        Style r;
        std::string at = id;
        for (int n = 0; n < 8 && !at.empty(); n++) {
            auto i = std::find_if(styles.begin(), styles.end(), [&](const Style& t) { return t.id == at; });
            if (i == styles.end()) break;
            if (r.kind < 0) r.kind = i->kind;
            if (r.list < 0) r.list = i->list;
            if (r.align < 0) r.align = i->align;
            if (r.number < 0) r.number = i->number;
            at = i->based;
        }
        return r;
    };
    // Which numbers mean bullets.
    struct Kindof { int id; uint8_t levels; };       // a bit for each level that has bullets
    std::vector<Kindof> abstract, lists;
    if (z.get("word/numbering.xml", s, XML_MOST)) {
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
    if (!z.get("word/document.xml", s, XML_MOST)) return z.has("word/document.xml") ? "It's too big, or damaged" : "It isn't a Word document";
    Build b{d, {}};
    Xml x(s);
    uint8_t marks = 0;
    int tables = 0, cells = 0, num = -1, level = 0;
    bool properties = false, inPara = false;
    bool turn = false;                               // the page has, and it's what comes next that's on the new one
    Style st;
    auto finish = [&] {                              // what its style and its list come to
        if (st.kind >= 0) b.now.kind = uint8_t(st.kind);
        if (num < 0) num = st.number;
        if (num > 0) {
            b.now.list = D::NUMBER; b.now.level = deep(level);
            for (auto& l : lists) if (l.id == num) b.now.list = l.levels >> std::clamp(level, 0, 7) & 1 ? D::BULLET : D::NUMBER;
        } else if (num < 0 && st.list >= 0) b.now.list = uint8_t(st.list);
        if (b.now.kind) b.now.list = D::NONE;
    };
    auto put = [&](std::string_view t) {
        if (turn && !tables && !t.empty()) {
            turn = false;
            if (!b.now.text.empty()) { const auto was = b.now; finish(); b.end(); b.now.kind = was.kind; b.now.align = was.align; }
            b.now.page = true;
        }
        b.put(t, marks);
    };
    while (x.next() != Xml::END && !b.full) {
        if (x.kind == Xml::CLOSE) {
            if (x.is("w:p")) {
                if (tables) b.put(" ", 0); else { finish(); b.end(); }
                inPara = false;
            } else if (x.is("w:tr")) { b.trim(); b.now.kind = D::BODY; b.end(); }
            else if (x.is("w:tbl")) tables--;
            else if (x.is("w:pPr") || x.is("w:rPr")) properties = false;
            continue;
        }
        if (x.kind != Xml::OPEN) continue;
        const std::string_view n = x.name;
        if (n == "w:t") {
            while (x.next() == Xml::TEXT) { std::string t; Xml::plain(x.raw, t); for (char& c : t) if (uint8_t(c) < 32) c = ' '; put(t); }
        } else if (n == "w:p") { inPara = true; if (turn && !tables && b.now.text.empty()) { turn = false; b.now.page = true; } st = Style(); num = -1; level = 0; marks = 0; if (!tables) st = style("Normal"); }
        else if (n == "w:r") marks = 0;
        else if (n == "w:pPr" || n == "w:rPr") properties = !x.is("w:rPr") || inPara;
        else if (n == "w:pStyle") { const int a = b.now.align; st = style(x.at("w:val")); if (st.align >= 0) b.now.align = uint8_t(st.align); else b.now.align = uint8_t(a); }
        else if (n == "w:jc" && inPara) b.now.align = uint8_t(alignOf(x.at("w:val")));
        else if (n == "w:numId" && inPara) num = number(x.at("w:val"));
        else if (n == "w:ilvl" && inPara) level = number(x.at("w:val"));
        else if (n == "w:b") marks = off(x.at("w:val")) ? marks & ~D::BOLD : marks | D::BOLD;
        else if (n == "w:i") marks = off(x.at("w:val")) ? marks & ~D::SLOPE : marks | D::SLOPE;
        else if (n == "w:u") marks = off(x.at("w:val")) ? marks & ~D::UNDER : marks | D::UNDER;
        else if (n == "w:strike") marks = off(x.at("w:val")) ? marks & ~D::STRUCK : marks | D::STRUCK;
        else if (n == "w:tab" && !properties) put("\t");
        else if (n == "w:tabs") x.skip();
        else if (n == "w:br") { if (x.at("w:type") == "page") turn = true; else put("\n"); }
        else if (n == "w:cr") put("\n");
        else if (n == "w:noBreakHyphen") put("-");
        else if (n == "w:pageBreakBefore" && inPara) b.now.page = !off(x.at("w:val"));
        else if (n == "w:tbl") { tables++; b.lose("tables"); }
        else if (n == "w:tr") cells = 0;
        else if (n == "w:tc") { if (cells++) { b.trim(); b.put("\t", 0); } }
        else if (n == "w:drawing" || n == "w:pict" || n == "w:object") { b.lose("pictures"); x.skip(); }
        else if (n == "mc:Fallback") x.skip();
        else if (n == "w:del" || n == "w:moveFrom") { if (inPara && !properties) { b.lose("changes someone suggested"); x.skip(); } }
        else if (n == "w:ins") { if (inPara && !properties) b.lose("changes someone suggested"); }
        else if (n == "w:footnoteReference" || n == "w:endnoteReference") b.lose("footnotes");
        else if (n == "w:commentReference") b.lose("comments");
        else if (n == "w:headerReference" || n == "w:footerReference") b.lose("headers and footers");
        else if (n == "w:hyperlink") b.lose("links");
        else if (n == "w:instrText" || n == "w:delText") x.skip();
        else if (n == "m:oMath") b.lose("equations");
        else if (n == "w:color" || n == "w:highlight" || n == "w:sz" || n == "w:rFonts" || n == "w:shd") { if (!(n == "w:color" && x.at("w:val") == "auto")) b.lose("fonts and colours"); }
        else if (n == "w:sdtPr" || n == "w:sectPrChange" || n == "w:pPrChange" || n == "w:rPrChange") x.skip();
    }
    if (!b.now.text.empty()) b.end();
    return b.full ? "It's too long to open here" : nullptr;
}

// ------------------------------------------------------------ OpenOffice's

struct Look { std::string name, based; int on = 0, off = 0, align = -1, kind = -1; bool page = false; };

void readLooks(std::string_view s, std::vector<Look>& looks, std::vector<std::pair<std::string, uint8_t>>& lists, Build& b, bool own) {
    Xml x(s);
    bool in = false, list = false;
    while (x.next() != Xml::END) {
        if (x.kind == Xml::CLOSE) { if (x.is("style:style")) in = false; if (x.is("text:list-style")) list = false; continue; }
        if (x.kind != Xml::OPEN) continue;
        if (x.is("office:body")) return;
        if (x.is("style:style")) {
            Look l{x.at("style:name"), x.at("style:parent-style-name")};
            const std::string v = l.name;
            if (v == "Title") l.kind = D::TITLE; else if (v.compare(0, 11, "Heading_20_") == 0) l.kind = std::clamp(number(v.substr(11)), 1, 3); else if (v == "Standard") l.kind = D::BODY;
            const std::string f = x.at("style:family");
            in = f == "paragraph" || f == "text";
            if (in) looks.push_back(l);
        } else if (in && x.is("style:text-properties")) {
            Look& l = looks.back();
            auto mark = [&](const char* a, int m, const char* no) { if (x.has(a)) (x.at(a) == no ? l.off : l.on) |= m; };
            mark("fo:font-weight", D::BOLD, "normal"); mark("fo:font-style", D::SLOPE, "normal");
            mark("style:text-underline-style", D::UNDER, "none"); mark("style:text-line-through-style", D::STRUCK, "none");
            if (own && (x.has("fo:font-size") || x.has("style:font-name") || x.has("fo:color") || x.has("fo:background-color"))) b.lose("fonts and colours");
        } else if (in && x.is("style:paragraph-properties")) {
            Look& l = looks.back();
            if (x.has("fo:text-align")) l.align = alignOf(x.at("fo:text-align"));
            l.page = x.at("fo:break-before") == "page";
        } else if (x.is("text:list-style")) { lists.push_back({x.at("style:name"), 0}); list = true; }
        else if (list && x.is("text:list-level-style-number")) { const int n = number(x.at("text:level")); if (n > 0 && n < 9) lists.back().second |= uint8_t(1 << (n - 1)); }
        else if (own && (x.is("style:header") || x.is("style:footer"))) b.lose("headers and footers");
    }
}

const char* readOdt(const Unzip& z, D& d) {
    std::string s, body;
    Build b{d, {}};
    std::vector<Look> looks;
    std::vector<std::pair<std::string, uint8_t>> lists;           // a bit for each level that has numbers
    if (z.get("styles.xml", s, XML_MOST)) {
        readLooks(s, looks, lists, b, false);
        if (s.find("<style:header>") != s.npos || s.find("<style:footer>") != s.npos) b.lose("headers and footers");
    }
    if (!z.get("content.xml", body, XML_MOST)) return z.has("content.xml") ? "It's too big, or damaged" : "It isn't an OpenOffice document";
    readLooks(body, looks, lists, b, true);
    auto look = [&](const std::string& name) {
        Look r;
        std::string at = name;
        for (int n = 0; n < 8 && !at.empty(); n++) {
            // (The document's own come after the ones in styles.xml.)
            auto i = std::find_if(looks.rbegin(), looks.rend(), [&](const Look& l) { return l.name == at; });
            if (i == looks.rend()) break;
            // What headings look like is theirs to say.
            if (i->kind <= 0) { r.on |= i->on & ~r.off; r.off |= i->off & ~r.on; }
            if (r.align < 0) r.align = i->align;
            if (r.kind < 0) r.kind = i->kind;
            if (!n) r.page = i->page;
            at = i->based;
        }
        return r;
    };
    const size_t from = body.find("<office:text");
    if (from == body.npos) return "It isn't a document of words";
    Xml x(std::string_view(body).substr(from));
    std::vector<int> on;                             // the marks of each span that's open
    std::vector<uint8_t> numbered;                   // and which kind each list is
    int marks = 0, tables = 0, cells = 0;
    bool para = false, first = false;
    while (x.next() != Xml::END && !b.full) {
        if (x.kind == Xml::TEXT) {
            if (!para) continue;
            std::string t, o;
            Xml::plain(x.raw, t);
            for (char c : t) {                       // any number of spaces and new lines are one space
                if (c == '\n' || c == '\t' || c == '\r') c = ' ';
                if (c == ' ' && (o.empty() ? b.now.text.empty() || b.now.text.back() == ' ' : o.back() == ' ')) continue;
                o += c;
            }
            b.put(o, uint8_t(marks));
            continue;
        }
        const std::string_view n = x.name;
        if (x.kind == Xml::CLOSE) {
            if (n == "text:p" || n == "text:h") { para = false; if (tables) b.put(" ", 0); else b.end(); }
            else if (n == "text:span") { if (!on.empty()) { marks = on.back(); on.pop_back(); } }
            else if (n == "text:list") { if (!numbered.empty()) numbered.pop_back(); }
            else if (n == "table:table-row") { b.trim(); b.end(); }
            else if (n == "table:table") tables--;
            continue;
        }
        if (n == "text:p" || n == "text:h") {
            const Look l = look(x.at("text:style-name"));
            para = true; on.clear(); marks = l.on;
            if (tables) continue;
            if (l.kind > 0) b.now.kind = uint8_t(l.kind);
            if (n == "text:h") b.now.kind = uint8_t(std::clamp(number(x.at("text:outline-level")), 1, 3));
            if (l.align >= 0) b.now.align = uint8_t(l.align);
            b.now.page = l.page;
            if (first && !numbered.empty() && !b.now.kind) { b.now.list = numbered.back(); b.now.level = deep(int(numbered.size()) - 1); }
            first = false;
        } else if (n == "text:span") { on.push_back(marks); const Look l = look(x.at("text:style-name")); marks = (marks | l.on) & ~l.off; }
        else if (n == "text:s") { const int c = x.has("text:c") ? std::clamp(number(x.at("text:c")), 0, 200) : 1; b.put(std::string(size_t(c), ' '), uint8_t(marks)); }
        else if (n == "text:tab") b.put("\t", uint8_t(marks));
        else if (n == "text:line-break") b.put("\n", uint8_t(marks));
        else if (n == "text:list") {
            uint8_t kind = numbered.empty() ? uint8_t(D::BULLET) : numbered.back();
            const std::string v = x.at("text:style-name");
            for (auto& l : lists) if (l.first == v) kind = l.second >> std::min<size_t>(numbered.size(), 7) & 1 ? D::NUMBER : D::BULLET;
            numbered.push_back(kind);
        } else if (n == "text:list-item") first = true;
        else if (n == "table:table") { tables++; b.lose("tables"); }
        else if (n == "table:table-row") cells = 0;
        else if (n == "table:table-cell") { if (cells++) { b.trim(); b.put("\t", 0); } }
        else if (n == "draw:frame" || n == "draw:custom-shape" || n == "draw:g" || n == "draw:line") { b.lose("pictures"); x.skip(); }
        else if (n == "office:annotation") { b.lose("comments"); x.skip(); }
        else if (n == "text:note") { b.lose("footnotes"); x.skip(); }
        else if (n == "text:tracked-changes") { b.lose("changes someone suggested"); x.skip(); }
        else if (n == "text:a") b.lose("links");
        else if (n == "text:sequence-decls" || n == "text:variable-decls" || n == "office:forms") x.skip();
    }
    if (!b.now.text.empty()) b.end();
    return b.full ? "It's too long to open here" : nullptr;
}

// ------------------------------------------------------------ and writing them

const char HEAD[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";

// Calls f for each stretch with the same marks, and g for tabs and new lines.
template <class F, class G> void stretches(const D::Para& p, F f, G g) {
    for (size_t i = 0; i < p.text.size();) {
        const uint8_t m = uint8_t(p.marks[i]);
        if (p.text[i] == '\t' || p.text[i] == '\n') { g(p.text[i], m); i++; continue; }
        size_t e = i + 1;
        while (e < p.text.size() && uint8_t(p.marks[e]) == m && p.text[e] != '\t' && p.text[e] != '\n') e++;
        f(std::string_view(p.text).substr(i, e - i), m);
        i = e;
    }
}

std::string writeDocx(const D& d, uint32_t when) {
    Zip z(when);
    z.add("[Content_Types].xml", std::string(HEAD) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/><Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/></Types>");
    z.add("_rels/.rels", std::string(HEAD) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>");
    z.add("word/_rels/document.xml.rels", std::string(HEAD) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/></Relationships>");
    std::string s = HEAD;
    s += "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Calibri\" w:hAnsi=\"Calibri\" w:eastAsia=\"Calibri\" w:cs=\"Calibri\"/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/><w:lang w:val=\"en-GB\"/></w:rPr></w:rPrDefault>"
         "<w:pPrDefault><w:pPr><w:spacing w:after=\"120\" w:line=\"264\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults><w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>";
    static const char* const SIZE[] = {"32", "26", "24", "52"};
    for (int i = 1; i < 5; i++) {
        const std::string n = std::to_string(i);
        s += i == 4 ? "<w:style w:type=\"paragraph\" w:styleId=\"Title\"><w:name w:val=\"Title\"/>" : "<w:style w:type=\"paragraph\" w:styleId=\"Heading" + n + "\"><w:name w:val=\"heading " + n + "\"/>";
        s += "<w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"240\" w:after=\"80\"/>" + (i == 4 ? "" : "<w:outlineLvl w:val=\"" + std::to_string(i - 1) + "\"/>") + "</w:pPr><w:rPr><w:b/><w:sz w:val=\"" + SIZE[i - 1] + "\"/><w:szCs w:val=\"" + SIZE[i - 1] + "\"/></w:rPr></w:style>";
    }
    z.add("word/styles.xml", s + "</w:styles>");
    // Each run of numbers is a list of its own, so that it starts from 1.
    std::string body = HEAD;
    body.reserve(d.size() * 5 / 4 + d.paras.size() * 60 + 4000);
    body += "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>";
    int lists = 1;
    bool counting = false;
    int n = 0;
    for (auto& p : d.paras) {
        if (!(++n & 15)) D::breathe();
        if (p.list == D::NUMBER) { if (!counting) { counting = true; lists++; } } else if (p.list == D::NONE) counting = false;
        body += "<w:p>";
        if (p.kind || p.align || p.list || p.page) {
            body += "<w:pPr>";
            if (p.kind == D::TITLE) body += "<w:pStyle w:val=\"Title\"/>"; else if (p.kind) { body += "<w:pStyle w:val=\"Heading"; body += char('0' + p.kind); body += "\"/>"; }
            if (p.page) body += "<w:pageBreakBefore/>";
            if (p.list) { body += "<w:numPr><w:ilvl w:val=\""; body += char('0' + p.level); body += "\"/><w:numId w:val=\"" + std::to_string(p.list == D::BULLET ? 1 : lists) + "\"/></w:numPr>"; }
            if (p.align) body += p.align == D::CENTRE ? "<w:jc w:val=\"center\"/>" : p.align == D::RIGHT ? "<w:jc w:val=\"right\"/>" : "<w:jc w:val=\"both\"/>";
            body += "</w:pPr>";
        }
        auto run = [&](uint8_t m) {
            body += "<w:r>";
            if (m) { body += "<w:rPr>"; if (m & D::BOLD) body += "<w:b/>"; if (m & D::SLOPE) body += "<w:i/>"; if (m & D::STRUCK) body += "<w:strike/>"; if (m & D::UNDER) body += "<w:u w:val=\"single\"/>"; body += "</w:rPr>"; }
        };
        stretches(p, [&](std::string_view t, uint8_t m) { run(m); body += "<w:t xml:space=\"preserve\">"; Xml::put(body, t); body += "</w:t></w:r>"; },
                  [&](char c, uint8_t m) { run(m); body += c == '\t' ? "<w:tab/></w:r>" : "<w:br/></w:r>"; });
        body += "</w:p>";
    }
    body += "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/><w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" w:header=\"708\" w:footer=\"708\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>";
    s = HEAD;
    s += "<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">";
    for (int k = 0; k < 2; k++) {
        s += "<w:abstractNum w:abstractNumId=\"" + std::to_string(k) + "\"><w:multiLevelType w:val=\"hybridMultilevel\"/>";
        for (int l = 0; l < 4; l++) {
            const std::string n = std::to_string(l);
            s += "<w:lvl w:ilvl=\"" + n + "\"><w:start w:val=\"1\"/><w:numFmt w:val=\"" + (k ? "decimal" : "bullet") + "\"/><w:lvlText w:val=\"" + (k ? "%" + std::to_string(l + 1) + "." : l % 2 ? "\u2013" : "\u2022") + "\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"" + std::to_string(l * 360 + 720) + "\" w:hanging=\"360\"/></w:pPr></w:lvl>";
        }
        s += "</w:abstractNum>";
    }
    s += "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
    for (int i = 2; i <= lists; i++) {
        s += "<w:num w:numId=\"" + std::to_string(i) + "\"><w:abstractNumId w:val=\"1\"/>";
        for (int l = 0; l < 4; l++) s += "<w:lvlOverride w:ilvl=\"" + std::to_string(l) + "\"><w:startOverride w:val=\"1\"/></w:lvlOverride>";
        s += "</w:num>";
    }
    z.add("word/numbering.xml", s + "</w:numbering>");
    z.add("word/document.xml", body);
    return std::move(z.done());
}

#define NAMESPACES "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\" xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" office:version=\"1.2\""

std::string writeOdt(const D& d, uint32_t when) {
    Zip z(when);
    z.add("mimetype", "application/vnd.oasis.opendocument.text");
    z.add("META-INF/manifest.xml", std::string(HEAD) + "<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" manifest:version=\"1.2\"><manifest:file-entry manifest:full-path=\"/\" manifest:version=\"1.2\" manifest:media-type=\"application/vnd.oasis.opendocument.text\"/>"
        "<manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/><manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/></manifest:manifest>");
    std::string s = HEAD;
    s += "<office:document-styles " NAMESPACES "><office:font-face-decls><style:font-face style:name=\"Calibri\" svg:font-family=\"Calibri, Carlito, sans-serif\"/></office:font-face-decls><office:styles><style:default-style style:family=\"paragraph\"><style:paragraph-properties fo:margin-bottom=\"0.21cm\" fo:line-height=\"110%\"/><style:text-properties style:font-name=\"Calibri\" fo:font-size=\"11pt\" fo:language=\"en\" fo:country=\"GB\"/></style:default-style>"
         "<style:style style:name=\"Standard\" style:family=\"paragraph\" style:class=\"text\"/>";
    static const char* const SIZE[] = {"16pt", "13pt", "12pt", "26pt"};
    for (int i = 1; i < 5; i++) {
        const std::string n = std::to_string(i);
        s += "<style:style style:name=\"" + (i == 4 ? std::string("Title\"") : "Heading_20_" + n + "\" style:display-name=\"Heading " + n + "\" style:default-outline-level=\"" + n + "\"") + " style:family=\"paragraph\" style:parent-style-name=\"Standard\" style:next-style-name=\"Standard\"><style:paragraph-properties fo:margin-top=\"0.42cm\" fo:margin-bottom=\"0.14cm\" fo:keep-with-next=\"always\"/><style:text-properties fo:font-size=\"" + SIZE[i - 1] + "\" fo:font-weight=\"bold\"/></style:style>";
    }
    z.add("styles.xml", s + "</office:styles><office:automatic-styles><style:page-layout style:name=\"A4\"><style:page-layout-properties fo:page-width=\"21cm\" fo:page-height=\"29.7cm\" fo:margin-top=\"2.54cm\" fo:margin-bottom=\"2.54cm\" fo:margin-left=\"2.54cm\" fo:margin-right=\"2.54cm\"/></style:page-layout></office:automatic-styles><office:master-styles><style:master-page style:name=\"Standard\" style:page-layout-name=\"A4\"/></office:master-styles></office:document-styles>");

    s = HEAD;
    s.reserve(d.size() * 5 / 4 + d.paras.size() * 60 + 6000);
    s += "<office:document-content " NAMESPACES "><office:automatic-styles>";
    for (int m = 1; m < 16; m++) {                   // a style for each way that words can be
        s += "<style:style style:name=\"T" + std::to_string(m) + "\" style:family=\"text\"><style:text-properties";
        if (m & D::BOLD) s += " fo:font-weight=\"bold\"";
        if (m & D::SLOPE) s += " fo:font-style=\"italic\"";
        if (m & D::UNDER) s += " style:text-underline-style=\"solid\" style:text-underline-width=\"auto\" style:text-underline-color=\"font-color\"";
        if (m & D::STRUCK) s += " style:text-line-through-style=\"solid\"";
        s += "/></style:style>";
    }
    static const char* const PARENT[] = {"Standard", "Heading_20_1", "Heading_20_2", "Heading_20_3", "Title"};
    static const char* const ALIGN[] = {"start", "center", "end", "justify"};
    bool used[40] = {};
    auto styleOf = [](const D::Para& p) { return p.kind * 8 + p.align * 2 + p.page; };
    for (auto& p : d.paras) used[styleOf(p)] = true;
    for (int i = 0; i < 40; i++) if (used[i]) s += "<style:style style:name=\"P" + std::to_string(i) + "\" style:family=\"paragraph\" style:parent-style-name=\"" + PARENT[i / 8] + "\"><style:paragraph-properties fo:text-align=\"" + ALIGN[i / 2 % 4] + "\"" + (i & 1 ? " fo:break-before=\"page\"" : "") + "/></style:style>";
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
    // Lists are inside each other here: each level's open for as long as it's needed. The kind of each that's open:
    std::vector<uint8_t> open;
    auto shut = [&](size_t to) { while (open.size() > to) { s += "</text:list-item></text:list>"; open.pop_back(); } };
    int n = 0;
    for (auto& p : d.paras) {
        if (!(++n & 15)) D::breathe();
        if (!p.list) shut(0);
        else {
            const size_t want = size_t(p.level) + 1;
            shut(want);
            if (open.size() == want && open.back() != p.list) shut(want - 1);
            if (open.size() == want) s += "</text:list-item><text:list-item>";
            while (open.size() < want) { s += p.list == D::NUMBER ? "<text:list text:style-name=\"L2\"><text:list-item>" : "<text:list text:style-name=\"L1\"><text:list-item>"; open.push_back(p.list); }
        }
        const bool head = p.kind && p.kind < D::TITLE;
        s += head ? "<text:h text:style-name=\"P" : "<text:p text:style-name=\"P"; s += std::to_string(styleOf(p)); s += '"';
        if (head) { s += " text:outline-level=\""; s += char('0' + p.kind); s += '"'; }
        s += '>';
        stretches(p, [&](std::string_view t, uint8_t m) {
            if (m) s += "<text:span text:style-name=\"T" + std::to_string(m & 15) + "\">";
            // Only the first of several spaces counts, and none at the start does.
            const size_t at = size_t(t.data() - p.text.data());
            for (size_t i = 0; i < t.size();) {
                if (t[i] == ' ' && (at + i == 0 || p.text[at + i - 1] == ' ' || p.text[at + i - 1] == '\n' || at + i + 1 == p.text.size())) {
                    size_t e = i;
                    while (e < t.size() && t[e] == ' ') e++;
                    s += "<text:s text:c=\"" + std::to_string(e - i) + "\"/>";
                    i = e;
                    continue;
                }
                size_t e = i + 1;
                while (e < t.size() && !(t[e] == ' ' && (t[e - 1] == ' ' || at + e + 1 == p.text.size()))) e++;
                Xml::put(s, t.substr(i, e - i));
                i = e;
            }
            if (m) s += "</text:span>";
        }, [&](char c, uint8_t m) {
            if (m) s += "<text:span text:style-name=\"T" + std::to_string(m & 15) + "\">";
            s += c == '\t' ? "<text:tab/>" : "<text:line-break/>";
            if (m) s += "</text:span>";
        });
        s += head ? "</text:h>" : "</text:p>";
    }
    shut(0);
    z.add("content.xml", s + "</office:text></office:body></office:document-content>");
    return std::move(z.done());
}
}

void (*Document::breathe)() = nothing;

Document::Type Document::typeOf(const std::string& n) {
    std::string e = n.substr(std::min(n.size(), n.rfind('.')));
    for (char& c : e) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return e == ".docx" ? DOCX : e == ".odt" ? ODT : e == ".txt" ? TXT : OTHER;
}
size_t Document::size() const { size_t n = 0; for (auto& p : paras) n += p.text.size() + 1; return n; }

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

const char* Document::read(const std::string& file, Type type) {
    paras.clear(); lost.clear();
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
            for (auto& p : paras) { const std::string t = tidy(p.text); if (t.size() != p.text.size()) { p.text = t; p.marks.assign(t.size(), 0); } }
        }
    }
    if (paras.empty()) paras.emplace_back();
    return why;
}

std::string Document::write(Type type, uint32_t when) const {
    if (type == DOCX) return writeDocx(*this, when);
    if (type == ODT) return writeOdt(*this, when);
    std::string s;
    s.reserve(size() + paras.size());
    for (auto& p : paras) { for (char c : p.text) if (c == '\n') s += "\r\n"; else s += c; s += "\r\n"; }
    return s;
}
