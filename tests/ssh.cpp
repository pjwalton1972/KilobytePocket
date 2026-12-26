// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tries the 5mx's SSH. With nothing said, just the arithmetic. ssh PORT USER -k: logs in with a test key (ssh key shows its
// public half); ssh PORT USER PASSWORD: with that. Then it checks what comes back, including lots, and after new keys.
#include "../pocket5mx/monocypher/monocypher-ed25519.h"
#include "../pocket5mx/random.h"
#include "../pocket5mx/ssh.h"
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

static void need(bool ok, const char* what) { if (!ok) { printf("wrong: %s\n", what); exit(1); } }
static std::string hex(const std::string& s) { std::string o; char b[3]; for (char c : s) { snprintf(b, 3, "%02x", uint8_t(c)); o += b; } return o; }

int main(int argc, char** argv) {
    need(hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 of nothing");
    need(hex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "SHA-256 of the standard's example");
    Sha256 m; for (int i = 0; i < 1000; i++) m.add(std::string(1000, 'a'));
    need(hex(m.done()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "SHA-256 of a million");
    uint8_t seed[32], key[64], pub[32];
    for (int i = 0; i < 32; i++) seed[i] = uint8_t(i * 7 + 1);
    crypto_ed25519_key_pair(key, pub, seed);
    if (argc == 2) { puts(Ssh::publicKey(key).c_str()); return 0; }
    need(!rnd::ready(), "it shouldn't trust its numbers yet");
    for (int i = 0; i < 70; i++) rnd::stir(uint32_t(i), uint32_t(getpid()), true);
    need(rnd::ready(), "now it should");
    uint8_t a[40], b[40]; rnd::bytes(a, 40); rnd::bytes(b, 40); need(memcmp(a, b, 40), "numbers that repeat");
    // Rubbish, for the sake of what a hostile server might say.
    for (int i = 0; i < 20000; i++) {
        Ssh s; s.begin("me", 80, 24);
        std::string j = "SSH-2.0-x\r\n";
        for (int k = 0; k < 200; k++) j += char(rand());
        if (i & 1) { j.replace(11, 6, std::string("\0\0\0\x54\x04", 5) + char(i % 7 == 0 ? 20 : i % 7 == 1 ? 31 : rand())); }
        s.feed(reinterpret_cast<const uint8_t*>(j.data()), j.size());
        s.accept(); s.answer("x"); s.type("y");
    }
    if (argc < 4) { puts("the arithmetic's right"); return 0; }

    const bool byKey = !strcmp(argv[3], "-k");
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(uint16_t(atoi(argv[1]))); to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    need(!connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to), "connecting");
    Ssh s;
    if (byKey) s.useKey(key);
    s.begin(argv[2], 80, 24);
    std::string screen, extra, closed; bool in = false, done = false, extraDone = false; int asked = 0;
    auto turn = [&](int ms) {
        while (!s.out.empty()) { const ssize_t n = send(fd, s.out.data(), s.out.size(), MSG_NOSIGNAL); if (n <= 0) break; s.out.erase(0, size_t(n)); }
        pollfd p{fd, POLLIN, 0};
        if (poll(&p, 1, ms) > 0) { uint8_t d[3000]; const ssize_t n = read(fd, d, size_t(1 + rand() % 3000)); if (n <= 0) { done = true; return; } s.feed(d, size_t(n)); }
        Ssh::Event e;
        while (s.take(e)) switch (e.kind) {
            case Ssh::Event::HOST: printf("host %s\n", Ssh::fingerprint(e.text).c_str()); s.accept(); break;
            case Ssh::Event::ASK: printf("ask \"%s\"%s\n", e.text.c_str(), e.secret ? " (secret)" : ""); need(!byKey, "it should have let the key in"); if (++asked > 1) { puts("refused"); exit(2); } s.answer(argv[3]); break;
            case Ssh::Event::IN: in = true; break;
            case Ssh::Event::DATA: screen += e.text; break;
            case Ssh::Event::EXTRA: extra = e.text; extraDone = true; break;
            case Ssh::Event::NOTE: printf("note %s\n", e.text.c_str()); break;
            case Ssh::Event::CLOSED: closed = e.text; done = true; break;
        }
    };
    auto until = [&](auto f, const char* what) { for (const time_t t = time(nullptr); time(nullptr) - t < 60 && !f() && !done;) turn(10); if (!f()) { printf("%s\n%s\n", closed.c_str(), screen.substr(screen.size() > 600 ? screen.size() - 600 : 0).c_str()); need(false, what); } };
    until([&] { return in; }, "logging in");
    s.type("export PS1='$ '; stty -echo; tty; stty size; echo $TERM\n");
    until([&] { return screen.find("24 80\r\nxterm") != std::string::npos; }, "a terminal of the right size");
    s.resize(58, 12);
    s.type("sleep 0.2; stty size\n");
    until([&] { return screen.find("12 58") != std::string::npos; }, "changing its size");
    s.run("echo on the side; exit 3");
    until([&] { return extraDone; }, "a command on the side"); need(extra == "on the side\n", "what it said");
    // Several megabytes, with the keys changing on the way if the server's set to.
    screen.clear();
    s.type("seq 1 400000; echo fi''nished\n");
    until([&] { return screen.find("finished") != std::string::npos; }, "lots of output");
    size_t at = screen.find("1\r\n2\r\n");
    need(at != std::string::npos, "where it starts");
    for (int i = 1; i <= 400000; i++) { const std::string w = std::to_string(i) + "\r\n"; need(!screen.compare(at, w.size(), w), "a line of it"); at += w.size(); }
    screen.clear();
    std::string big; for (int i = 0; i < 3000; i++) big += "line " + std::to_string(i) + " of what is typed\n";
    s.type("wc -c; echo co''unted\n"); s.type(big); s.type(std::string(1, 4));
    until([&] { return screen.find("counted") != std::string::npos; }, "sending a lot"); need(screen.find(std::to_string(big.size())) != std::string::npos, "how much arrived");
    s.type("exit\n");
    until([&] { return done; }, "leaving"); need(closed.empty(), "how it ended");
    puts("SSH works");
}
