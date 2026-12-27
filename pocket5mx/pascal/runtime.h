// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What a Pascal program has under it while it runs: its memory, files, screen and arithmetic.
#pragma once
#include "compiler.h"
#include "canvas.h"
#include "console.h"
#include <memory>

namespace pascal {
// What's outside it all. Names of files are like DOS's, with / between folders, from the top of the card.
struct Host {
    Console screen;
    std::unique_ptr<Canvas> canvas;                  // instead of that, if there's one
    struct Found { std::string name; uint32_t size = 0, when = 0; bool folder = false; };
    virtual ~Host() = default;
    virtual int key() = 0;                           // waits for one, as ReadKey has it: those that aren't letters are a 0 and then another. -1: it's to stop
    virtual bool pressed() = 0;                      // whether there's one waiting
    virtual void said(const char*, size_t) {}        // what's been written to the screen
    virtual void breathe() {}                        // called often
    virtual bool leaving() { return false; }
    virtual uint32_t thousandths() = 0;
    virtual void pause(uint32_t ms) = 0;
    virtual void sound(uint32_t hertz) = 0;
    struct Time { int year, month, day, weekday, hour, minute, second, hundredth; };
    virtual Time time() = 0;
    virtual bool read(const std::string& name, std::string& text) = 0;
    virtual bool write(const std::string& name, const std::string& text) = 0;
    virtual bool remove(const std::string& name) = 0;
    virtual bool rename(const std::string& name, const std::string& to) = 0;
    virtual bool folder(const std::string& name, bool make) = 0;          // or gets rid of it
    virtual bool list(const std::string& folder, std::vector<Found>& l) = 0;       // false if there's no such folder
    virtual uint32_t freeKB() { return 0; }
    // It's at that line, and was compiled carefully: for looking at. False if it's to stop altogether.
    virtual bool line(const Place& at) { (void)at; return true; }
    // Anything in the Pocket unit. a: what it was given, with the last first.
    virtual uint64_t pocket(uint32_t n, uint32_t* a) { (void)n; (void)a; return 0; }
};
struct Ending { bool left = false; int code = 0; std::string why, file; int line = 0; uint32_t at = 0; };        // left: it was stopped. why: what went wrong, if something did

// Runs it, in as much memory as this.
Ending run(const Program& p, const std::vector<std::string>& words, const std::string& folder, Host& h, uint32_t memory);
const char* meaning(int error);
}
