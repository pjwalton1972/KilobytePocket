// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Telnet: what's agreed, what's shown, and who echoes.
#include "../pocket5mx/telnet.h"
#include <cstdio>
#include <cstdlib>

static int bad = 0;
static std::string hex(const std::string& s) { std::string o; char b[8]; for (char c : s) { snprintf(b, sizeof b, c >= 32 && c < 127 ? "%c" : "<%d>", c >= 32 && c < 127 ? c : uint8_t(c)); o += b; } return o; }
static void is(const char* what, const std::string& got, const std::string& want) { if (got != want) { printf("%s: %s, not %s\n", what, hex(got).c_str(), hex(want).c_str()); bad++; } }
static std::string sent(Telnet& t) { std::string s; std::swap(s, t.out); return s; }
#define S(x) std::string(x, sizeof x - 1)

int main() {
    Telnet t;
    t.begin(80, 24, true);
    is("what it says first", sent(t), S("\xff\xfd\x03\xff\xfb\x18\xff\xfb\x1f"));
    is("nothing to show", t.feed(S("\xff\xfd\x18\xff\xfd\x1f\xff\xfb\x03\xff\xfb\x01\xff\xfd\x27\xff\xfb\x05")), "");
    is("agreeing", sent(t), S("\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0\xff\xfd\x01\xff\xfc\x27\xff\xfe\x05"));
    t.feed(S("\xff\xfb\x03\xff\xfb\x01\xff\xfd\x18"));
    is("not going on about it", sent(t), "");
    t.feed(S("\xff\xfa\x18\x01\xff\xf0"));
    is("what sort it is", sent(t), S("\xff\xfa\x18\x00xterm-256color\xff\xf0"));
    std::string shown = t.feed("log\xff");
    shown += t.feed(S("\xffin\r\0\r\n"));
    is("the text, in pieces", shown, "log\xffin\r\r\n");
    is("typing, that it echoes", t.type("a\r"), "");
    is("and what's sent", sent(t), S("a\r\0"));
    (void)t.type("\xff"); is("a 255", sent(t), "\xff\xff");
    t.resize(255, 24); is("another size", sent(t), S("\xff\xfa\x1f\x00\xff\xff\x00\x18\xff\xf0"));
    t.feed(S("\xff\xfc\x01")); is("no echo", sent(t), S("\xff\xfe\x01"));
    is("so it's shown here", t.type("hi\x7f\r"), "hi\b \b\r\n");

    t.begin(80, 24, false);
    is("somewhere else", sent(t), "");
    is("a line", t.type("HELO \u00a3x\x7f\x7f" "a"), "HELO \u00a3x\b \b\b \ba");
    is("isn't sent yet", sent(t), "");
    is("until it's finished", t.type("\r"), "\r\n");
    is("all of it", sent(t), "HELO a\r\n");
    is("arrows", t.type("\x1b[A") + sent(t), "");
    (void)t.type("ab"); (void)t.type("\x03"); is("Ctrl+C goes at once", sent(t), "ab\x03");
    (void)t.type("pa"); t.feed(S("\xff\xfb\x01")); is("what was half typed", sent(t), S("\xff\xfd\x01pa"));

    srand(4);
    for (int i = 0; i < 200000; i++) { std::string s; for (int k = rand() % 9; k--;) s += char(rand() % 3 ? 240 + rand() % 16 : rand() % 40); if (rand() % 3) t.feed(s); else (void)t.type(s); if (t.out.size() > 5000) t.out.clear(); if (rand() % 50 == 0) t.begin(80, 24, rand() & 1); }
    if (!bad) puts("telnet's fine");
    return bad;
}
