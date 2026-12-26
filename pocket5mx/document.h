// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A document for Words, and reading and writing it as Word does (.docx), as OpenOffice and LibreOffice do (.odt), or as plain text.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Document {
    enum Mark : uint8_t { BOLD = 1, SLOPE = 2, UNDER = 4, STRUCK = 8 };
    enum Kind : uint8_t { BODY, HEAD1, HEAD2, HEAD3, TITLE };
    enum Align : uint8_t { LEFT, CENTRE, RIGHT, BOTH };
    enum List : uint8_t { NONE, BULLET, NUMBER };
    struct Para {
        std::string text, marks;                     // UTF-8, where a new line is one inside the paragraph; and a byte of marks for each of its
        uint8_t kind = BODY, align = LEFT, list = NONE, level = 0;
        bool page = false;                           // it starts a new page
        bool operator==(const Para&) const = default;
    };
    static constexpr size_t MOST = 200000;           // bytes of text
    std::vector<Para> paras;                         // always at least one
    std::string lost;                                // what was in the file that can't be here: "pictures, tables"

    enum Type { DOCX, ODT, TXT, OTHER };
    static Type typeOf(const std::string& name);
    size_t size() const;
    // Why not, or nullptr if it's fine.
    const char* read(const std::string& file, Type type);
    std::string write(Type type, uint32_t when) const;
    static void (*breathe)();                        // called now and then while it's writing, which can take a moment
    static std::string tidy(const std::string& s);   // UTF-8 with nothing wrong in it, whatever it was
};
