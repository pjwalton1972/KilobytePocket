// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What Words and Sheet start with: a list of the files there are, newest first, and a new one. And what names they get.
#pragma once
#include <string>
#include <vector>
class Fat;

struct FileKind { const char *end, *name; };         // ".docx", "Word"
struct FilePlace { std::string folder, name; };
struct FileUse { const char *title, *folder, *fresh; std::vector<FileKind> kinds; int go; std::string (*called)(const std::string& stem) = nullptr; const char* going = nullptr; };       // fresh: "New document". go: its own GO_. called: what to show, if it's not just the name, and then they're in order of that. going: what a file that says where one had got to ends in

enum class Chosen { OPEN, FRESH, LEAVE };
Chosen chooseFile(Fat& card, const FileUse& use, FilePlace& place, int& go, std::string& note);     // note: something to say about the last one
// A name that nothing in the folder has, from some words.
std::string freshName(Fat& card, const std::string& folder, std::string words, const std::string& end);
// Asks for a name and a kind. False for Esc.
bool askName(Fat& card, const FileUse& use, FilePlace& place);
