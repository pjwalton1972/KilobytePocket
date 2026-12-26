// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma GCC optimize("Os")                        // it's long, and it's seldom in a hurry
#include "graphfile.h"
#include "document.h"
#include "zip.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace graphfile {
namespace {
using B = Book;
using G = Book::Graph;
constexpr size_t XML_MOST = 1100000;
constexpr int EMU = 9525;                            // to a 96th of an inch
#define HEAD "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
#define OPEN_FORMATS "http://schemas.openxmlformats.org/"
#define IDS " xmlns:r=\"" OPEN_FORMATS "officeDocument/2006/relationships\""

constexpr int32_t MINE[8] = {0x2A6FB0, 0xE07B28, 0x4A9A54, 0xC23B4B, 0x7A5AA6, 0x8A6A4E, 0xC8649C, 0x6E7780};        // for what has no colour of its own, or they might all be the same, or none
int whole(const std::string& s) { return atoi(s.c_str()); }
std::string n2(int n) { return std::to_string(n); }
std::string exact(double n) { char s[40]; snprintf(s, sizeof s, "%.15g", n); return s; }
std::string safe(std::string_view s) { std::string o; Xml::put(o, s); return o; }
std::string_view local(const Xml& x) { const size_t c = x.name.find(':'); return c == x.name.npos ? x.name : x.name.substr(c + 1); }
bool on(const Xml& x) { const std::string v = x.at("val"); return v.empty() || v == "1" || v == "true"; }
std::string textOf(Xml& x) { std::string t; while (x.next() == Xml::TEXT) Xml::plain(x.raw, t); return t; }        // ends having read its close
int colourOf(const std::string& v) { return v.size() == 6 ? int(strtoul(v.c_str(), nullptr, 16)) & 0xFFFFFF : -1; }
std::string hex(int32_t c) { char s[12]; snprintf(s, sizeof s, "%06X", unsigned(c) & 0xFFFFFF); return s; }
int columnWide(const B::Table& t, int c) { auto i = t.widths.find(c); return (i == t.widths.end() ? B::USUAL_WIDTH : i->second) * 7 / 10 + 5; }
constexpr int ROW = 20;

// ------------------------------------------------------------ Excel's

std::string words(const std::string& s, int size, bool turned = false) {
    return "<c:title><c:tx><c:rich><a:bodyPr" + std::string(turned ? " rot=\"-5400000\" vert=\"horz\"" : "") + "/><a:p><a:pPr><a:defRPr sz=\"" + n2(size) + "\" b=\"1\"/></a:pPr><a:r><a:rPr lang=\"en-GB\" sz=\"" + n2(size) + "\" b=\"1\"/><a:t>" + safe(s) + "</a:t></a:r></a:p></c:rich></c:tx><c:overlay val=\"0\"/></c:title>";
}
// A place, and what's in it now, for whatever only looks.
std::string place(const B& b, int t, const std::string& at, bool numbers) {
    B::Range r;
    std::string s = numbers ? "<c:numRef><c:f>" : "<c:strRef><c:f>";
    s += safe(at) + "</c:f>";
    if (b.range(t, at, r)) {
        const int n = std::min(r.size(), 500);
        s += numbers ? "<c:numCache><c:formatCode>General</c:formatCode>" : "<c:strCache>";
        s += "<c:ptCount val=\"" + n2(n) + "\"/>";
        for (int i = 0; i < n; i++) {
            const B::Cell* c = b.in(r, i);
            if (!c || c->type == B::EMPTY || (numbers && c->type != B::NUMBER)) continue;
            s += "<c:pt idx=\"" + n2(i) + "\"><c:v>" + (numbers ? exact(c->n) : safe(b.show(*c))) + "</c:v></c:pt>";
        }
        s += numbers ? "</c:numCache>" : "</c:strCache>";
    }
    return s + (numbers ? "</c:numRef>" : "</c:strRef>");
}

std::string chartOf(const B& b, int t, const G& g) {
    std::string s = HEAD "<c:chartSpace xmlns:c=\"" OPEN_FORMATS "drawingml/2006/chart\" xmlns:a=\"" OPEN_FORMATS "drawingml/2006/main\"" IDS "><c:roundedCorners val=\"0\"/><c:chart>";
    s += g.title.empty() ? "<c:autoTitleDeleted val=\"1\"/>" : words(g.title, 1400) + "<c:autoTitleDeleted val=\"0\"/>";
    s += "<c:plotArea><c:layout/>";
    static const char* const NAMES[] = {"barChart", "barChart", "lineChart", "areaChart", "pieChart", "scatterChart"};
    const std::string name = NAMES[g.kind];
    const bool bars = g.kind == G::UPRIGHT || g.kind == G::SIDEWAYS, points = g.kind == G::POINTS, pie = g.kind == G::PIE;
    s += "<c:" + name + ">";
    if (bars) s += g.kind == G::SIDEWAYS ? "<c:barDir val=\"bar\"/>" : "<c:barDir val=\"col\"/>";
    if (points) s += "<c:scatterStyle val=\"lineMarker\"/>";
    else if (!pie) s += "<c:grouping val=\"" + std::string(g.heap == G::PILED ? "stacked" : g.heap == G::SHARES ? "percentStacked" : bars ? "clustered" : "standard") + "\"/>";
    s += pie ? "<c:varyColors val=\"1\"/>" : "<c:varyColors val=\"0\"/>";
    const std::string labels = std::string("<c:dLbls><c:showLegendKey val=\"0\"/><c:showVal val=\"") + (g.numbers && !pie ? "1" : "0") + "\"/><c:showCatName val=\"0\"/><c:showSerName val=\"0\"/><c:showPercent val=\"" + (g.numbers && pie ? "1" : "0") + "\"/><c:showBubbleSize val=\"0\"/></c:dLbls>";
    int n = 0;
    for (auto& e : g.series) {
        const std::string k = n2(n++);
        s += "<c:ser><c:idx val=\"" + k + "\"/><c:order val=\"" + k + "\"/>";
        B::Range r;
        if (!e.name.empty()) s += b.range(t, e.name, r) ? "<c:tx>" + place(b, t, e.name, false) + "</c:tx>" : "<c:tx><c:v>" + safe(e.name) + "</c:v></c:tx>";
        const bool line = g.kind == G::LINES || points;
        auto filled = [](int32_t c) { return "<a:solidFill><a:srgbClr val=\"" + hex(c) + "\"/></a:solidFill>"; };
        const std::string fill = filled(e.colour >= 0 ? e.colour : MINE[(n - 1) % 8]);
        if (points && !g.joined) s += "<c:spPr><a:ln w=\"19050\"><a:noFill/></a:ln></c:spPr>"; else s += "<c:spPr>" + (line ? "<a:ln w=\"28575\">" + fill + "</a:ln>" : fill) + "</c:spPr>";
        if (bars) s += "<c:invertIfNegative val=\"0\"/>";
        if (line) s += !g.marks ? std::string("<c:marker><c:symbol val=\"none\"/></c:marker>") : "<c:marker><c:symbol val=\"" + std::string(n % 4 == 1 ? "circle" : n % 4 == 2 ? "square" : n % 4 == 3 ? "triangle" : "diamond") + "\"/><c:size val=\"6\"/>" + "<c:spPr>" + fill + "</c:spPr>" + "</c:marker>";
        if (pie && b.range(t, e.values, r)) for (int i = 0; i < std::min(r.size(), 40); i++) s += "<c:dPt><c:idx val=\"" + n2(i) + "\"/><c:bubble3D val=\"0\"/><c:spPr>" + filled(MINE[i % 8]) + "</c:spPr></c:dPt>";
        s += labels;
        if (!e.labels.empty()) s += points ? "<c:xVal>" + place(b, t, e.labels, true) + "</c:xVal>" : "<c:cat>" + place(b, t, e.labels, false) + "</c:cat>";
        s += (points ? "<c:yVal>" : "<c:val>") + place(b, t, e.values, true) + (points ? "</c:yVal><c:smooth val=\"0\"/>" : "</c:val>");
        if (g.kind == G::LINES) s += "<c:smooth val=\"0\"/>";
        s += "</c:ser>";
    }
    s += labels;
    if (bars) s += g.heap ? "<c:gapWidth val=\"60\"/><c:overlap val=\"100\"/>" : "<c:gapWidth val=\"60\"/>";
    if (g.kind == G::LINES) s += "<c:marker val=\"1\"/>";
    if (pie) s += "<c:firstSliceAng val=\"0\"/></c:pieChart>";
    else {
        s += "<c:axId val=\"111\"/><c:axId val=\"222\"/></c:" + name + ">";
        const char *under = g.kind == G::SIDEWAYS ? "l" : "b", *side = g.kind == G::SIDEWAYS ? "b" : "l";
        const std::string rest = "<c:majorTickMark val=\"out\"/><c:minorTickMark val=\"none\"/><c:tickLblPos val=\"low\"/>";
        s += std::string(points ? "<c:valAx>" : "<c:catAx>") + "<c:axId val=\"111\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"" + under + "\"/>" + (g.along.empty() ? "" : words(g.along, 1000, g.kind == G::SIDEWAYS)) + "<c:numFmt formatCode=\"General\" sourceLinked=\"1\"/>" + rest + "<c:crossAx val=\"222\"/><c:crosses val=\"autoZero\"/>" + (points ? "<c:crossBetween val=\"midCat\"/></c:valAx>" : "<c:auto val=\"0\"/><c:lblAlgn val=\"ctr\"/><c:lblOffset val=\"100\"/><c:noMultiLvlLbl val=\"0\"/></c:catAx>");
        s += "<c:valAx><c:axId val=\"222\"/><c:scaling><c:orientation val=\"minMax\"/>" + (g.most == g.most ? "<c:max val=\"" + exact(g.most) + "\"/>" : "") + (g.least == g.least ? "<c:min val=\"" + exact(g.least) + "\"/>" : "") + "</c:scaling><c:delete val=\"0\"/><c:axPos val=\"" + side + "\"/>" + (g.grid ? "<c:majorGridlines><c:spPr><a:ln w=\"9525\"><a:solidFill><a:srgbClr val=\"D9D9D9\"/></a:solidFill></a:ln></c:spPr></c:majorGridlines>" : "") + (g.up.empty() ? "" : words(g.up, 1000, g.kind != G::SIDEWAYS)) + "<c:numFmt formatCode=\"" + (g.heap == G::SHARES ? "0%\" sourceLinked=\"0\"/>" : "General\" sourceLinked=\"1\"/>") + rest + "<c:crossAx val=\"111\"/><c:crosses val=\"autoZero\"/><c:crossBetween val=\"" + (points || g.kind == G::AREAS ? "midCat" : "between") + "\"/></c:valAx>";
    }
    s += "</c:plotArea>";
    if (g.key) s += "<c:legend><c:legendPos val=\"r\"/><c:overlay val=\"0\"/></c:legend>";
    return s + "<c:plotVisOnly val=\"1\"/><c:dispBlanksAs val=\"gap\"/></c:chart></c:chartSpace>";
}

bool readChart(const std::string& xml, B& b, G& g) {
    g.key = g.grid = false; g.marks = true;
    bool kind = false, bubble = false, anyMarks = false, noMarks = false;
    std::vector<std::string_view> in;                // what it's inside
    auto inside = [&](std::string_view n) { return std::find(in.begin(), in.end(), n) != in.end(); };
    struct Axis { bool values = false, grid = false; char side = 'b'; double least = NAN, most = NAN; std::string title; } axis;
    std::vector<Axis> axes;
    Xml x(xml);
    while (x.next() != Xml::END) {
        if (x.kind == Xml::CLOSE) {
            const std::string_view n = local(x);
            if (n == "catAx" || n == "dateAx" || n == "valAx") axes.push_back(axis);
            if (!in.empty()) in.pop_back();
            continue;
        }
        if (x.kind != Xml::OPEN) continue;
        const std::string_view n = local(x), up = in.empty() ? std::string_view() : in.back();
        const bool ser = inside("ser");
        if (n == "extLst" || n == "AlternateContent" || n == "txPr") { x.skip(); continue; }
        if (up == "plotArea" && n.size() > 5 && n.substr(n.size() - 5) == "Chart") {
            const std::string_view k = n;
            const bool deep = k.find("3D") != k.npos;
            if (deep) lose(b, "graphs' depth");
            const uint8_t was = g.kind;
            if (k.substr(0, 3) == "bar") g.kind = G::UPRIGHT; else if (k.substr(0, 4) == "line") g.kind = G::LINES; else if (k.substr(0, 4) == "area") g.kind = G::AREAS;
            else if (k.substr(0, 3) == "pie") g.kind = G::PIE; else if (k == "scatterChart") { g.kind = G::POINTS; g.joined = true; }
            else { g.kind = k == "doughnutChart" || k == "ofPieChart" ? G::PIE : k == "bubbleChart" ? G::POINTS : G::LINES; lose(b, "some kinds of graph"); }
            if (k == "bubbleChart") bubble = true;
            if (kind && was != g.kind) { lose(b, "graphs of two kinds at once"); g.kind = was; }
            kind = true;
        } else if (n == "barDir") { if (x.at("val") == "bar" && g.kind == G::UPRIGHT) g.kind = G::SIDEWAYS; }
        else if (n == "grouping") { const std::string v = x.at("val"); g.heap = v == "stacked" ? G::PILED : v == "percentStacked" ? G::SHARES : G::APART; }
        else if (n == "ser") { if (g.series.size() < B::SERIES) g.series.emplace_back(); else { lose(b, "some of a graph"); x.skip(); continue; } }
        else if (n == "trendline" || n == "errBars") { lose(b, n == "trendline" ? "graphs' trends" : "graphs' error bars"); x.skip(); continue; }
        else if (n == "dPt") { x.skip(); continue; }
        else if (n == "f" && ser) {
            const std::string f = Document::tidy(textOf(x));
            auto& e = g.series.back();
            if (inside("tx")) e.name = f.size() > 1 && f[0] == '"' && f.back() == '"' ? f.substr(1, f.size() - 2) : f; else if (inside("cat") || inside("xVal")) e.labels = f; else if (inside("val") || inside("yVal")) e.values = f;
            continue;
        } else if (n == "v" && ser && up == "tx") { g.series.back().name = Document::tidy(textOf(x)); continue; }
        else if (n == "srgbClr" && ser && !inside("marker") && !inside("dLbls") && inside("spPr") && inside("solidFill")) { if (g.series.back().colour < 0) g.series.back().colour = colourOf(x.at("val")); }
        else if (n == "noFill" && ser && up == "ln" && !inside("marker")) { if (g.kind == G::POINTS) g.joined = false; }
        else if (n == "symbol" && ser) (x.at("val") == "none" ? noMarks : anyMarks) = true;
        else if ((n == "showVal" || n == "showPercent") && on(x)) g.numbers = true;
        else if (n == "catAx" || n == "dateAx" || n == "valAx") { axis = {}; axis.values = n == "valAx"; }
        else if (n == "axPos") axis.side = x.at("val").empty() ? 'b' : x.at("val")[0];
        else if (n == "majorGridlines") axis.grid = true;
        else if (n == "max" && up == "scaling") axis.most = strtod(x.at("val").c_str(), nullptr);
        else if (n == "min" && up == "scaling") axis.least = strtod(x.at("val").c_str(), nullptr);
        else if (n == "logBase") lose(b, "graphs' steps of ten");
        else if (n == "legend") g.key = true;
        else if (n == "t" && inside("title") && !ser) { const std::string v = Document::tidy(textOf(x)); (inside("valAx") || inside("catAx") || inside("dateAx") ? axis.title : g.title) += v; continue; }
        in.push_back(n);
    }
    if (bubble) g.joined = false;
    if (noMarks && !anyMarks && (g.kind != G::POINTS || g.joined)) g.marks = false;
    int second = 0;
    bool sided = false;
    for (auto& a : axes) sided |= a.side == 'b' || a.side == 't';
    for (auto& a : axes) {
        const bool under = g.kind == G::POINTS ? sided ? a.side == 'b' || a.side == 't' : &a == &axes[0] : !a.values;
        if (under) { if (g.along.empty()) g.along = a.title; continue; }
        if (second++) continue;
        g.up = a.title; g.grid = a.grid; g.least = a.least; g.most = a.most;
    }
    for (size_t i = 0; i < g.series.size(); i++) if (g.series[i].colour == MINE[i % 8]) g.series[i].colour = -1;
    if (second > 1) lose(b, "a second scale on graphs");
    std::erase_if(g.series, [](const B::Series& s) { return s.values.empty(); });
    return kind && !g.series.empty();
}
std::string folderOf(const std::string& part) { return part.substr(0, part.rfind('/') + 1); }
}

void lose(Book& b, const char* what) { if (b.lost.find(what) == std::string::npos) { if (!b.lost.empty()) b.lost += ", "; b.lost += what; } }

std::string follow(const Unzip& z, const std::string& part, const std::string& id) {
    const std::string folder = folderOf(part);
    std::string s;
    if (!z.get(folder + "_rels/" + part.substr(folder.size()) + ".rels", s, XML_MOST)) return "";
    Xml x(s);
    while (x.next() != Xml::END) if (x.kind == Xml::OPEN && x.is("Relationship") && x.at("Id") == id) {
        std::string to = x.at("Target");
        if (to.empty()) return "";
        if (to[0] == '/') return to.substr(1);
        std::string from = folder;
        while (to.compare(0, 3, "../") == 0) { to.erase(0, 3); if (!from.empty()) from.pop_back(); from = folderOf(from); }
        return from + to;
    }
    return "";
}

std::string writeXlsx(Zip& z, const Book& b, int t, int n, int& chart) {
    const B::Table& tab = b.tables[size_t(t)];
    std::string s = HEAD "<xdr:wsDr xmlns:xdr=\"" OPEN_FORMATS "drawingml/2006/spreadsheetDrawing\" xmlns:a=\"" OPEN_FORMATS "drawingml/2006/main\">", r = HEAD "<Relationships xmlns=\"" OPEN_FORMATS "package/2006/relationships\">", types;
    int k = 0;
    for (auto& g : tab.graphs) {
        const std::string id = n2(++k), number = n2(++chart);
        s += "<xdr:oneCellAnchor><xdr:from><xdr:col>" + n2(g.c) + "</xdr:col><xdr:colOff>0</xdr:colOff><xdr:row>" + n2(g.r) + "</xdr:row><xdr:rowOff>0</xdr:rowOff></xdr:from><xdr:ext cx=\"" + n2(g.w * EMU) + "\" cy=\"" + n2(g.h * EMU) + "\"/><xdr:graphicFrame macro=\"\"><xdr:nvGraphicFramePr><xdr:cNvPr id=\"" + n2(k + 1) + "\" name=\"Chart " + id + "\"/><xdr:cNvGraphicFramePr/></xdr:nvGraphicFramePr><xdr:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/></xdr:xfrm><a:graphic><a:graphicData uri=\"" OPEN_FORMATS "drawingml/2006/chart\"><c:chart xmlns:c=\"" OPEN_FORMATS "drawingml/2006/chart\"" IDS " r:id=\"rId" + id + "\"/></a:graphicData></a:graphic></xdr:graphicFrame><xdr:clientData/></xdr:oneCellAnchor>";
        r += "<Relationship Id=\"rId" + id + "\" Type=\"" OPEN_FORMATS "officeDocument/2006/relationships/chart\" Target=\"../charts/chart" + number + ".xml\"/>";
        types += "<Override PartName=\"/xl/charts/chart" + number + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.drawingml.chart+xml\"/>";
        z.add("xl/charts/chart" + number + ".xml", chartOf(b, t, g));
        Book::breathe();
    }
    z.add("xl/drawings/drawing" + n2(n) + ".xml", s + "</xdr:wsDr>");
    z.add("xl/drawings/_rels/drawing" + n2(n) + ".xml.rels", r + "</Relationships>");
    return types + "<Override PartName=\"/xl/drawings/drawing" + n2(n) + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.drawing+xml\"/>";
}

void readXlsx(const Unzip& z, Book& b, int t, const std::string& drawing) {
    std::string s;
    if (!z.get(drawing, s, XML_MOST)) return;
    struct Found { std::string id; int c, r, w, h; };
    std::vector<Found> found;
    {
        const B::Table& tab = b.tables[size_t(t)];
        Xml x(s);
        int at[2][4] = {}, which = 0, w = 0, h = 0;  // from and to: the column, how far over it, the row and how far down it
        bool ends = false;
        while (x.next() != Xml::END) {
            if (x.kind != Xml::OPEN) continue;
            const std::string_view n = local(x);
            if (n.size() > 6 && n.substr(n.size() - 6) == "Anchor") { memset(at, 0, sizeof at); w = h = 0; ends = false; }
            else if (n == "from") which = 0; else if (n == "to") { which = 1; ends = true; }
            else if (n == "col" || n == "colOff" || n == "row" || n == "rowOff") { const int k = n == "col" ? 0 : n == "colOff" ? 1 : n == "row" ? 2 : 3, v = whole(textOf(x)); at[which][k] = std::clamp(k & 1 ? v / EMU : v, 0, 20000); }
            else if (n == "ext" && x.has("cx") && !w) { w = int(strtod(x.at("cx").c_str(), nullptr) / EMU); h = int(strtod(x.at("cy").c_str(), nullptr) / EMU); }
            else if (n == "pic" || n == "sp" || n == "cxnSp") { lose(b, "pictures"); x.skip(); }
            else if (n == "Fallback") x.skip();
            else if (n == "chart") {
                if (ends) {
                    w = at[1][1] - at[0][1]; h = (at[1][2] - at[0][2]) * ROW + at[1][3] - at[0][3];
                    for (int c = at[0][0]; c < std::min(at[1][0], B::COLUMNS); c++) w += columnWide(tab, c);
                }
                found.push_back({x.at("r:id"), std::min(at[0][0], B::COLUMNS - 1), std::min(at[0][2], B::ROWS - 1), std::clamp(w, 60, 4000), std::clamp(h, 60, 4000)});
            }
        }
    }
    for (auto& f : found) {
        std::string c;
        G g;
        g.c = f.c; g.r = f.r; g.w = f.w; g.h = f.h;
        size_t n = 0;
        for (auto& k : b.tables) n += k.graphs.size();
        if (n >= B::GRAPHS || !z.get(follow(z, drawing, f.id), c, XML_MOST) || !readChart(c, b, g)) { lose(b, "some graphs"); continue; }
        b.tables[size_t(t)].graphs.push_back(std::move(g));
        Book::breathe();
    }
}

// ------------------------------------------------------------ OpenOffice's

namespace {
#define OASIS "urn:oasis:names:tc:opendocument:xmlns:"
#define NAMESPACES "xmlns:office=\"" OASIS "office:1.0\" xmlns:style=\"" OASIS "style:1.0\" xmlns:text=\"" OASIS "text:1.0\" xmlns:table=\"" OASIS "table:1.0\" xmlns:draw=\"" OASIS "drawing:1.0\" xmlns:fo=\"" OASIS "xsl-fo-compatible:1.0\" xmlns:svg=\"" OASIS "svg-compatible:1.0\" xmlns:chart=\"" OASIS "chart:1.0\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" xmlns:loext=\"urn:org:documentfoundation:names:experimental:office:xmlns:loext:1.0\" office:version=\"1.2\""
std::string cm(double dots) { char s[24]; snprintf(s, sizeof s, "%.3fcm", dots * 2.54 / 96); return s; }
std::string at(const std::string& place) { const std::string o = toOds("=" + place); return o.size() > 6 && o[4] == '[' ? safe(std::string_view(o).substr(5, o.size() - 6)) : ""; }       // without of:=[ and ]
std::string from(const std::string& place) {
    // One piece of it, if there are several.
    size_t e = 0;
    for (bool in = false; e < place.size() && (in || place[e] != ' '); e++) if (place[e] == '\'') in = !in;
    return place.empty() ? "" : fromOds("of:=[" + place.substr(0, e) + "]").substr(1);
}
}

std::string frame(const Book& b, int t, const G& g, int n) {
    const B::Table& tab = b.tables[size_t(t)];
    double x = 0;
    for (int c = 0; c < g.c; c++) { auto i = tab.widths.find(c); x += i == tab.widths.end() ? 85.34 : i->second * 0.7559; }          // as wide as they're made there
    return "<draw:frame draw:z-index=\"" + n2(n) + "\" draw:name=\"Graph " + n2(n) + "\" svg:x=\"" + cm(x) + "\" svg:y=\"" + cm(g.r * 17.07) + "\" svg:width=\"" + cm(g.w) + "\" svg:height=\"" + cm(g.h) + "\"><draw:object xlink:href=\"./Object " + n2(n) + "\" xlink:type=\"simple\" xlink:show=\"embed\" xlink:actuate=\"onLoad\"/></draw:frame>";
}

void writeOds(Zip& z, const Book& b, int t, const G& g, int n) {
    static const char* const CLASS[] = {"chart:bar", "chart:bar", "chart:line", "chart:area", "chart:circle", "chart:scatter"};
    const std::string yes = "\"true\"", label = g.numbers ? g.kind == G::PIE ? " chart:data-label-number=\"percentage\"" : " chart:data-label-number=\"value\"" : "";
    std::string s = HEAD "<office:document-content " NAMESPACES "><office:automatic-styles><style:style style:name=\"all\" style:family=\"chart\"><style:graphic-properties draw:stroke=\"none\" draw:fill=\"solid\" draw:fill-color=\"#ffffff\"/></style:style><style:style style:name=\"title\" style:family=\"chart\"><style:text-properties fo:font-size=\"13pt\" fo:font-weight=\"bold\"/></style:style><style:style style:name=\"turned\" style:family=\"chart\"><style:chart-properties style:rotation-angle=\"90\"/><style:text-properties fo:font-size=\"9pt\"/></style:style><style:style style:name=\"small\" style:family=\"chart\"><style:text-properties fo:font-size=\"9pt\"/></style:style><style:style style:name=\"plot\" style:family=\"chart\"><style:chart-properties chart:include-hidden-cells=\"false\" chart:treat-empty-cells=\"leave-gap\" chart:auto-position=\"true\"";
    if (g.kind == G::SIDEWAYS) s += " chart:vertical=" + yes;
    if (g.heap == G::PILED) s += " chart:stacked=" + yes; else if (g.heap == G::SHARES) s += " chart:percentage=" + yes;
    if (g.kind == G::POINTS) s += std::string(" chart:lines=\"") + (g.joined ? "true\"" : "false\"");
    if (g.kind == G::LINES || g.kind == G::POINTS) s += g.marks ? " chart:symbol-type=\"automatic\"" : " chart:symbol-type=\"none\"";
    s += "/></style:style><style:style style:name=\"axis\" style:family=\"chart\"><style:chart-properties chart:display-label=\"true\" chart:axis-label-position=\"outside-start\"/><style:text-properties fo:font-size=\"9pt\"/></style:style><style:style style:name=\"scale\" style:family=\"chart\"><style:chart-properties chart:display-label=\"true\" chart:axis-label-position=\"outside-start\"";
    if (g.least == g.least) s += " chart:minimum=\"" + exact(g.least) + "\"";
    if (g.most == g.most) s += " chart:maximum=\"" + exact(g.most) + "\"";
    s += "/><style:text-properties fo:font-size=\"9pt\"/></style:style><style:style style:name=\"grid\" style:family=\"chart\"><style:graphic-properties svg:stroke-color=\"#d9d9d9\"/></style:style>";
    for (size_t i = 0; i < g.series.size(); i++) {
        s += "<style:style style:name=\"s" + n2(int(i)) + "\" style:family=\"chart\"><style:chart-properties";
        static const char* const MARKS[] = {"circle", "square", "arrow-up", "diamond"};
        if (g.kind == G::LINES || g.kind == G::POINTS) s += g.marks ? std::string(" chart:symbol-type=\"named-symbol\" chart:symbol-width=\"0.2cm\" chart:symbol-height=\"0.2cm\" chart:symbol-name=\"") + MARKS[i % 4] + "\"" : " chart:symbol-type=\"none\"";
        s += label + "/>";
        const std::string c = "#" + hex(g.series[i].colour >= 0 ? g.series[i].colour : MINE[i % 8]);       // without one they'd all be the same there
        if (g.kind == G::POINTS && !g.joined) s += std::string("<style:graphic-properties draw:stroke=\"none\"") + " draw:fill-color=\"" + c + "\"/>";
        else s += "<style:graphic-properties" + (g.kind == G::LINES || g.kind == G::POINTS ? " draw:stroke=\"solid\" svg:stroke-width=\"0.08cm\" svg:stroke-color=\"" + c + "\"" : std::string(" draw:stroke=\"none\" draw:fill=\"solid\"")) + " draw:fill-color=\"" + c + "\"/>";
        s += "</style:style>";
    }
    s += "</office:automatic-styles><office:body><office:chart><chart:chart chart:class=\"" + std::string(CLASS[g.kind]) + "\" svg:width=\"" + cm(g.w) + "\" svg:height=\"" + cm(g.h) + "\" xlink:href=\"..\" xlink:type=\"simple\" chart:style-name=\"all\">";
    if (!g.title.empty()) s += "<chart:title chart:style-name=\"title\"><text:p>" + safe(g.title) + "</text:p></chart:title>";
    if (g.key) s += "<chart:legend chart:legend-position=\"end\" chart:style-name=\"small\"/>";
    s += "<chart:plot-area chart:style-name=\"plot\"><chart:axis chart:dimension=\"x\" chart:name=\"primary-x\" chart:style-name=\"axis\">";
    auto title = [&](const std::string& w, bool turned) { if (!w.empty()) s += std::string("<chart:title chart:style-name=\"") + (turned ? "turned" : "small") + "\"><text:p>" + safe(w) + "</text:p></chart:title>"; };
    title(g.along, g.kind == G::SIDEWAYS);
    if (g.kind != G::POINTS && !g.series.empty() && !g.series[0].labels.empty()) s += "<chart:categories table:cell-range-address=\"" + at(g.series[0].labels) + "\"/>";
    s += "</chart:axis><chart:axis chart:dimension=\"y\" chart:name=\"primary-y\" chart:style-name=\"scale\">";
    title(g.up, g.kind != G::SIDEWAYS);
    if (g.grid) s += "<chart:grid chart:style-name=\"grid\" chart:class=\"major\"/>";
    s += "</chart:axis>";
    int k = 0;
    for (auto& e : g.series) {
        B::Range r;
        s += "<chart:series chart:style-name=\"s" + n2(k++) + "\" chart:values-cell-range-address=\"" + at(e.values) + "\"";
        if (!e.name.empty()) s += b.range(t, e.name, r) ? " chart:label-cell-address=\"" + at(e.name) + "\"" : " loext:label-string=\"" + safe("\"" + e.name + "\"") + "\"";
        s += " chart:class=\"" + std::string(CLASS[g.kind]) + "\">";
        if (g.kind == G::POINTS && !e.labels.empty()) s += "<chart:domain table:cell-range-address=\"" + at(e.labels) + "\"/>";
        s += "<chart:data-point" + (b.range(t, e.values, r) ? " chart:repeated=\"" + n2(r.size()) + "\"" : std::string()) + "/></chart:series>";
    }
    s += "<chart:wall chart:style-name=\"all\"/></chart:plot-area></chart:chart></office:chart></office:body></office:document-content>";
    z.add("Object " + n2(n) + "/content.xml", s);
}

bool readOds(const std::string& content, Book& b, int t, G& g) {
    (void)t;
    struct Style { std::string name; bool vertical = false, piled = false, shares = false, lines = false, noMarks = false, marks = false, labels = false; double least = NAN, most = NAN; int32_t line = -1, fill = -1; };
    std::vector<Style> styles;
    const Style none;
    auto style = [&](const std::string& n) -> const Style& { for (auto& s : styles) if (s.name == n) return s; return none; };
    g.key = g.grid = false;
    bool any = false, up = false, axis = false, noMarks = false, marks = false;
    std::string categories, domain;
    Xml x(content);
    while (x.next() != Xml::END) {
        if (x.kind == Xml::CLOSE) { if (x.is("chart:axis")) axis = false; continue; }
        if (x.kind != Xml::OPEN) continue;
        auto yes = [&](const char* a) { return x.at(a) == "true"; };
        if (x.is("style:style")) { styles.push_back({}); styles.back().name = x.at("style:name"); }
        else if (x.is("style:chart-properties") && !styles.empty()) {
            Style& s = styles.back();
            s.vertical = yes("chart:vertical"); s.piled = yes("chart:stacked"); s.shares = yes("chart:percentage"); s.lines = yes("chart:lines");
            if (yes("chart:three-dimensional")) lose(b, "graphs' depth");
            if (yes("chart:logarithmic")) lose(b, "graphs' steps of ten");
            const std::string k = x.at("chart:symbol-type"), l = x.at("chart:data-label-number");
            s.noMarks = k == "none"; s.marks = !k.empty() && k != "none"; s.labels = !l.empty() && l != "none";
            if (x.has("chart:minimum")) s.least = strtod(x.at("chart:minimum").c_str(), nullptr);
            if (x.has("chart:maximum")) s.most = strtod(x.at("chart:maximum").c_str(), nullptr);
        } else if (x.is("style:graphic-properties") && !styles.empty()) {
            auto c = [&](const char* a) { const std::string v = x.at(a); return v.size() == 7 && v[0] == '#' ? colourOf(v.substr(1)) : -1; };
            styles.back().line = c("svg:stroke-color"); styles.back().fill = c("draw:fill-color");
        } else if (x.is("chart:chart")) {
            const std::string c = x.at("chart:class");
            any = true;
            if (c == "chart:bar") g.kind = G::UPRIGHT; else if (c == "chart:line") g.kind = G::LINES; else if (c == "chart:area") g.kind = G::AREAS; else if (c == "chart:circle") g.kind = G::PIE; else if (c == "chart:scatter") g.kind = G::POINTS;
            else { g.kind = c == "chart:ring" ? G::PIE : c == "chart:bubble" ? G::POINTS : G::LINES; lose(b, "some kinds of graph"); }
        } else if (x.is("chart:title")) {
            std::string v;
            for (int deep = 1; deep && x.next() != Xml::END;) { if (x.kind == Xml::OPEN) deep++; else if (x.kind == Xml::CLOSE) deep--; else if (deep > 1) Xml::plain(x.raw, v); }
            (axis ? up ? g.up : g.along : g.title) = Document::tidy(v);
        } else if (x.is("chart:legend")) g.key = true;
        else if (x.is("chart:plot-area")) { const Style& s = style(x.at("chart:style-name")); if (s.vertical && g.kind == G::UPRIGHT) g.kind = G::SIDEWAYS; g.heap = s.shares ? G::SHARES : s.piled ? G::PILED : G::APART; g.joined = g.kind == G::POINTS && s.lines; noMarks = s.noMarks; marks = s.marks; g.numbers = s.labels; }
        else if (x.is("chart:axis")) { axis = true; up = x.at("chart:dimension") == "y"; if (up) { if (x.at("chart:name") == "secondary-y") lose(b, "a second scale on graphs"); else { const Style& s = style(x.at("chart:style-name")); g.least = s.least; g.most = s.most; } } }
        else if (x.is("chart:grid")) { if (up && x.at("chart:class") != "minor") g.grid = true; }
        else if (x.is("chart:categories")) categories = from(x.at("table:cell-range-address"));
        else if (x.is("chart:regression-curve") || x.is("chart:error-indicator")) lose(b, x.is("chart:error-indicator") ? "graphs' error bars" : "graphs' trends");
        else if (x.is("chart:series")) {
            if (g.series.size() >= B::SERIES) { lose(b, "some of a graph"); x.skip(); continue; }
            B::Series e;
            e.values = from(x.at("chart:values-cell-range-address"));
            e.name = from(x.at("chart:label-cell-address"));
            if (std::string v = x.at("loext:label-string"); e.name.empty() && v.size() > 1) { if (v[0] == '"' && v.back() == '"') v = v.substr(1, v.size() - 2); e.name = Document::tidy(v); }
            const Style& s = style(x.at("chart:style-name"));
            e.colour = (g.kind == G::LINES || g.kind == G::POINTS) && s.line >= 0 ? s.line : s.fill;
            if (s.labels) g.numbers = true;
            noMarks |= s.noMarks; marks |= s.marks;
            if (!e.values.empty()) g.series.push_back(e); else x.skip();
        } else if (x.is("chart:domain")) { if (g.series.empty()) continue; std::string d = from(x.at("table:cell-range-address")); g.series.back().labels = d; if (domain.empty()) domain = d; }
    }
    if (noMarks && !marks && (g.kind != G::POINTS || g.joined)) g.marks = false;
    for (size_t i = 0; i < g.series.size(); i++) if (g.series[i].colour == MINE[i % 8]) g.series[i].colour = -1;
    for (auto& e : g.series) if (e.labels.empty()) e.labels = g.kind == G::POINTS ? domain : categories;
    return any && !g.series.empty();
}
}
