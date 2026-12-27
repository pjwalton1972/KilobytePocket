// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pascal, as Turbo Pascal 5.5 has it, made straight into ARM code in one go. What it makes can go anywhere in memory:
//
//   r9   the middle of its data: what has a value to begin with (and runtime.h's table, first of all) is above it, and the
//        variables, which start as nothing, are below
//   r11  the procedure's own frame: its variables below, and above it the old r11, where to go back to, the frame of the
//        procedure that it's in (if it's in one) and what it was given
//   r4 to r8 and r10 have what's being worked out, and every procedure leaves them as they were. r0 to r3 and r12 don't last.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pascal {
struct Program {
    std::vector<uint32_t> code;
    std::string data;                                // what goes above r9
    uint32_t below = 0;                              // how much is needed under it
    uint32_t entry = 0;                              // which word of the code to start at
    uint32_t stack = 65536;
    struct Move { uint32_t at; bool code; };
    std::vector<Move> moves;                         // words of the data to have where the code is, or r9, added to them
    std::vector<std::pair<std::string, int32_t>> known;              // where the units' own variables are, from r9
    struct Line { uint32_t at; uint16_t file, line; };
    std::vector<Line> lines;                         // where each line's code begins, for saying where something went wrong
    std::vector<std::string> files;
    std::shared_ptr<void> notes;                     // everything that the compiler knew, for look()
};
struct Mistake { std::string why, file; int line = 0, column = 0; size_t at = 0; };

// Gets a file that's been asked for by {$I} or by uses. False if it isn't there.
using Reader = bool (*)(void* who, const std::string& name, std::string& text);
// Something that's different if what a program asks for isn't what it was.
uint32_t version();
// False if there's a mistake in it.
bool compile(const std::string& name, const std::string& source, Program& p, Mistake& m, Reader read = nullptr, void* who = nullptr, bool careful = false);
// If it was compiled carefully, it says at each line that it's there: and this is what its variables are, with the program there, its
// procedure's frame there, and its data there. The procedure's own come first, and then the program's.
struct Place { uint32_t at, frame, data, low, high; };        // low and high: all of its memory
struct Seen { std::string name, value; bool own; };
std::vector<Seen> look(const Program& p, const Place& at, std::string& where);
}
