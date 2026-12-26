// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The terminal's screen. screen: some things that it must get right, and rubbish. screen SIZE MS OUT.ppm KEYS COMMAND: runs
// one here, presses the keys, and draws what's there; and with OUT "-", prints its text.
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/screen.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace hw {
static uint8_t dots[LINE * HEIGHT + 64];
uint8_t* screen = dots;
void rest() {} bool tick() { return true; } uint32_t clock() { return 1; } uint32_t ticks() { return 0; }
void keys(uint8_t c[8]) { memset(c, 0, 8); } bool off(uint32_t) { return false; } void beep(uint32_t) {} bool charging() { return true; }
bool penDown() { return false; } bool pen(int&, int&) { return false; }
}
static int bad = 0;
static void is(const char* what, const char* in, const std::string& want, int size = 0) {
    Screen s; s.size(size); s.write(in);
    std::string t = s.text();
    while (t.size() > 1 && t[t.size() - 1] == '\n' && t[t.size() - 2] == '\n') t.pop_back();
    if (t != want + "\n") { printf("%s:\n%swanted:\n%s\n", what, t.c_str(), want.c_str()); bad++; }
}

int main(int argc, char** argv) {
    if (argc < 6) {
        is("words", "one\r\ntwo", "one\ntwo");
        is("going to", "\x1b[2;3Hx\x1b[Hy", "y\n  x");
        is("wrapping", (std::string(79, 'a') + "bc").c_str(), std::string(79, 'a') + "b\nc");
        is("not before it must", (std::string(80, 'a') + "\r\nb").c_str(), std::string(80, 'a') + "\nb");
        is("rubbing out", "hello\x1b[3D\x1b[K", "he");
        is("a region", "1\r\n2\r\n3\r\n4\x1b[2;3r\x1b[3;1H\n5\x1b[r", "1\n3\n5\n4");
        is("inserting lines", "1\r\n2\r\n3\x1b[2;1H\x1b[Lx", "1\nx\n2\n3");
        is("deleting letters", "abcdef\x1b[1;2H\x1b[2P", "adef");
        is("inserting letters", "abc\x1b[1;2H\x1b[2@", "a  bc");
        is("the other screen", "here\x1b[?1049h\x1b[Hthere\x1b[?1049l!", "here!");
        is("a title", "\x1b]0;title\x07ok\x1b]2;x\x1b\\!", "ok!");
        is("UTF-8", "caf\xc3\xa9 \xe2\x94\x80\xf0\x9f\x98\x80.", "caf\u00e9 \u2500\uFFFD .");
        is("lines as letters", "\x1b(0lqk\x1b(B", "\u250C\u2500\u2510");
        is("tabs", "a\tb", "a       b");
        is("reverse feed", "a\r\nb\x1b[H\x1bMc", "c\na\nb");
        Screen s; s.write("\x1b[5;7H\x1b[6n\x1b[c"); if (s.reply != "\x1b[5;7R\x1b[?6c") { puts("where it is"); bad++; }
        for (int i = 0; i < 100; i++) s.write("line " + std::to_string(i) + "\r\n");
        if (!s.look(20)) { puts("looking back"); bad++; }
        s.draw(true);
        srand(3);
        for (int i = 0; i < 30000; i++) {
            std::string r;
            static const char* const BITS[] = {"\x1b[", "\x1b", ";", "9999", "1", "\x1b[?1049h", "\x1b[?1049l", "\x1b[?6h", "\x1b[2;5r", "\n", "m", "H", "\xe4\xbd\xa0", "\x1b[38;5;", "\x1b]"};
            for (int k = rand() % 12; k--;) if (rand() % 3) r += BITS[rand() % 15]; else r += char(rand());
            s.write(r);
            if (i % 50 == 0) { if (i % 700 == 0) s.size(rand() % 4); s.look(rand() % 9 - 4); s.draw(true); }
        }
        for (int i = 0; i < 64; i++) if (hw::dots[hw::LINE * hw::HEIGHT + i]) { puts("it drew off the screen"); bad++; break; }
        if (!bad) puts("the terminal's right");
        return bad != 0;
    }
    Screen s; s.size(atoi(argv[1]));
    winsize w{}; w.ws_col = uint16_t(s.columns()); w.ws_row = uint16_t(s.rows());
    int fd;
    const pid_t p = forkpty(&fd, nullptr, nullptr, &w);
    if (!p) { setenv("TERM", "xterm", 1); setenv("LANG", "C.UTF-8", 1); execl("/bin/sh", "sh", "-c", argv[5], nullptr); _exit(1); }
    auto turn = [&](int ms) { for (int k = 0; k < ms / 10; k++) { pollfd q{fd, POLLIN, 0}; if (poll(&q, 1, 10) > 0) { char b[4096]; const ssize_t n = read(fd, b, sizeof b); if (n <= 0) return; s.write({b, size_t(n)}); if (!s.reply.empty()) { (void)!write(fd, s.reply.data(), s.reply.size()); s.reply.clear(); } } } };
    turn(atoi(argv[2]));
    for (const char* k = argv[4]; *k; k++) { char c = *k; if (c == '\\') { k++; c = *k == 'n' ? '\r' : *k == 'e' ? 27 : *k == 't' ? '\t' : *k == '^' ? char(*++k & 31) : *k; } (void)!write(fd, &c, 1); turn(60); }
    turn(300);
    if (!strcmp(argv[3], "-")) fputs(s.text().c_str(), stdout);
    else {
        s.draw(true);
        FILE* f = fopen(argv[3], "wb"); fprintf(f, "P6 640 240 255\n");
        static const uint8_t C[4][3] = {{0x99, 0xAA, 0x88}, {0x6B, 0x77, 0x60}, {0x3E, 0x46, 0x38}, {0x10, 0x14, 0x10}};
        for (int i = 0; i < 640 * 240; i++) fwrite(C[hw::dots[i / 4] >> (i & 3) * 2 & 3], 1, 3, f);
        fclose(f);
    }
    kill(p, 9);
}
