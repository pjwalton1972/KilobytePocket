// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Draws graphs, in four greys: what'd be colours elsewhere are patterns here.
#pragma once
#include "book.h"

namespace graph {
void draw(const Book& b, int t, const Book::Graph& g, int x, int y, int w, int h);
// The graph that someone probably wants of what's in there: which of it's names, and which way it goes. No series if there are no numbers.
// way: 0 to work it out, 1 for each column to be a line on it, 2 for each row.
Book::Graph guess(const Book& b, const Book::Range& r, int way = 0);
// The place that has everything a graph shows in it. False if they aren't all together.
bool whole(const Book& b, int t, const Book::Graph& g, Book::Range& to, bool& byRows);
extern const char* const KINDS[Book::Graph::KINDS];
void sample(int kind, int x, int y, int w, int h);   // what each kind looks like, very small
}
