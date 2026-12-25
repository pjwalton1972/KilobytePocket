// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A web page as the server sends it (server/page.js says how it's marked up), set out in lines for the screen.
#pragma once
#include "ui.h"
#include <cstdint>
#include <string>
#include <vector>

struct Page {
    struct Box { uint16_t number; char kind; std::string value, hint; std::vector<std::string> options; };    // t c r s b
    struct Picture { int w, h; std::string alt; std::string dots; };                                          // two bits a dot, once it has come
    // Something on a line: words from the text, or a box, or a slice of a picture.
    struct Run { uint32_t at; uint16_t size; int16_t x, w; uint8_t font; bool bold; int16_t link, box, picture; };
    struct Line { uint32_t first; uint16_t runs, h; int16_t slice; char kind; };

    std::string title, url, body;
    uint32_t number = 0;
    std::vector<std::string> links;
    std::vector<Box> boxes;
    std::vector<Picture> pictures;
    std::vector<Run> runs;
    std::vector<Line> lines;

    static constexpr int LEFT = 12, RIGHT = ui::W - 22, SLICE = 20;
    bool parse(const std::string& s);                // false if it isn't one
    void setOut(int size);                           // 0 to 3, as for Notes
    void picture(size_t n, int w, int h, std::string dots);
    void draw(const Line& l, int y, int link, int box) const;            // the chosen ones are shown reversed
    static const Font& font(int f);
    static int boxWidth(const Box& b);
};
