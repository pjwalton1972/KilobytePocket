// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A table on paper: as many pages as it needs, going down and then across, and its graphs after it.
#pragma once
#include "book.h"
#include "pages.h"

class SheetPages : public pages::Source {
public:
    // name: the file's. graphs: with those too.
    SheetPages(const Book& b, int t, std::string name, std::string date, bool graphs);
    int count() const override { return int(columns.size() * rows.size() + (pictures.size() + 1) / 2); }
    void page(int i, pages::Taker& to) const override;
private:
    const Book& b;
    const Book::Table& t;
    std::string name, date;
    struct Piece { int from, to; };                  // which columns or rows go on a page
    std::vector<Piece> columns, rows;
    std::vector<uint16_t> tall;                      // each row
    std::vector<std::shared_ptr<const Document::Object>> pictures;
    int scale = 1024;                                // in 1024ths
    int left, top, room;                             // how wide there is
    int wide(int c) const;
    int sized(int v) const { return int(int64_t(v) * scale / 1024); }
    void edge(const std::string& all, int y, int number, pages::Taker& to) const;
};
