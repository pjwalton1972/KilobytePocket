// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sheet's files: Excel's, OpenOffice's and commas.
#include "book.h"
#include "document.h"
#include "graphfile.h"
#include "zip.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using B = Book;
constexpr size_t XML_MOST = 1100000;
const char HEAD[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";

int whole(const std::string& s) { return atoi(s.c_str()); }
bool yes(const std::string& v) { return v.empty() || (v != "0" && v != "false" && v != "none"); }
using graphfile::lose;
std::string exact(double n) { char s[40]; snprintf(s, sizeof s, "%.15g", n); if (strtod(s, nullptr) != n) snprintf(s, sizeof s, "%.17g", n); return s; }
std::string n2(int n) { return std::to_string(n); }
bool has(std::string_view s, std::string_view w) { return s.find(w) != s.npos; }
std::string plainText(Xml& x) { std::string t; while (x.next() == Xml::TEXT) Xml::plain(x.raw, t); return t; }
void clean(std::string& s) { for (char& c : s) if (c == '\n' || c == '\t' || c == '\r') c = ' '; }

// Excel's ways of showing numbers, by their numbers, or by how they're written.
B::Look lookOf(int id, const std::string& code) {
    B::Look l;
    l.places = 0;
    if (code.empty()) {
        switch (id) {
            case 1: l.format = B::FIXED; break; case 2: l.format = B::FIXED; l.places = 2; break; case 3: case 37: case 38: l.format = B::FIXED; break; case 4: case 39: case 40: l.format = B::FIXED; l.places = 2; break;
            case 9: l.format = B::PERCENT; break; case 10: l.format = B::PERCENT; l.places = 2; break;
            case 14: case 15: case 16: case 17: case 22: l.format = B::DATE; break; case 18: case 19: case 20: case 21: case 45: case 46: case 47: l.format = B::TIME; break;
            case 5: case 6: case 41: case 42: l.format = B::POUNDS; break; case 7: case 8: case 43: case 44: l.format = id == 43 ? B::FIXED : B::POUNDS; l.places = 2; break;
            default: l.places = 2;
        }
        return l;
    }
    std::string s;                                   // without what's quoted, and without colours
    const std::string first = code.substr(0, code.find(';'));
    for (size_t i = 0; i < first.size(); i++) {
        if (first[i] == '"') { const size_t e = first.find('"', i + 1); if (e == first.npos) break; s += "\x01" + first.substr(i + 1, e - i - 1); i = e; continue; }
        if (first[i] == '[' && i + 1 < first.size() && !strchr("$hHmMsS", first[i + 1])) { i = first.find(']', i); if (i == first.npos) break; continue; }
        s += first[i];
    }
    const size_t dot = s.find('.');
    if (dot != s.npos) for (size_t i = dot + 1; i < s.size() && (s[i] == '0' || s[i] == '#'); i++) l.places++;
    if (has(s, "%")) l.format = B::PERCENT;
    else if (has(s, "\xC2\xA3")) l.format = B::POUNDS; else if (has(s, "\xE2\x82\xAC")) l.format = B::EUROS; else if (has(s, "$")) l.format = B::DOLLARS;
    else if (has(s, "0") || has(s, "#")) l.format = B::FIXED;
    else if (has(s, "y") || has(s, "d") || has(s, "Y") || has(s, "D")) { l.format = B::DATE; l.places = 0; }
    else if (has(s, "h") || has(s, "H") || has(s, "ss")) { l.format = B::TIME; l.places = 0; }
    else l.places = 2;
    return l;
}
std::string codeOf(const B::Look& l) {
    std::string p = l.places ? "." + std::string(l.places, '0') : "";
    switch (l.format) {
        case B::FIXED: return "#,##0" + p;
        case B::POUNDS: return "[$\xC2\xA3-809]#,##0" + p;
        case B::DOLLARS: return "[$$-409]#,##0" + p;
        case B::EUROS: return "[$\xE2\x82\xAC-2]#,##0" + p;
        case B::PERCENT: return "0" + p + "%";
        case B::DATE: return "d\\ mmm\\ yyyy";
        case B::TIME: return "[hh]:mm";
        default: return "General";
    }
}
B::Cell answerOf(const B::Cell& x) { B::Cell c; c.type = x.type; c.n = x.n; c.look = x.look; return c; }
// Every look that's used, once.
int lookAt(std::vector<B::Look>& all, const B::Look& l) { for (size_t i = 0; i < all.size(); i++) if (all[i] == l) return int(i); all.push_back(l); return int(all.size()) - 1; }
}

// ------------------------------------------------------------ Excel's

const char* Book::readXlsx(const std::string& file) {
    Unzip z;
    if (!z.open(file)) return "It's damaged, or not what it says it is";
    std::string s;
    // Which file each sheet's in.
    struct Rel { std::string id, to; };
    std::vector<Rel> rels;
    if (z.get("xl/_rels/workbook.xml.rels", s, XML_MOST)) { Xml x(s); while (x.next() != Xml::END) if (x.kind == Xml::OPEN && x.is("Relationship")) rels.push_back({x.at("Id"), x.at("Target")}); }
    if (!z.get("xl/workbook.xml", s, XML_MOST)) return "It isn't an Excel workbook";
    std::vector<std::string> files;
    double since = 0;
    tables.clear();
    {
        Xml x(s);
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("workbookPr") && x.has("date1904") && yes(x.at("date1904"))) since = 1462;
            else if (x.is("definedName")) { if (x.at("name").compare(0, 6, "_xlnm.") != 0) lose(*this, "names for places"); }
            else if (x.is("sheet") && tables.size() < 30) {
                const std::string id = x.at("r:id");
                std::string to;
                for (auto& r : rels) if (r.id == id) to = r.to[0] == '/' ? r.to.substr(1) : "xl/" + r.to;
                tables.emplace_back(); tables.back().name = Document::tidy(x.at("name"));
                files.push_back(to);
            }
        }
    }
    if (tables.empty()) return "There's nothing in it";
    std::vector<Look> looks;
    if (z.get("xl/styles.xml", s, XML_MOST)) {
        struct Code { int id; std::string code; };
        std::vector<Code> codes;
        std::vector<Look> fonts, borders;            // what each has to do with how something looks
        std::vector<int32_t> fills;
        bool inFonts = false, inXfs = false, inFills = false, inBorders = false;
        int side = 0;
        // Colours by name: the theme's twelve, and Excel's old ones.
        std::vector<int32_t> theme{0xFFFFFF, 0, 0xEEECE1, 0x1F497D, 0x4F81BD, 0xC0504D, 0x9BBB59, 0x8064A2, 0x4BACC6, 0xF79646, 0x0000FF, 0x800080};
        if (std::string th; z.get("xl/theme/theme1.xml", th, XML_MOST)) {
            const size_t a = th.find("<a:clrScheme"), e = th.find("</a:clrScheme>");
            if (a != th.npos && e != th.npos && e > a) {
                Xml y(std::string_view(th).substr(a, e - a));
                std::vector<int32_t> got;
                while (y.next() != Xml::END) if (y.kind == Xml::OPEN) { if (y.is("a:srgbClr")) got.push_back(int32_t(strtoul(y.at("val").c_str(), nullptr, 16) & 0xFFFFFF)); else if (y.is("a:sysClr")) got.push_back(int32_t(strtoul(y.at("lastClr").c_str(), nullptr, 16) & 0xFFFFFF)); }
                if (got.size() >= 12) { got.resize(12); std::swap(got[0], got[1]); std::swap(got[2], got[3]); theme = got; }
            }
        }
        auto colourIn = [&](const Xml& y) -> int32_t {
            static const uint32_t OLD[] = {0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF, 0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080, 0xC0C0C0, 0x808080, 0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF, 0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF, 0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99, 0x3366FF, 0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696, 0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333};
            int32_t c = -1;
            if (y.has("rgb")) c = int32_t(strtoul(y.at("rgb").c_str(), nullptr, 16) & 0xFFFFFF);
            else if (y.has("theme")) { const size_t k = size_t(whole(y.at("theme"))); if (k < theme.size()) c = theme[k]; }
            else if (y.has("indexed")) { const int k = whole(y.at("indexed")); if (k >= 0 && k < 64) c = int32_t(OLD[k < 8 ? k : k - 8]); }
            if (c >= 0 && y.has("tint")) { const double t = strtod(y.at("tint").c_str(), nullptr); int32_t o = 0; for (int k = 16; k >= 0; k -= 8) { double v = c >> k & 255; v = t < 0 ? v * (1 + t) : v + (255 - v) * t; o = o << 8 | std::clamp(int(v + 0.5), 0, 255); } c = o; }
            return c;
        };
        Xml x(s);
        while (x.next() != Xml::END) {
            if (x.kind == Xml::CLOSE) { if (x.is("fonts")) inFonts = false; if (x.is("fills")) inFills = false; if (x.is("borders")) inBorders = false; if (x.is("cellXfs")) inXfs = false; continue; }
            if (x.kind != Xml::OPEN) continue;
            if (x.is("numFmt")) codes.push_back({whole(x.at("numFmtId")), x.at("formatCode")});
            else if (x.is("fonts")) inFonts = true;
            else if (x.is("cellXfs")) inXfs = true;
            else if (x.is("fills")) inFills = true;
            else if (x.is("borders")) inBorders = true;
            else if (x.is("dxfs")) x.skip();
            else if (inFills && x.is("fill")) fills.push_back(-1);
            else if (inFills && !fills.empty() && x.is("patternFill")) { const std::string k = x.at("patternType"); if (k == "solid") fills.back() = -2; else if (k.compare(0, 5, "light") == 0 || k == "mediumGray" || k.compare(0, 4, "dark") == 0) fills.back() = 0xC0C0C0; }
            else if (inFills && !fills.empty() && x.is("fgColor")) { if (fills.back() == -2) fills.back() = colourIn(x); }
            else if (inBorders && x.is("border")) borders.push_back({});
            else if (inBorders && !borders.empty() && (x.is("top") || x.is("left") || x.is("start") || x.is("bottom") || x.is("right") || x.is("end"))) {
                side = x.is("top") ? 0 : x.is("left") || x.is("start") ? 1 : x.is("bottom") ? 2 : 3;
                const std::string k = x.at("style");
                borders.back().lines = uint8_t(borders.back().lines | (k.empty() || k == "none" ? 0 : k == "double" ? 3 : k == "medium" || k == "thick" || k.compare(0, 6, "medium") == 0 ? 2 : 1) << side * 2);
            }
            else if (inFonts && x.is("font")) fonts.push_back({});
            else if (inFonts && !fonts.empty() && x.is("u")) { if (yes(x.at("val"))) fonts.back().under = true; }
            else if (inFonts && !fonts.empty() && x.is("color")) { const int32_t c = colourIn(x); fonts.back().ink = c > 0 ? colour(c) : 0; }
            else if (inFonts && !fonts.empty() && x.is("b")) { if (yes(x.at("val"))) fonts.back().bold = true; }
            else if (inFonts && !fonts.empty() && x.is("i")) { if (yes(x.at("val"))) fonts.back().slope = true; }
            else if (inXfs && x.is("xf")) {
                const int id = whole(x.at("numFmtId"));
                std::string code;
                for (auto& c : codes) if (c.id == id) code = c.code;
                Look l = lookOf(id, code == "General" ? "" : code);
                if (const size_t f = size_t(whole(x.at("fontId"))); f < fonts.size()) { l.bold = fonts[f].bold; l.slope = fonts[f].slope; l.under = fonts[f].under; l.ink = fonts[f].ink; }
                if (const size_t f = size_t(whole(x.at("fillId"))); f < fills.size() && fills[f] >= 0 && fills[f] != 0xFFFFFF) l.shade = colour(fills[f]);
                if (const size_t f = size_t(whole(x.at("borderId"))); f < borders.size()) l.lines = borders[f].lines;
                looks.push_back(l);
            } else if (inXfs && x.is("alignment") && !looks.empty()) { const std::string h = x.at("horizontal"); looks.back().align = h == "center" ? CENTRE : h == "right" ? RIGHT : h == "left" ? LEFT : USUAL; }
        }
    }
    std::vector<std::string> shared;
    if (z.get("xl/sharedStrings.xml", s, XML_MOST)) {
        Xml x(s);
        while (x.next() != Xml::END) {
            if (x.kind == Xml::OPEN && x.is("si")) shared.emplace_back();
            else if (x.kind == Xml::OPEN && x.is("t") && !shared.empty()) { std::string t = plainText(x); clean(t); shared.back() += t; }
            else if (x.kind == Xml::OPEN && x.is("rPh")) x.skip();
        }
    } else if (z.has("xl/sharedStrings.xml")) return "It's too big to open here";
    std::vector<std::pair<int, std::string>> drawings;
    for (size_t t = 0; t < tables.size(); t++) {
        if (!z.get(files[t], s, XML_MOST)) { if (z.has(files[t])) return "It's too big to open here"; continue; }
        struct Shared { int id, r, c; std::string text; };
        std::vector<Shared> formulas;
        Xml x(s);
        int row = -1, column = -1;
        size_t n = 0;
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("c")) {
                const std::string at = x.at("r"), type = x.at("t");
                if (at.empty()) column++;
                else { column = 0; size_t i = 0; for (; i < at.size() && at[i] >= 'A' && at[i] <= 'Z' && i < 3; i++) column = column * 26 + at[i] - 'A' + 1; column--; row = whole(at.substr(i)) - 1; }
                Cell c;
                if (const size_t k = size_t(whole(x.at("s"))); k < looks.size()) c.look = looks[k];
                std::string v;
                bool any = false;
                for (int deep = 1; deep && x.next() != Xml::END;) {
                    if (x.kind == Xml::CLOSE) { deep--; continue; }
                    if (x.kind != Xml::OPEN) continue;
                    deep++;
                    if (x.is("v") || x.is("t")) { v += plainText(x); any = true; deep--; }
                    else if (x.is("f")) {
                        const std::string kind = x.at("t"), si = x.at("si");
                        std::string f = plainText(x);
                        deep--;
                        if (kind == "shared") {
                            const int id = whole(si);
                            if (!f.empty()) formulas.push_back({id, row, column, "=" + f});
                            else for (auto& q : formulas) if (q.id == id) f = moved(q.text, row - q.r, column - q.c).substr(1);
                        }
                        if (!f.empty()) c.text = "=" + f;
                    }
                }
                if (row < 0 || row >= ROWS || column < 0 || column >= COLUMNS) { lose(*this, "what's past row 9999 or column IV"); continue; }
                if (any) {
                    if (type == "s") { const size_t k = size_t(whole(v)); v = k < shared.size() ? shared[k] : ""; }
                    if (type == "s" || type == "str" || type == "inlineStr") { clean(v); c.type = v.empty() ? EMPTY : WORDS; (c.text.empty() ? c.text : c.answer) = Document::tidy(v); }
                    else if (type == "b") { c.type = TRUTH; c.n = whole(v); }
                    else if (type == "e") { c.type = WRONG; c.n = v == "#DIV/0!" ? DIVIDE : v == "#REF!" ? REFERENCE : v == "#NAME?" ? NAME : v == "#NUM!" ? NUMERIC : v == "#N/A" ? MISSING : VALUE; }
                    else { c.type = NUMBER; c.n = strtod(v.c_str(), nullptr); if (c.look.format == DATE) c.n += since; }
                }
                if (c.type == EMPTY && c.text.empty() && (c.look == Look() || n > 4000)) continue;       // only a colour, or a whole column that's ready for something
                if (++n > MOST || count() > MOST) return "It has too many cells to open here";
                put(int(t), row, column, std::move(c));
            } else if (x.is("row")) { const std::string r = x.at("r"); row = r.empty() ? row + 1 : whole(r) - 1; column = -1; }
            else if (x.is("col")) {
                const int a = whole(x.at("min")) - 1, e = std::min(whole(x.at("max")) - 1, COLUMNS - 1);
                const double w = strtod(x.at("width").c_str(), nullptr);
                if (w > 0 && e - a < COLUMNS - 1) for (int c = std::max(a, 0); c <= e; c++) tables[t].widths[c] = uint16_t(std::clamp(w * 10, 20.0, 600.0));
            } else if (x.is("pane")) { if (x.at("state") == "frozen") { tables[t].stillRows = std::clamp(whole(x.at("ySplit")), 0, 4); tables[t].stillColumns = std::clamp(whole(x.at("xSplit")), 0, 3); } }
            else if (x.is("mergeCell")) lose(*this, "joined cells");
            else if (x.is("drawing")) drawings.push_back({int(t), graphfile::follow(z, files[t], x.at("r:id"))});
            else if (x.is("conditionalFormatting")) { lose(*this, "looks that change by themselves"); x.skip(); }
            else if (x.is("dataValidation")) lose(*this, "lists to choose from");
            else if (x.is("hyperlink")) lose(*this, "links");
            else if (x.is("legacyDrawing")) lose(*this, "comments");
        }
    }
    for (auto& [t, name] : drawings) if (!name.empty()) graphfile::readXlsx(z, *this, t, name);
    return nullptr;
}

std::string Book::writeXlsx(uint32_t when) const {
    Zip z(when);
    std::string s = HEAD, r = HEAD, w = HEAD;
    s += "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>";
    r += "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
    w += "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>";
    for (size_t t = 0; t < tables.size(); t++) {
        const std::string n = n2(int(t) + 1);
        s += "<Override PartName=\"/xl/worksheets/sheet" + n + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>";
        r += "<Relationship Id=\"rId" + n + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet" + n + ".xml\"/>";
        w += "<sheet name=\""; Xml::put(w, tables[t].name); w += "\" sheetId=\"" + n + "\" r:id=\"rId" + n + "\"/>";
    }
    std::string types = s;
    int chart = 0;
    auto drawn = [&](size_t t) { return !tables[t].graphs.empty(); };
    z.add("_rels/.rels", std::string(HEAD) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
    z.add("xl/_rels/workbook.xml.rels", r + "<Relationship Id=\"rId" + n2(int(tables.size()) + 1) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/></Relationships>");
    z.add("xl/workbook.xml", w + "</sheets><calcPr calcId=\"191029\" fullCalcOnLoad=\"1\"/></workbook>");
    std::vector<Look> looks{Look()};
    for (size_t t = 0; t < tables.size(); t++) {
        const Table& tab = tables[t];
        s = HEAD;
        s += "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheetViews><sheetView workbookViewId=\"0\"" + std::string(t ? "" : " tabSelected=\"1\"") + ">";
        if (tab.stillRows || tab.stillColumns) s += "<pane" + (tab.stillColumns ? " xSplit=\"" + n2(tab.stillColumns) + "\"" : "") + (tab.stillRows ? " ySplit=\"" + n2(tab.stillRows) + "\"" : "") + " topLeftCell=\"" + cellName(tab.stillRows, tab.stillColumns) + "\" activePane=\"" + (tab.stillRows && tab.stillColumns ? "bottomRight" : tab.stillRows ? "bottomLeft" : "topRight") + "\" state=\"frozen\"/>";
        s += "</sheetView></sheetViews><sheetFormatPr defaultRowHeight=\"15\"/>";
        if (!tab.widths.empty()) {
            s += "<cols>";
            for (auto& [c, wide] : tab.widths) { const std::string n = n2(c + 1); s += "<col min=\"" + n + "\" max=\"" + n + "\" width=\"" + n2(wide / 10) + "." + n2(wide % 10) + "\" customWidth=\"1\"/>"; }
            s += "</cols>";
        }
        s += "<sheetData>";
        // They're kept by columns here, and have to be in rows there.
        std::vector<std::pair<uint32_t, const Cell*>> all;
        all.reserve(tab.cells.size());
        for (auto& [k, c] : tab.cells) all.push_back({uint32_t(rowOf(k)) << 9 | uint32_t(columnOf(k)), &c});
        std::sort(all.begin(), all.end());
        s.reserve(s.size() + all.size() * 60);
        int row = -1, n = 0;
        for (auto& [k, c] : all) {
            if (!(++n & 31)) breathe();
            if (int(k >> 9) != row) { if (row >= 0) s += "</row>"; row = int(k >> 9); s += "<row r=\"" + n2(row + 1) + "\">"; }
            s += "<c r=\"" + cellName(row, int(k & 511)) + "\"";
            if (const int l = lookAt(looks, c->look)) s += " s=\"" + n2(l) + "\"";
            const bool f = c->isFormula();
            if (c->type == WORDS) s += f ? " t=\"str\"" : " t=\"inlineStr\""; else if (c->type == TRUTH) s += " t=\"b\""; else if (c->type == WRONG) s += " t=\"e\"";
            s += '>';
            if (f) { s += "<f>"; Xml::put(s, std::string_view(c->text).substr(1)); s += "</f>"; }
            if (c->type == NUMBER) s += "<v>" + exact(c->n) + "</v>";
            else if (c->type == TRUTH) s += c->n != 0 ? "<v>1</v>" : "<v>0</v>";
            else if (c->type == WRONG) { s += "<v>"; s += int(c->n) == ROUND_AND_ROUND ? "#VALUE!" : show(*c); s += "</v>"; }
            else if (c->type == WORDS) { s += f ? "<v>" : "<is><t xml:space=\"preserve\">"; Xml::put(s, c->words()); s += f ? "</v>" : "</t></is>"; }
            s += "</c>";
        }
        if (row >= 0) s += "</row>";
        s += "</sheetData>";
        if (drawn(t)) {
            const std::string n = n2(int(t) + 1);
            s += "<drawing r:id=\"rId1\"/>";
            types += graphfile::writeXlsx(z, *this, int(t), int(t) + 1, chart);
            z.add("xl/worksheets/_rels/sheet" + n + ".xml.rels", std::string(HEAD) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/drawing\" Target=\"../drawings/drawing" + n + ".xml\"/></Relationships>");
        }
        s += "</worksheet>";
        z.add("xl/worksheets/sheet" + n2(int(t) + 1) + ".xml", s);
    }
    s = HEAD;
    s += "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><numFmts count=\"" + n2(int(looks.size())) + "\">";
    for (size_t i = 0; i < looks.size(); i++) { s += "<numFmt numFmtId=\"" + n2(int(i) + 170) + "\" formatCode=\""; Xml::put(s, codeOf(looks[i])); s += "\"/>"; }
    // Every font, colour and border that's used, once each.
    std::vector<Look> fonts{Look()};
    std::vector<uint8_t> fills{0, 0}, borders{0};
    auto place = [](auto& v, const auto& x, size_t from) { for (size_t i = from; i < v.size(); i++) if (v[i] == x) return int(i); v.push_back(x); return int(v.size()) - 1; };
    auto fontOf = [](const Look& l) { Look f; f.bold = l.bold; f.slope = l.slope; f.under = l.under; f.ink = l.ink; return f; };
    auto rgb = [](uint8_t c) { char b[12]; snprintf(b, sizeof b, "FF%06X", unsigned(colours[c]) & 0xFFFFFF); return std::string(b); };
    std::string xfs;
    for (size_t i = 0; i < looks.size(); i++) {
        const Look& l = looks[i];
        const int f = place(fonts, fontOf(l), 0), k = l.shade ? place(fills, l.shade, 2) : 0, b = place(borders, l.lines, 0);
        xfs += "<xf numFmtId=\"" + n2(l.format == PLAIN ? 0 : int(i) + 170) + "\" fontId=\"" + n2(f) + "\" fillId=\"" + n2(k) + "\" borderId=\"" + n2(b) + "\" xfId=\"0\"" + (l.format ? " applyNumberFormat=\"1\"" : "") + (f ? " applyFont=\"1\"" : "") + (k ? " applyFill=\"1\"" : "") + (b ? " applyBorder=\"1\"" : "");
        xfs += l.align ? std::string(" applyAlignment=\"1\"><alignment horizontal=\"") + (l.align == LEFT ? "left" : l.align == CENTRE ? "center" : "right") + "\"/></xf>" : "/>";
    }
    s += "</numFmts><fonts count=\"" + n2(int(fonts.size())) + "\">";
    for (auto& f : fonts) s += std::string("<font>") + (f.bold ? "<b/>" : "") + (f.slope ? "<i/>" : "") + (f.under ? "<u/>" : "") + "<sz val=\"11\"/>" + (f.ink ? "<color rgb=\"" + rgb(f.ink) + "\"/>" : "") + "<name val=\"Calibri\"/></font>";
    s += "</fonts><fills count=\"" + n2(int(fills.size())) + "\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill>";
    for (size_t i = 2; i < fills.size(); i++) s += "<fill><patternFill patternType=\"solid\"><fgColor rgb=\"" + rgb(fills[i]) + "\"/><bgColor indexed=\"64\"/></patternFill></fill>";
    s += "</fills><borders count=\"" + n2(int(borders.size())) + "\">";
    for (uint8_t b : borders) {
        s += "<border>";
        static const char* const SIDES[] = {"left", "right", "top", "bottom"};
        static const int WHICH[] = {1, 3, 0, 2};
        for (int i = 0; i < 4; i++) { const int k = b >> WHICH[i] * 2 & 3; s += std::string("<") + SIDES[i] + (k ? std::string(" style=\"") + (k == 1 ? "thin" : k == 2 ? "medium" : "double") + "\"><color auto=\"1\"/></" + SIDES[i] + ">" : "/>"); }
        s += "<diagonal/></border>";
    }
    s += "</borders><cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs><cellXfs count=\"" + n2(int(looks.size())) + "\">" + xfs;
    z.add("xl/styles.xml", s + "</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>");
    z.add("[Content_Types].xml", types + "</Types>");
    return std::move(z.done());
}

// ------------------------------------------------------------ OpenOffice's

namespace {
// Its formulas say [.A1:.B2] and [$Sheet2.A1], with semicolons between.
}
std::string graphfile::fromOds(std::string_view f) {
    std::string o = "=";
    if (f.substr(0, 4) == "of:=") f.remove_prefix(4); else if (f.substr(0, 6) == "oooc:=") f.remove_prefix(6); else if (f.substr(0, 1) == "=") f.remove_prefix(1);
    for (size_t i = 0; i < f.size(); i++) {
        if (f[i] == '"') { const size_t e = std::min(f.find('"', i + 1), f.size() - 1); o += f.substr(i, e - i + 1); i = e; continue; }
        if (f[i] == ';') { o += ','; continue; }
        if (f[i] != '[') { o += f[i]; continue; }
        size_t e = i + 1;
        for (bool in = false; e < f.size() && (in || f[e] != ']'); e++) if (f[e] == '\'') in = !in;
        std::string_view a = f.substr(i + 1, e - i - 1);
        i = e;
        for (int part = 0; !a.empty(); part++) {
            if (a[0] == ':') { o += ':'; a.remove_prefix(1); continue; }
            std::string table;                       // up to a dot that isn't in quotes
            size_t k = 0;
            if (!a.empty() && a[0] == '$') k = 1;
            if (k < a.size() && a[k] == '\'') { for (k++; k < a.size(); k++) { if (a[k] == '\'') { if (k + 1 < a.size() && a[k + 1] == '\'') k++; else break; } table += a[k]; } k++; }
            else while (k < a.size() && a[k] != '.') table += a[k++];
            if (k >= a.size()) { o += "#REF!"; break; }
            if (!table.empty() && table != "#REF!") { if (!part) o += B::quoted(table) + "!"; }
            for (k++; k < a.size() && a[k] != ':'; k++) o += a[k];
            a.remove_prefix(k);
        }
    }
    return o;
}
std::string graphfile::toOds(std::string_view f) {
    std::string o = "of:=";
    int deep = 0;
    for (size_t i = 1; i < f.size();) {
        if (f[i] == '"') { const size_t e = std::min(f.find('"', i + 1), f.size() - 1); o += f.substr(i, e - i + 1); i = e + 1; continue; }
        // One place at a time: B::moved with nowhere to go tidies it, and this finds its end.
        size_t e = i;
        std::string table;
        if (f[e] == '\'') { for (e++; e < f.size(); e++) { if (f[e] == '\'') { if (e + 1 < f.size() && f[e + 1] == '\'') { e++; } else break; } table += f[e]; } e++; if (e >= f.size() || f[e] != '!') { o += f[i++]; continue; } e++; }
        else { size_t k = e; while (k < f.size() && (isalnum(uint8_t(f[k])) || f[k] == '_' || f[k] == '.' || uint8_t(f[k]) >= 0x80)) k++; if (k > e && k < f.size() && f[k] == '!') { table = std::string(f.substr(e, k - e)); e = k + 1; } }
        auto corner = [&](size_t& k) {
            size_t p = k; int l = 0, d = 0;
            if (p < f.size() && f[p] == '$') p++;
            while (p < f.size() && f[p] >= 'A' && f[p] <= 'Z') { p++; l++; }
            if (p < f.size() && f[p] == '$') p++;
            while (p < f.size() && f[p] >= '0' && f[p] <= '9') { p++; d++; }
            if (!l || l > 3 || !d || (p < f.size() && (isalnum(uint8_t(f[p])) || f[p] == '(' || f[p] == '_'))) return false;
            k = p;
            return true;
        };
        const size_t a = e;
        const bool start = !isalnum(uint8_t(f[i - 1])) && f[i - 1] != '_' && f[i - 1] != '.' && f[i - 1] != '$';
        if (start && corner(e)) {
            o += '[';
            if (!table.empty()) { o += "$'"; for (char c : table) { if (c == '\'') o += c; o += c; } o += '\''; }
            o += '.'; o += f.substr(a, e - a);
            size_t b = e;
            if (b < f.size() && f[b] == ':' && (b++, corner(b))) { o += ":."; o += f.substr(e + 1, b - e - 1); e = b; }
            o += ']';
            i = e;
            continue;
        }
        if (start && !table.empty()) { o += f.substr(i, a - i); i = a; continue; }
        if (start && (isalpha(uint8_t(f[i])) || f[i] == '_')) { while (i < f.size() && (isalnum(uint8_t(f[i])) || f[i] == '_' || f[i] == '.')) o += f[i++]; continue; }       // a function's name
        deep += f[i] == '(' ? 1 : f[i] == ')' ? -1 : 0;
        o += f[i] == ',' ? ';' : f[i];
        i++;
    }
    return o;
}
namespace {
using graphfile::fromOds; using graphfile::toOds;
double widthOf(const std::string& v) { const double n = strtod(v.c_str(), nullptr); return has(v, "mm") ? n / 10 : has(v, "in") ? n * 2.54 : has(v, "pt") ? n * 0.0353 : n; }        // in centimetres
constexpr double LETTER = 0.2;
}

const char* Book::readOds(const std::string& file) {
    Unzip z;
    if (!z.open(file)) return "It's damaged, or not what it says it is";
    std::string s;
    struct Style { std::string name, based, data; int bold = -1, slope = -1, align = -1, under = -1, shade = -1, ink = -1, lines = -1; double wide = 0; };
    std::vector<Style> styles;
    struct Data { std::string name; Look look; };
    std::vector<Data> datas;
    auto readStyles = [&](std::string_view text) {
        Xml x(text);
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            if (x.is("office:body")) return;
            if (x.is("style:style")) styles.push_back({x.at("style:name"), x.at("style:parent-style-name"), x.at("style:data-style-name")});
            else if (x.is("style:text-properties") && !styles.empty()) {
                if (x.has("fo:font-weight")) styles.back().bold = x.at("fo:font-weight") == "bold";
                if (x.has("fo:font-style")) styles.back().slope = x.at("fo:font-style") != "normal";
                if (x.has("style:text-underline-style")) styles.back().under = x.at("style:text-underline-style") != "none";
                if (x.has("fo:color")) { const std::string c = x.at("fo:color"); const int32_t v = c.size() == 7 && c[0] == '#' ? int32_t(strtoul(c.c_str() + 1, nullptr, 16)) : 0; styles.back().ink = v ? colour(v) : 0; }
            } else if (x.is("style:paragraph-properties") && !styles.empty() && x.has("fo:text-align")) { const std::string a = x.at("fo:text-align"); styles.back().align = a == "center" ? CENTRE : a == "end" || a == "right" ? RIGHT : LEFT; }
            else if (x.is("style:table-column-properties") && !styles.empty()) styles.back().wide = widthOf(x.at("style:column-width"));
            else if (x.is("style:table-cell-properties") && !styles.empty()) {
                Style& y = styles.back();
                if (x.has("fo:background-color")) { const std::string c = x.at("fo:background-color"); const int32_t v = c.size() == 7 && c[0] == '#' ? int32_t(strtoul(c.c_str() + 1, nullptr, 16)) : -1; y.shade = v == 0xFFFFFF ? 0 : colour(v); }
                auto line = [](const std::string& v) { return v.empty() || has(v, "none") ? 0 : has(v, "double") ? 3 : strtod(v.c_str(), nullptr) * (has(v, "cm") ? 28.3 : has(v, "in") ? 72 : 1) > 1.2 ? 2 : 1; };
                if (x.has("fo:border")) y.lines = line(x.at("fo:border")) * 0x55;
                static const char* const SIDES[] = {"fo:border-top", "fo:border-left", "fo:border-bottom", "fo:border-right"};
                for (int k = 0; k < 4; k++) if (x.has(SIDES[k])) y.lines = (std::max(y.lines, 0) & ~(3 << k * 2)) | line(x.at(SIDES[k])) << k * 2;
            }
            else if (x.is("number:number-style") || x.is("number:percentage-style") || x.is("number:currency-style") || x.is("number:date-style") || x.is("number:time-style")) {
                Data d{x.at("style:name"), Look()};
                d.look.places = 0;
                d.look.format = x.is("number:number-style") ? PLAIN : x.is("number:percentage-style") ? PERCENT : x.is("number:currency-style") ? POUNDS : x.is("number:date-style") ? DATE : TIME;
                const std::string end(x.name);
                while (x.next() != Xml::END && !(x.kind == Xml::CLOSE && x.name == end)) {
                    if (x.kind != Xml::OPEN) continue;
                    if (x.is("number:number")) { const bool fixed = x.has("number:decimal-places"); if (fixed) { d.look.places = uint8_t(std::clamp(whole(x.at("number:decimal-places")), 0, 9)); if (d.look.format == PLAIN) d.look.format = FIXED; } if (x.at("number:grouping") == "true" && d.look.format == PLAIN) d.look.format = FIXED; }
                    else if (x.is("number:text") && d.look.format <= FIXED) { const std::string c = plainText(x); if (has(c, "\xC2\xA3")) d.look.format = POUNDS; else if (has(c, "$")) d.look.format = DOLLARS; else if (has(c, "\xE2\x82\xAC")) d.look.format = EUROS; }
                    else if (x.is("number:currency-symbol")) { const std::string c = plainText(x); if (has(c, "$")) d.look.format = DOLLARS; else if (has(c, "\xE2\x82\xAC")) d.look.format = EUROS; }
                }
                if (d.look.format == PLAIN) d.look.places = 2;
                datas.push_back(d);
            }
        }
    };
    if (z.get("styles.xml", s, XML_MOST)) readStyles(s);
    if (!z.get("content.xml", s, 1800000)) return z.has("content.xml") ? "It's too big to open here" : "It isn't an OpenOffice spreadsheet";
    readStyles(s);
    auto look = [&](const std::string& name) {
        Look l;
        std::string at = name, data;
        int bold = -1, slope = -1, align = -1, under = -1, shade = -1, ink = -1, lines = -1;
        for (int n = 0; n < 6 && !at.empty(); n++) {
            auto i = std::find_if(styles.rbegin(), styles.rend(), [&](const Style& t) { return t.name == at; });
            if (i == styles.rend()) break;
            if (bold < 0) bold = i->bold;
            if (slope < 0) slope = i->slope;
            if (align < 0) align = i->align;
            if (under < 0) under = i->under;
            if (shade < 0) shade = i->shade;
            if (ink < 0) ink = i->ink;
            if (lines < 0) lines = i->lines;
            if (data.empty()) data = i->data;
            at = i->based;
        }
        for (auto i = datas.rbegin(); i != datas.rend() && !data.empty(); ++i) if (i->name == data) { l = i->look; break; }
        l.bold = bold > 0; l.slope = slope > 0; l.align = uint8_t(std::max(align, 0));
        l.under = under > 0; l.shade = uint8_t(std::max(shade, 0)); l.ink = uint8_t(std::max(ink, 0)); l.lines = uint8_t(std::max(lines, 0));
        return l;
    };
    std::vector<std::pair<std::string, Look>> known;         // looking takes a while, and there are only a few
    auto lookFor = [&](const std::string& n) { for (auto& k : known) if (k.first == n) return k.second; known.push_back({n, look(n)}); return known.back().second; };
    const size_t from = s.find("<office:spreadsheet");
    if (from == s.npos) return "It isn't a spreadsheet";
    Xml x(std::string_view(s).substr(from));
    tables.clear();
    int row = 0, column = 0, across = 0, times = 1;
    // Graphs are read afterwards, as they're in files of their own.
    struct Found { int t, r, c, w, h; std::string file; };
    std::vector<Found> graphs;
    auto found = [&](int r, int c, bool cell) {
        const Found f{int(tables.size()) - 1, r, c, std::clamp(int(widthOf(x.at("svg:width")) * 96 / 2.54 + 0.5), 60, 4000), std::clamp(int(widthOf(x.at("svg:height")) * 96 / 2.54 + 0.5), 60, 4000), ""};
        const double left = widthOf(x.at("svg:x")) * 96 / 2.54, top = widthOf(x.at("svg:y")) * 96 / 2.54;
        bool any = false;
        for (int deep = 1; deep && x.next() != Xml::END;) {
            if (x.kind == Xml::CLOSE) { deep--; continue; }
            if (x.kind != Xml::OPEN) continue;
            deep++;
            if (!x.is("draw:object")) continue;
            any = true;
            Found g = f;
            g.file = x.at("xlink:href");
            if (g.file.compare(0, 2, "./") == 0) g.file.erase(0, 2);
            if (!cell) {
                double at = 0;
                for (; g.c < COLUMNS - 1; g.c++) { auto i = tables.back().widths.find(g.c); at += i == tables.back().widths.end() ? 85.34 : i->second * 0.7559; if (at > left + 2) break; }
                g.r = std::clamp(int(top / 17.07 + 0.5), 0, ROWS - 1);
            }
            graphs.push_back(g);
        }
        if (!any) lose(*this, "pictures");
    };
    std::vector<std::string> usual(COLUMNS);                 // the look of what doesn't say, in each column
    while (x.next() != Xml::END) {
        if (x.kind == Xml::CLOSE) { if (x.is("table:table-row")) row += times; continue; }
        if (x.kind != Xml::OPEN) continue;
        if (x.is("table:table")) { if (tables.size() >= 30) break; tables.emplace_back(); tables.back().name = Document::tidy(x.at("table:name")); row = across = 0; usual.assign(COLUMNS, ""); }
        else if (tables.empty()) continue;
        else if (x.is("table:table-column")) {
            const int n = x.has("table:number-columns-repeated") ? whole(x.at("table:number-columns-repeated")) : 1;
            const std::string st = x.at("table:style-name");
            if (n < 200) for (auto& t : styles) if (t.name == st && t.wide > 0 && std::fabs(t.wide - 2.258) > 0.02) for (int c = across; c < std::min(across + n, COLUMNS); c++) tables.back().widths[c] = uint16_t(std::clamp(t.wide / LETTER * 10 + 0.5, 20.0, 600.0));
            for (int c = across; c < std::min(across + n, COLUMNS); c++) usual[size_t(c)] = x.at("table:default-cell-style-name");
            across += std::clamp(n, 0, COLUMNS);
        } else if (x.is("table:table-row")) { column = 0; times = x.has("table:number-rows-repeated") ? whole(x.at("table:number-rows-repeated")) : 1; if (times < 1) times = 1; }
        else if (x.is("table:table-cell") || x.is("table:covered-table-cell")) {
            const int n = x.has("table:number-columns-repeated") ? std::max(1, whole(x.at("table:number-columns-repeated"))) : 1;
            const std::string type = x.at("office:value-type"), v = x.at("office:value"), f = x.at("table:formula"), date = x.at("office:date-value"), time = x.at("office:time-value"), truth = x.at("office:boolean-value");
            if (x.is("table:covered-table-cell") || whole(x.at("table:number-columns-spanned")) > 1 || whole(x.at("table:number-rows-spanned")) > 1) lose(*this, "joined cells");
            Cell c;
            { std::string st = x.at("table:style-name"); if (st.empty() && column < COLUMNS) st = usual[size_t(column)]; c.look = lookFor(st); }
            std::string text;
            int lines = 0;
            for (int deep = 1; deep && x.next() != Xml::END;) {
                if (x.kind == Xml::CLOSE) { deep--; continue; }
                if (x.kind == Xml::TEXT) { if (deep > 1) Xml::plain(x.raw, text); continue; }
                if (x.is("office:annotation")) { lose(*this, "comments"); x.skip(); continue; }
                if (x.is("draw:frame")) { found(row, column, true); continue; }
                deep++;
                if (x.is("text:p") && lines++) text += ' ';
                else if (x.is("text:s")) text += std::string(size_t(x.has("text:c") ? std::clamp(whole(x.at("text:c")), 0, 100) : 1), ' ');
                else if (x.is("text:tab") || x.is("text:line-break")) text += ' ';
                else if (x.is("text:a")) lose(*this, "links");
            }
            clean(text);
            if (!f.empty()) c.text = fromOds(f);
            if (type == "float" || type == "percentage" || type == "currency") { c.type = NUMBER; c.n = strtod(v.c_str(), nullptr); if (type == "percentage" && c.look.format == PLAIN) c.look.format = PERCENT; if (type == "currency" && c.look.format == PLAIN) c.look.format = POUNDS; }
            else if (type == "date") { int y = 0, m = 1, d = 1, h = 0, q = 0; sscanf(date.c_str(), "%d-%d-%dT%d:%d", &y, &m, &d, &h, &q); c.type = NUMBER; c.n = y > 0 && m > 0 && m < 13 ? days(y, m, d) + (h * 60 + q) / 1440.0 : 0; if (c.look.format == PLAIN) { c.look.format = DATE; c.look.places = 0; } }
            else if (type == "time") { int h = 0, m = 0, q = 0; sscanf(time.c_str(), "PT%dH%dM%d", &h, &m, &q); c.type = NUMBER; c.n = (h * 3600.0 + m * 60 + q) / 86400; if (c.look.format == PLAIN) { c.look.format = TIME; c.look.places = 0; } }
            else if (type == "boolean") { c.type = TRUTH; c.n = truth == "true"; }
            else if (!text.empty()) { c.type = WORDS; (f.empty() ? c.text : c.answer) = Document::tidy(text); }
            const bool something = c.type != EMPTY || !c.text.empty() || (!(c.look == Look()) && n < 60 && times < 60 && n * times < 60);
            if (something) {
                if ((times > 1 && times > 2000) || n > COLUMNS || count() + size_t(n) * size_t(times) > MOST) return "It has too many cells to open here";
                for (int r = 0; r < times; r++) for (int k = 0; k < n; k++) {
                    if (row + r >= ROWS || column + k >= COLUMNS) { lose(*this, "what's past row 9999 or column IV"); break; }
                    put(int(tables.size()) - 1, row + r, column + k, c.copy());
                }
            }
            column += n;
        } else if (x.is("draw:frame")) found(0, 0, false);
        else if (x.is("draw:custom-shape") || x.is("draw:rect") || x.is("draw:line")) { lose(*this, "pictures"); x.skip(); }
        else if (x.is("table:named-range")) lose(*this, "names for places");
        else if (x.is("calcext:conditional-format")) lose(*this, "looks that change by themselves");
        else if (x.is("table:tracked-changes")) x.skip();
    }
    if (tables.empty()) return "There's nothing in it";
    for (auto& f : graphs) {
        Graph g;
        g.r = std::min(f.r, ROWS - 1); g.c = std::min(f.c, COLUMNS - 1); g.w = f.w; g.h = f.h;
        size_t n = 0;
        for (auto& k : tables) n += k.graphs.size();
        std::string c;
        if (n >= GRAPHS || !z.get(f.file + "/content.xml", c, XML_MOST) || !graphfile::readOds(c, *this, f.t, g)) { lose(*this, "some graphs"); continue; }
        tables[size_t(f.t)].graphs.push_back(std::move(g));
        breathe();
    }
    // Which rows stay in sight is in another file.
    if (z.get("settings.xml", s, XML_MOST)) {
        Xml y(s);
        int t = -1, modeX = 0, modeY = 0;
        while (y.next() != Xml::END) {
            if (y.kind != Xml::OPEN) continue;
            if (y.is("config:config-item-map-entry") && y.has("config:name")) { t = tableOf(y.at("config:name")); modeX = modeY = 0; }
            else if (y.is("config:config-item") && t >= 0) {
                const std::string n = y.at("config:name");
                const int v = whole(plainText(y));
                if (n == "HorizontalSplitMode") modeX = v; else if (n == "VerticalSplitMode") modeY = v;
                else if (n == "HorizontalSplitPosition" && modeX == 2) tables[size_t(t)].stillColumns = std::clamp(v, 0, 3); else if (n == "VerticalSplitPosition" && modeY == 2) tables[size_t(t)].stillRows = std::clamp(v, 0, 4);
            }
        }
    }
    return nullptr;
}

#define NAMESPACES "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\" xmlns:number=\"urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0\" xmlns:of=\"urn:oasis:names:tc:opendocument:xmlns:of:1.2\" xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" office:version=\"1.2\""

std::string Book::writeOds(uint32_t when) const {
    Zip z(when);
    z.add("mimetype", "application/vnd.oasis.opendocument.spreadsheet");
    std::string objects;
    int graph = 0;
    for (auto& t : tables) for (size_t i = 0; i < t.graphs.size(); i++) { const std::string o = "<manifest:file-entry manifest:full-path=\"Object " + n2(++graph); objects += o + "/\" manifest:media-type=\"application/vnd.oasis.opendocument.chart\"/>" + o + "/content.xml\" manifest:media-type=\"text/xml\"/>"; }
    graph = 0;
    z.add("META-INF/manifest.xml", std::string(HEAD) + "<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" manifest:version=\"1.2\"><manifest:file-entry manifest:full-path=\"/\" manifest:version=\"1.2\" manifest:media-type=\"application/vnd.oasis.opendocument.spreadsheet\"/><manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/><manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/><manifest:file-entry manifest:full-path=\"settings.xml\" manifest:media-type=\"text/xml\"/>" + objects + "</manifest:manifest>");
    z.add("styles.xml", std::string(HEAD) + "<office:document-styles " NAMESPACES "><office:styles><style:default-style style:family=\"table-cell\"><style:text-properties fo:font-family=\"Calibri, Carlito, sans-serif\" fo:font-size=\"11pt\"/></style:default-style><style:style style:name=\"Default\" style:family=\"table-cell\"/></office:styles></office:document-styles>");
    std::string s = HEAD;
    s += "<office:document-settings " NAMESPACES "><office:settings><config:config-item-set config:name=\"ooo:view-settings\"><config:config-item-map-indexed config:name=\"Views\"><config:config-item-map-entry><config:config-item config:name=\"ViewId\" config:type=\"string\">view1</config:config-item><config:config-item-map-named config:name=\"Tables\">";
    for (auto& t : tables) {
        s += "<config:config-item-map-entry config:name=\""; Xml::put(s, t.name); s += "\">";
        auto item = [&](const char* n, int v) { s += "<config:config-item config:name=\"" + std::string(n) + "\" config:type=\"" + (has(n, "Mode") || has(n, "Active") ? "short" : "int") + "\">" + n2(v) + "</config:config-item>"; };
        item("HorizontalSplitMode", t.stillColumns ? 2 : 0); item("VerticalSplitMode", t.stillRows ? 2 : 0); item("HorizontalSplitPosition", t.stillColumns); item("VerticalSplitPosition", t.stillRows);
        item("ActiveSplitRange", t.stillRows ? t.stillColumns ? 3 : 2 : t.stillColumns ? 1 : 2); item("PositionLeft", 0); item("PositionRight", t.stillColumns); item("PositionTop", 0); item("PositionBottom", t.stillRows);
        s += "</config:config-item-map-entry>";
    }
    z.add("settings.xml", s + "</config:config-item-map-named></config:config-item-map-entry></config:config-item-map-indexed></config:config-item-set></office:settings></office:document-settings>");

    std::vector<Look> looks{Look()};
    std::vector<int> widths;
    for (auto& t : tables) { for (auto& [k, c] : t.cells) lookAt(looks, c.look); for (auto& [c, w] : t.widths) if (std::find(widths.begin(), widths.end(), w) == widths.end()) widths.push_back(w); }
    s = HEAD;
    s += "<office:document-content " NAMESPACES "><office:automatic-styles><style:style style:name=\"co0\" style:family=\"table-column\"><style:table-column-properties style:column-width=\"2.258cm\"/></style:style>";
    for (int w : widths) { char b[40]; snprintf(b, sizeof b, "%.3f", w * LETTER / 10); s += "<style:style style:name=\"cw" + n2(w) + "\" style:family=\"table-column\"><style:table-column-properties style:column-width=\"" + b + "cm\"/></style:style>"; }
    for (size_t i = 0; i < looks.size(); i++) {
        const Look& l = looks[i];
        const std::string n = n2(int(i)), num = "<number:number number:decimal-places=\"" + n2(l.places) + "\" number:min-decimal-places=\"" + n2(l.places) + "\" number:min-integer-digits=\"1\"" + (l.format == PERCENT ? "" : " number:grouping=\"true\"") + "/>";
        switch (l.format) {
            case FIXED: s += "<number:number-style style:name=\"N" + n + "\">" + num + "</number:number-style>"; break;
            case PERCENT: s += "<number:percentage-style style:name=\"N" + n + "\">" + num + "<number:text>%</number:text></number:percentage-style>"; break;
            case POUNDS: case DOLLARS: case EUROS: s += "<number:currency-style style:name=\"N" + n + "\"><number:currency-symbol>" + (l.format == POUNDS ? "\xC2\xA3" : l.format == DOLLARS ? "$" : "\xE2\x82\xAC") + "</number:currency-symbol>" + num + "</number:currency-style>"; break;
            case DATE: s += "<number:date-style style:name=\"N" + n + "\"><number:day/><number:text> </number:text><number:month number:textual=\"true\"/><number:text> </number:text><number:year number:style=\"long\"/></number:date-style>"; break;
            case TIME: s += "<number:time-style style:name=\"N" + n + "\" number:truncate-on-overflow=\"false\"><number:hours number:style=\"long\"/><number:text>:</number:text><number:minutes number:style=\"long\"/></number:time-style>"; break;
        }
        s += "<style:style style:name=\"ce" + n + "\" style:family=\"table-cell\" style:parent-style-name=\"Default\"" + (l.format ? " style:data-style-name=\"N" + n + "\"" : "") + ">";
        auto rgb = [](uint8_t c) { char b[12]; snprintf(b, sizeof b, "#%06x", unsigned(colours[c]) & 0xFFFFFF); return std::string(b); };
        if (l.align || l.shade || l.lines) {
            s += "<style:table-cell-properties";
            if (l.align) s += " style:text-align-source=\"fix\"";
            if (l.shade) s += " fo:background-color=\"" + rgb(l.shade) + "\"";
            static const char* const SIDES[] = {"top", "left", "bottom", "right"};
            for (int k = 0; k < 4; k++) if (const int w = l.lines >> k * 2 & 3) { s += std::string(" fo:border-") + SIDES[k] + "=\"" + (w == 1 ? "0.75pt solid #000000\"" : w == 2 ? "1.75pt solid #000000\"" : "2.5pt double #000000\""); if (w == 3) s += std::string(" style:border-line-width-") + SIDES[k] + "=\"0.75pt 1pt 0.75pt\""; }
            s += "/>";
        }
        if (l.align) s += std::string("<style:paragraph-properties fo:text-align=\"") + (l.align == LEFT ? "start" : l.align == CENTRE ? "center" : "end") + "\"/>";
        if (l.bold || l.slope || l.under || l.ink) s += std::string("<style:text-properties") + (l.bold ? " fo:font-weight=\"bold\"" : "") + (l.slope ? " fo:font-style=\"italic\"" : "") + (l.under ? " style:text-underline-style=\"solid\" style:text-underline-width=\"auto\" style:text-underline-color=\"font-color\"" : "") + (l.ink ? " fo:color=\"" + rgb(l.ink) + "\"" : "") + "/>";
        s += "</style:style>";
    }
    s += "</office:automatic-styles><office:body><office:spreadsheet>";
    int n = 0;
    for (auto& tab : tables) {
        s += "<table:table table:name=\""; Xml::put(s, tab.name); s += "\">";
        if (!tab.graphs.empty()) { s += "<table:shapes>"; for (auto& g : tab.graphs) { const int t = int(&tab - tables.data()); s += graphfile::frame(*this, t, g, ++graph); graphfile::writeOds(z, *this, t, g, graph); breathe(); } s += "</table:shapes>"; }
        int at = 0;
        auto columns = [&](int k, const std::string& st) { if (k > 0) s += "<table:table-column table:style-name=\"" + st + "\"" + (k > 1 ? " table:number-columns-repeated=\"" + n2(k) + "\"" : "") + "/>"; };
        for (auto& [c, w] : tab.widths) { columns(c - at, "co0"); columns(1, "cw" + n2(w)); at = c + 1; }
        columns(COLUMNS - at, "co0");
        std::vector<std::pair<uint32_t, const Cell*>> all;
        all.reserve(tab.cells.size());
        for (auto& [k, c] : tab.cells) all.push_back({uint32_t(rowOf(k)) << 9 | uint32_t(columnOf(k)), &c});
        std::sort(all.begin(), all.end());
        s.reserve(s.size() + all.size() * 130);
        int row = 0, column = 0;
        bool in = false;
        for (auto& [k, c] : all) {
            if (!(++n & 31)) breathe();
            const int r = int(k >> 9), col = int(k & 511);
            if (!in || r != row) {
                if (in) { s += "</table:table-row>"; row++; }
                if (r > row) { s += "<table:table-row"; if (r - row > 1) s += " table:number-rows-repeated=\"" + n2(r - row) + "\""; s += "><table:table-cell/></table:table-row>"; }
                s += "<table:table-row>"; row = r; column = 0; in = true;
            }
            if (col > column) { s += "<table:table-cell"; if (col - column > 1) s += " table:number-columns-repeated=\"" + n2(col - column) + "\""; s += "/>"; }
            column = col + 1;
            s += "<table:table-cell";
            if (const int l = lookAt(looks, c->look)) s += " table:style-name=\"ce" + n2(l) + "\"";
            if (c->isFormula()) { s += " table:formula=\""; Xml::put(s, toOds(c->text)); s += '"'; }
            char b[60];
            if (c->type == NUMBER) {
                if (c->look.format == DATE && c->n >= 0 && c->n < 2900000 && std::floor(c->n) == c->n) { int y, m, d; date(c->n, y, m, d); snprintf(b, sizeof b, "%04d-%02d-%02d", y, m, d); s += std::string(" office:value-type=\"date\" office:date-value=\"") + b + "\""; }
                else if (const int q = int(c->n * 86400 + 0.5); c->look.format == TIME && c->n >= 0 && c->n < 20000 && q / 86400.0 == c->n) { snprintf(b, sizeof b, "PT%02dH%02dM%02dS", q / 3600, q / 60 % 60, q % 60); s += std::string(" office:value-type=\"time\" office:time-value=\"") + b + "\""; }
                else s += (c->look.format == PERCENT ? " office:value-type=\"percentage\" office:value=\"" : " office:value-type=\"float\" office:value=\"") + exact(c->n) + "\"";
            } else if (c->type == TRUTH) s += c->n != 0 ? " office:value-type=\"boolean\" office:boolean-value=\"true\"" : " office:value-type=\"boolean\" office:boolean-value=\"false\"";
            else if (c->type != EMPTY) s += " office:value-type=\"string\"";
            s += '>';
            if (c->type != EMPTY) {
                const std::string& t = show(*c);
                s += "<text:p>";
                size_t f = 0;                        // more than one space has to be said another way
                for (size_t i = 0; i < t.size(); i++) if (t[i] == ' ' && (!i || t[i - 1] == ' ' || i + 1 == t.size())) { Xml::put(s, std::string_view(t).substr(f, i - f)); s += "<text:s/>"; f = i + 1; }
                Xml::put(s, std::string_view(t).substr(f));
                s += "</text:p>";
            }
            s += "</table:table-cell>";
        }
        s += in ? "</table:table-row></table:table>" : "<table:table-row><table:table-cell/></table:table-row></table:table>";
    }
    z.add("content.xml", s + "</office:spreadsheet></office:body></office:document-content>");
    return std::move(z.done());
}

// ------------------------------------------------------------ all of them

const char* Book::read(const std::string& file, Kind kind) {
    fresh();
    const char* why = nullptr;
    if (kind == CSV) {
        const std::string s = Document::tidy(file.compare(0, 3, "\xEF\xBB\xBF") ? file : file.substr(3));
        // Commas, or semicolons or tabs, going by the first line.
        const std::string_view first = std::string_view(s).substr(0, s.find('\n'));
        const char by = has(first, "\t") ? '\t' : !has(first, ",") && has(first, ";") ? ';' : ',';
        int r = 0, c = 0;
        for (size_t i = 0; i < s.size() && !why;) {
            std::string v;
            bool quoted = false;
            if (s[i] == '"') {
                quoted = true;
                for (i++; i < s.size(); i++) { if (s[i] == '"') { if (i + 1 < s.size() && s[i + 1] == '"') i++; else { i++; break; } } v += s[i]; }
            }
            while (i < s.size() && s[i] != by && s[i] != '\n') { if (s[i] != '\r') v += s[i]; i++; }
            clean(v);
            if (r >= ROWS || c >= COLUMNS) lose(*this, "what's past row 9999 or column IV");
            else if (!v.empty()) {
                double n;
                // Numbers that begin with a nought are phone numbers and the like.
                const bool words = v[0] == '=' || v[0] == '\'' || (v.size() > 1 && v[0] == '0' && v[1] >= '0' && v[1] <= '9' && number(v, n, nullptr) && v.find_first_of("/-:") == v.npos);
                (void)quoted;
                if (words) { Cell w; w.type = WORDS; w.text = v; put(0, r, c, std::move(w)); } else enter(0, r, c, v);
                if (tables[0].cells.size() > MOST) why = "It has too many cells to open here";
            }
            if (i < s.size() && s[i] == by) { c++; i++; } else { i++; c = 0; r++; }
        }
    } else why = file.compare(0, 4, "\xD0\xCF\x11\xE0") == 0 ? "It has a password, or it's from an older Excel" : kind == XLSX ? readXlsx(file) : readOds(file);
    if (why) { fresh(); return why; }
    // The formulas can only be read once all the tables are there.
    for (size_t t = 0; t < tables.size(); t++) for (auto& [k, c] : tables[t].cells) if (c.text.size() > 1 && c.text[0] == '=' && kind != CSV && !(c.type == WORDS && c.answer.empty())) {
        c.kept = c.type != EMPTY;                    // if there's an answer with it
        prepare(int(t), c);
        if (c.kept) lose(*this, "some of the sums");
    }
    workOut();
    return nullptr;
}

std::string Book::write(Kind kind, uint32_t when) const {
    if (kind == XLSX) return writeXlsx(when);
    if (kind == ODS) return writeOds(when);
    std::string s;
    int rows, columns;
    tables[0].size(rows, columns);
    for (int r = 0; r < rows; r++) {
        int last = -1;
        for (int c = 0; c < columns; c++) if (const Cell* x = tables[0].at(r, c); x && x->type != EMPTY) last = c;
        for (int c = 0; c <= last; c++) {
            if (c) s += ',';
            const Cell* x = tables[0].at(r, c);
            if (!x || x->type == EMPTY) continue;
            std::string v = x->type == NUMBER && x->look.format != DATE && x->look.format != TIME && x->look.format != PERCENT ? exact(x->n) : x->type == NUMBER && (x->look.format == DATE || x->look.format == PERCENT) ? typed(answerOf(*x)) : show(*x);
            if (v.find_first_of(",\"\n") != v.npos) { std::string q = "\""; for (char ch : v) { if (ch == '"') q += ch; q += ch; } v = q + "\""; }
            s += v;
        }
        s += "\r\n";
        if (!(r & 31)) breathe();
    }
    return s;
}
