// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Adventure games. A Teller is whatever understands one kind of file, and a Stage is where it's told: the screen, the keys and the card.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace story {
enum Style { REVERSED = 1, STRONG = 2, SLOPING = 4, EVEN = 8 };       // EVEN: every letter's as wide as every other
// Keys that aren't letters, as Infocom numbered them.
enum Key { K_DELETE = 8, K_ENTER = 13, K_ESCAPE = 27, K_UP = 129, K_DOWN, K_LEFT, K_RIGHT, K_F1 };
// What asking for something can come to instead.
enum Came { LEFT = -1, TOOK_BACK = -2, TIME_UP = -3, ELSEWHERE = -4 };        // ELSEWHERE: the Teller's been told to resume from somewhere

class Stage {
public:
    virtual ~Stage() = default;
    virtual void print(uint32_t c) = 0;              // where it's up to, in the window that's in use. '\n' ends a line
    virtual void style(int s) = 0;
    virtual void status(const std::string& place, const std::string& rest) = 0;       // for games that have only that along the top
    // The window along the top, where words can be put anywhere.
    virtual void split(int) {}
    virtual void window(int) {}                      // 0: the story. 1: the top one
    virtual void cursor(int, int) {}                 // row and column, from 1
    virtual void where(int& row, int& column) { row = column = 1; }
    virtual void clear(int) {}                       // 0 or 1, or -1 for both with no top window, or -2 for both
    virtual void clearLine() {}
    virtual int columns() const { return 80; }
    virtual int rows() const { return 24; }

    // Both give a key, or one of Came. tenths: how long to wait before giving TIME_UP, or 0. text: what's there already, and then what's typed.
    virtual int line(std::string& text, size_t most, int tenths, const std::string& ends) = 0;           // ends: other keys that end it
    virtual int key(int tenths) = 0;
    virtual int pressed() { return 0; }              // a key that's been pressed already, or 0

    virtual bool save(const std::string&) { return false; }
    virtual bool restore(std::string&) { return false; }
    virtual bool part(int, std::string&) { return false; }       // another file of the same game: which, or 0 for the next
    virtual int whichPart() { return 1; }            // and which this one is
    // What's in the file that goes with it, with another ending, from there on: as much of n as there is. And a picture in greys, 0 being black, or none.
    virtual bool beside(const char*, uint32_t, uint32_t, std::string&, int = 0) { return false; }
    virtual void picture(int, int, std::vector<uint8_t>) {}
    virtual void beep(int) {}
    virtual void transcript(uint32_t) {}
    virtual bool leaving() { return false; }         // asked now and then while it's thinking
    virtual uint32_t chance() { return 1; }          // somewhere for luck to start from
};

class Teller {
public:
    virtual ~Teller() = default;
    virtual void tell() = 0;                         // until it ends, or it's being left
    virtual bool over() const = 0;                   // it ended
    // Where it is, whenever it's waiting for a line or a key, and going on from there: tell does the asking again.
    virtual std::string keep() const = 0;
    virtual bool resume(const std::string& s) = 0;
    virtual void afresh() = 0;
    virtual void paint() {}                          // a picture that's still to be done: the stage asks, once the words are up
    virtual bool typed() const { return true; }      // whether SAVE and RESTORE are the best way to, or keep and resume are
    virtual const char* wrong() const { return nullptr; }        // why it had to stop, if something's the matter with it
};
// Whichever understands it. nullptr if none does, and then why says so.
std::unique_ptr<Teller> open(std::string file, Stage& s, std::string& why);
std::unique_ptr<Teller> openZ(std::string file, Stage& s, std::string& why);
std::unique_ptr<Teller> openScott(const std::string& file, Stage& s, std::string& why);          // these two are nullptr, with nothing said, if it isn't theirs
std::unique_ptr<Teller> openLevel9(std::string file, Stage& s, bool anywhere);            // anywhere: it may be somewhere inside something else
std::unique_ptr<Teller> openMagnetic(std::string file, Stage& s);
}
