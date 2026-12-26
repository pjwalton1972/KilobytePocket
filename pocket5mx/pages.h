// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A document on paper: where everything goes on each page, to the letter, which is for seeing before it's printed and for a PDF.
#pragma once
#include "document.h"
#include <string_view>

namespace pages {
// What's on a page, a piece at a time. Everything's in 20ths of a point, from the top left of the paper.
struct Taker {
    struct Words { int x, y, size, wide, stretch; uint8_t face, style; int32_t colour; std::string_view text; };       // y: what they stand on. stretch: more for each space, in 2048ths
    virtual void words(const Words& w) = 0;
    virtual void box(int x, int y, int w, int h, int32_t colour) = 0;
    virtual void picture(const std::shared_ptr<const Document::Object>& o, int x, int y, int w, int h) = 0;
protected:
    ~Taker() = default;
};
struct Start { int p = 0; uint32_t i = 0; int row = 0; bool object = false; bool operator==(const Start&) const = default; };          // object: what's above the paragraph has been done
// One page, from there on. to may be nullptr. Where the next one starts, which is past the last paragraph when there isn't one.
Start lay(const Document& d, Start from, int number, int many, const std::string& date, Taker* to);
std::vector<Start> starts(const Document& d);        // of every page
// Anything that has pages.
struct Source {
    int w = 11906, h = 16838;                        // the paper, as it's turned
    virtual int count() const = 0;
    virtual void page(int i, Taker& to) const = 0;
protected:
    ~Source() = default;
};
std::string pdf(const Source& s, const std::string& title);
std::string pdf(const Document& d, const std::string& title, const std::string& date);
int wide(int face, int style, std::string_view words);                          // in 2048ths of its size
extern void (*breathe)();
}
