// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Graphs in Sheet's files: Excel's drawings and charts, and OpenOffice's.
#pragma once
#include "book.h"
#include <string>

class Zip;
class Unzip;
namespace graphfile {
void lose(Book& b, const char* what);
// Excel's: the drawing that goes with table t, which is part number n, and the charts in it. Returns what [Content_Types].xml needs.
std::string writeXlsx(Zip& z, const Book& b, int t, int n, int& chart);
void readXlsx(const Unzip& z, Book& b, int t, const std::string& drawing);                // drawing: its name in there
// OpenOffice's: where it is on the page goes in content.xml, and the rest is in a folder of its own.
std::string frame(const Book& b, int t, const Book::Graph& g, int n);
void writeOds(Zip& z, const Book& b, int t, const Book::Graph& g, int n);
bool readOds(const std::string& content, Book& b, int t, Book::Graph& g);
// Where the file that a part's relation id leads to is. "" if it doesn't.
std::string follow(const Unzip& z, const std::string& part, const std::string& id);
// Places as OpenOffice has them.
std::string toOds(std::string_view formula);
std::string fromOds(std::string_view formula);
}
