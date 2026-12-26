// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A document for Words, and reading and writing it as Word does (.docx), as OpenOffice and LibreOffice do (.odt), or as plain text.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Document {
    enum Mark : uint16_t { BOLD = 1, SLOPE = 2, UNDER = 4, STRUCK = 8, RAISED = 16, LOWERED = 32, MARKS = 63 };
    enum Kind : uint8_t { BODY, HEAD1, HEAD2, HEAD3, TITLE, OWN };                  // the styles there always are. From OWN on they're the document's
    enum Align : uint8_t { LEFT, CENTRE, RIGHT, BOTH };
    enum List : uint8_t { NONE, BULLET, NUMBER };
    static constexpr int16_t UNSET = INT16_MIN;
    static constexpr int32_t SAME = -1, AUTO = -2;   // colours: the style's, and black on nothing

    struct Ink {                                     // what letters look like, apart from their marks
        uint8_t font = 0;                            // in fonts. 0: the style's
        uint16_t size = 0;                           // in half points. 0: the style's
        int32_t colour = SAME, behind = SAME;
        uint8_t link = 0;                            // in links
        bool operator==(const Ink&) const = default;
    };
    struct Tab { int16_t at = 0; uint8_t way = LEFT; char leader = 0; bool operator==(const Tab&) const = default; };          // BOTH: lines up decimal points
    struct Side { uint8_t line = 0, size = 0, space = 0; int32_t colour = AUTO; bool operator==(const Side&) const = default; };          // no, plain, double, dots, dashes; in 8ths of a point; in points
    struct Border { Side side[4]; bool operator==(const Border&) const = default; };             // top, left, bottom, right
    struct Shape {                                   // what paragraphs do. Sizes are in 20ths of a point
        int16_t left = UNSET, right = UNSET, first = UNSET, before = UNSET, after = UNSET, line = UNSET;
        uint8_t rule = 0;                            // line's in 240ths of a line (0), exactly this (1), or at least this (2)
        uint8_t align = 255;
        uint8_t tabs = 0, border = 0;                // in tabs and borders. 0: the style's
        uint8_t keep = 0;                            // 1: with the next, 2: together
        int32_t shade = SAME;
        bool operator==(const Shape&) const = default;
    };
    struct Looks { uint8_t on = 0, off = 0; Ink ink; Shape shape; bool operator==(const Looks&) const = default; };
    struct Style {
        std::string name;
        uint8_t based = 0, outline = 0;              // outline: 1 for a heading at the top
        Looks own, all;                              // all: with what it's based on
        bool operator==(const Style& s) const { return name == s.name && based == s.based && outline == s.outline && own == s.own; }
    };
    struct Object;
    struct Para {
        std::string text;                            // UTF-8, where a new line is one inside the paragraph
        std::u16string marks;                        // for each byte of it: its marks, which change what the style has, and above those which of inks
        uint8_t kind = BODY, list = NONE, level = 0;
        bool page = false;                           // it starts a new page
        Shape own;
        std::shared_ptr<const Object> object;        // a table or a picture just above it. It's never changed, only swapped for another
        bool operator==(const Para&) const = default;
    };
    struct Cell {
        std::vector<Para> paras;                     // always at least one
        uint8_t span = 1;                            // how many columns
        bool joined = false;                         // it's more of the one above
        int32_t shade = AUTO;
    };
    struct Table { std::vector<uint16_t> widths; std::vector<std::vector<Cell>> rows; bool lines = true; };           // widths: in 20ths of a point
    struct Picture { std::string data, kind; int w = 0, h = 0; };                    // the file as it came, and "png" or the like; 20ths of a point
    struct Object { Table table; Picture picture; bool isTable() const { return !table.rows.empty(); } };
    // In the words at the top and bottom of pages, these are the page's number, how many there are, and the date.
    static constexpr char32_t PAGE = 0xE000, PAGES = 0xE001, DATE = 0xE002;
    struct Page { int w = 11906, h = 16838, top = 1440, right = 1440, bottom = 1440, left = 1440; bool operator==(const Page&) const = default; };

    static constexpr size_t MOST = 200000;           // bytes of text
    static constexpr size_t STYLES = 80;
    std::vector<Para> paras;                         // always at least one
    std::vector<Style> styles;
    std::vector<Ink> inks;                           // the first's the style's own
    std::vector<std::string> fonts;                  // so are the first of these three
    std::vector<std::vector<Tab>> tabs;
    std::vector<Border> borders;
    std::vector<std::string> links;                  // and of these
    std::vector<Para> header, footer;                // none, if there isn't one
    Page page;
    std::string lost;                                // what was in the file that can't be here: "pictures, tables"

    Document() { plain(); }
    void plain();                                    // no paragraphs, and the usual styles
    void settle();                                   // after the styles have changed
    uint8_t addFont(const std::string& name);
    uint8_t addTabs(const std::vector<Tab>& t);
    uint8_t addBorder(const Border& b);
    uint8_t addLink(const std::string& to);
    uint16_t addInk(const Ink& i);                   // ready to go with marks
    const Ink& inkOf(uint16_t mark) const { return inks[mark >> 6]; }
    Ink inkIn(int kind, uint16_t mark) const { return over(styles[size_t(kind)].all.ink, inkOf(mark)); }        // with nothing left to the style
    uint16_t marksIn(int kind, uint16_t mark) const { return uint16_t((mark ^ styles[size_t(kind)].all.on) & MARKS); }
    Shape shapeOf(const Para& p) const { return over(styles[p.kind].all.shape, p.own); }
    static Ink over(Ink a, const Ink& b);
    static Shape over(Shape a, const Shape& b);
    void adopt(const Document& from, Para& p);       // a paragraph of another's, made one for this

    enum Type { DOCX, ODT, TXT, OTHER };
    static Type typeOf(const std::string& name);
    size_t size() const;
    static size_t sizeOf(const std::vector<Para>& l);
    // Why not, or nullptr if it's fine.
    const char* read(const std::string& file, Type type);
    std::string write(Type type, uint32_t when) const;
    static void (*breathe)();                        // called now and then while it's writing, which can take a moment
    static std::string tidy(const std::string& s);   // UTF-8 with nothing wrong in it, whatever it was
};
