// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The pretend WiFi modem: dialling a server, and PPP with a small computer of our own at the other end that
// sends a lot both ways, sometimes loses packets, and checks what arrives. Only talks to this machine. With a program named, it's
// Kilobyte Pocket Link's modem instead: modem SEED link/modem/try.
#include "../core/modem.h"
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using Bytes = std::vector<uint8_t>;
static void need(bool ok, const char* what) { if (!ok) { printf("wrong: %s\n", what); exit(1); } }
static uint8_t pattern(size_t i) { return uint8_t(i * 7 + (i >> 8) * 13 + (i >> 16)); }

struct Server {
    int fd; uint16_t port;
    explicit Server(uint32_t on, std::function<void(int)> f) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(on);
        need(!bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) && !listen(fd, 5), "a server to test with");
        socklen_t n = sizeof a; getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n); port = ntohs(a.sin_port);
        std::thread([this, f] { for (int c; (c = accept(fd, nullptr, nullptr)) >= 0;) { f(c); close(c); } }).detach();
    }
};

// Link's, in a program of its own.
struct Links : SerialPlug {
    FILE *to, *from; Bytes had; size_t at = 0; bool there = false;
    explicit Links(const char* program) {
        int a[2], b[2]; need(!pipe(a) && !pipe(b), "pipes");
        if (!fork()) { dup2(a[0], 0); dup2(b[1], 1); for (int f : {a[0], a[1], b[0], b[1]}) close(f); execl(program, program, nullptr); _exit(1); }
        close(a[0]); close(b[1]); to = fdopen(a[1], "w"); from = fdopen(b[0], "r");
    }
    void frame(uint64_t t) override {
        uint32_t n;
        fputc('F', to); fwrite(&t, 8, 1, to); fflush(to);
        const int c = fgetc(from); need(c >= 0 && fread(&n, 4, 1, from) == 1, "the program");
        there = c; had.erase(had.begin(), had.begin() + long(at)); at = 0;
        const size_t was = had.size(); had.resize(was + n); need(fread(had.data() + was, 1, n, from) == n, "the program");
    }
    void take(uint8_t b) override { fputc('B', to); fputc(b, to); }
    bool ready() const override { return at < had.size(); }
    uint8_t give() override { return had[at++]; }
    int lines() const override { return there ? DCD : 0; }
    void setLines(bool dtr, bool) override { if (!dtr) { fputc('H', to); fputc('H', to); } }
};

static uint64_t ms = 0;
static std::unique_ptr<SerialPlug> plug;
static bool carrier() { return plug->lines() & SerialPlug::DCD; }
static Bytes got;
static void frame(int times = 1) {
    while (times--) {
        ms += 17; plug->frame(ms);
        for (int i = 0; i < 192 && plug->ready(); i++) got.push_back(plug->give());
        std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
}
static void say(const std::string& s) { for (char c : s) plug->take(uint8_t(c)); }
static bool hears(const std::string& s, int frames = 600) {
    while (frames--) { frame(); if (std::string(got.begin(), got.end()).find(s) != std::string::npos) { got.clear(); return true; } }
    printf("it said \"%s\"\n", std::string(got.begin(), got.end()).c_str());
    return false;
}

// ------------------------------------------------------------ the other end of PPP

static uint16_t crc(const Bytes& b) { uint16_t c = 0xFFFF; for (uint8_t x : b) { c ^= x; for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1); } return c; }
static void ppp(int protocol, const Bytes& body) {
    Bytes b{0xFF, 3, uint8_t(protocol >> 8), uint8_t(protocol)};
    b.insert(b.end(), body.begin(), body.end());
    const uint16_t c = uint16_t(~crc(b)); b.push_back(uint8_t(c)); b.push_back(uint8_t(c >> 8));
    plug->take(0x7E);
    for (uint8_t x : b) { if (x == 0x7E || x == 0x7D || x < 32) { plug->take(0x7D); x ^= 0x20; } plug->take(x); }
    plug->take(0x7E);
}
static bool packet(int& protocol, Bytes& body) {
    for (;;) {
        size_t a = 0; while (a < got.size() && got[a] == 0x7E) a++;
        size_t z = a; while (z < got.size() && got[z] != 0x7E) z++;
        if (z == got.size()) { frame(); return false; }
        Bytes b; for (size_t i = a; i < z; i++) b.push_back(got[i] == 0x7D && i + 1 < z ? uint8_t(got[++i] ^ 0x20) : got[i]);
        got.erase(got.begin(), got.begin() + long(z));
        if (b.size() < 6) continue;
        need(crc(b) == 0xF0B8, "a frame's check");
        protocol = b[2] << 8 | b[3];
        body.assign(b.begin() + 4, b.end() - 2);
        return true;
    }
}
static uint32_t me = 0;
static void put16(Bytes& b, uint32_t v) { b.push_back(uint8_t(v >> 8)); b.push_back(uint8_t(v)); }
static void put32(Bytes& b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xFFFF); }
static uint32_t get32(const uint8_t* p) { return uint32_t(p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]); }
static uint16_t sum(const Bytes& b, uint32_t s = 0) { for (size_t i = 0; i < b.size(); i++) s += i & 1 ? b[i] : uint32_t(b[i]) << 8; while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return uint16_t(~s); }
static void ip(int protocol, uint32_t to, const Bytes& body) {
    Bytes b{0x45, 0}; put16(b, uint32_t(20 + body.size())); put32(b, 0); b.push_back(64); b.push_back(uint8_t(protocol)); put16(b, 0); put32(b, me); put32(b, to);
    const uint16_t c = sum(b); b[10] = uint8_t(c >> 8); b[11] = uint8_t(c);
    b.insert(b.end(), body.begin(), body.end());
    ppp(0x21, b);
}
// The next IP packet, answering whatever else comes.
static bool receive(Bytes& body, uint32_t& from) {
    int protocol; Bytes p;
    if (!packet(protocol, p)) return false;
    if (protocol != 0x21) return false;
    need(p.size() >= 20 && sum(Bytes(p.begin(), p.begin() + 20)) == 0, "an IP header's sum");
    from = get32(&p[12]);
    body.assign(p.begin() + 20, p.end());
    const uint32_t extra = (from >> 16) + (from & 0xFFFF) + (me >> 16) + (me & 0xFFFF) + p[9] + uint32_t(body.size());
    if (p[9] != 1) need(sum(body, extra) == 0, "a packet's sum");
    return true;
}

// Sends "out" bytes to a server that sends the same back, losing some of what goes each way.
static void exchange(uint32_t there, uint16_t port, uint16_t mine, size_t total, int lose) {
    uint32_t seq = 1000, una = 1000, ack = 0, window = 0; size_t had = 0; bool open = false, finSent = false, finHad = false;
    uint64_t at = ms;
    auto send = [&](int flags, uint32_t s, const Bytes& data) {
        Bytes b; put16(b, mine); put16(b, port); put32(b, s); put32(b, ack); b.push_back(flags & 2 ? 0x60 : 0x50); b.push_back(uint8_t(flags)); put16(b, 8000); put32(b, 0);
        if (flags & 2) { put16(b, 0x0204); put16(b, 1000); }
        b.insert(b.end(), data.begin(), data.end());
        if (!lose || rand() % lose) ip(6, there, b);       // the sum isn't looked at: PPP has one
    };
    send(2, seq, {});
    for (int idle = 0; !(finHad && una == 1001 + total + 1);) {
        Bytes b; uint32_t from;
        if (receive(b, from)) {
            idle = 0;
            if (from != there || b.size() < 20 || (lose && rand() % lose == 0)) continue;
            const uint32_t s = get32(&b[4]), a = get32(&b[8]); const int flags = b[13];
            need(!(flags & 4), "a connection that was refused");
            window = uint32_t(b[14] << 8 | b[15]);
            if (flags & 2) { if (!open) { open = true; ack = s + 1; seq = una = a; } send(16, seq, {}); continue; }
            if (a - una <= seq - una && a != una) { una = a; at = ms; }
            const Bytes data(b.begin() + (b[12] >> 4) * 4, b.end());
            if (s == ack) {
                for (size_t i = 0; i < data.size(); i++) need(data[i] == pattern(had + i), "what came back");
                had += data.size(); ack += uint32_t(data.size());
                if (flags & 1) { ack++; finHad = true; }
            }
            if (!data.empty() || flags & 1) send(16, seq, {});
        } else if (++idle > 60000) { printf("%zu of %zu came back\n", had, total); need(false, "it stopped"); }
        if (ms - at > 1200) { at = ms; if (!open) send(2, seq, {}); else { seq = una; finSent = false; } }
        if (!open) continue;
        while (seq - 1001 < total && seq - una + 1000 <= window) {
            Bytes d; for (size_t i = seq - 1001; i < total && d.size() < 1000; i++) d.push_back(pattern(i));
            const uint32_t s = seq; seq += uint32_t(d.size()); send(16, s, d);
        }
        if (!finSent && seq == 1001 + total) { send(17, seq++, {}); finSent = true; }
    }
    need(had == total, "how much came back");
    printf("%zu bytes there and back%s\n", total, lose ? ", losing some" : "");
}

int main(int argc, char** argv) {
    if (argc > 2) plug = std::make_unique<Links>(argv[2]); else plug = std::make_unique<WifiModem>();
    // Servers on this machine. PPP mustn't reach its 127.0.0.1, so that part needs another address of its own.
    Server hello(INADDR_LOOPBACK, [](int c) { (void)!write(c, "Hello\r\n", 7); char b[100]; ssize_t n; while ((n = read(c, b, 100)) > 0) { if (b[0] == '!') return; (void)!write(c, b, size_t(n)); } });
    Server echo(INADDR_ANY, [](int c) { char b[5000]; ssize_t n; while ((n = read(c, b, sizeof b)) > 0) for (ssize_t k = 0, w; k < n; k += w) if ((w = write(c, b + k, size_t(n - k))) <= 0) return; });
    plug->setLines(true, true);
    say("\x16\x10hello\rA\r"); frame(5); need(got.empty(), "keeping quiet"); say("AT\r"); need(hears("OK\r\n"), "AT");
    say("at e0 &c1&d2 x4\r"); need(hears("OK"), "settings");
    say("AT%%%\r"); need(hears("OK"), "odd ones");
    say("ATJ\r"); need(hears("ERROR"), "ones it doesn't know");
    say("ATDTlocalhost:" + std::to_string(hello.port) + "\r");
    need(hears("CONNECT 115200\r\nHello\r\n"), "dialling"); need(plug->lines() & SerialPlug::DCD, "its carrier");
    say("abc"); need(hears("abc"), "talking");
    frame(80); say("+++"); frame(80); need(hears("OK"), "+++");
    say("ATO\r"); need(hears("CONNECT"), "going back"); say("def"); need(hears("def"), "talking again");
    say("!"); need(hears("NO CARRIER"), "being hung up on"); need(!(plug->lines() & SerialPlug::DCD), "no carrier");
    say("ATDTno-such-name.invalid:80\r"); need(hears("NO CARRIER", 6000), "nobody there");
    say("ATDT127.0.0.1:1\r"); need(hears("NO CARRIER"), "refused");
    say("ATDTlocalhost:" + std::to_string(hello.port) + "\r"); need(hears("Hello"), "dialling again");
    plug->setLines(false, true); frame(); need(!carrier(), "DTR hangs up"); plug->setLines(true, true); got.clear();

    say("ATDWT777\r"); need(hears("CONNECT 115200\r\n"), "777");
    // It asks for something we'd refuse, then settles; and wants to be told its address.
    ppp(0xC021, {1, 1, 0, 14, 2, 6, 0, 0, 0, 0, 13, 4, 1, 2});
    bool ours = false, its = false, name = false;
    Bytes wish{3, 6, 0, 0, 0, 0, 129, 6, 0, 0, 0, 0};
    for (int i = 0; i < 3000 && !(ours && its); i++) {
        int protocol; Bytes p;
        if (!packet(protocol, p)) continue;
        if (protocol == 0xC021 && p[0] == 4) { need(p.size() == 8 && p[4] == 13, "refusing only that"); ppp(0xC021, {1, 2, 0, 10, 2, 6, 0, 0, 0, 0}); }
        else if (p[0] == 1) { p[0] = 2; ppp(protocol, p); if (protocol == 0x8021) its = true; }
        else if (protocol == 0xC021 && p[0] == 2) { ppp(0xC023, {1, 9, 0, 8, 1, 'a', 1, 'b'}); Bytes r{1, 3, 0, 16}; r.insert(r.end(), wish.begin(), wish.end()); ppp(0x8021, r); }
        else if (protocol == 0xC023) { need(p[0] == 2 && p[1] == 9, "its password"); name = true; }
        else if (protocol == 0x8021 && p[0] == 3) { wish.assign(p.begin() + 4, p.end()); Bytes r{1, 4, 0, 16}; r.insert(r.end(), wish.begin(), wish.end()); ppp(0x8021, r); }
        else if (protocol == 0x8021 && p[0] == 2) { ours = true; me = get32(&p[6]); }
    }
    need(ours && its && name && me == Internet::GUEST, "settling PPP");

    auto until = [&](auto f) { for (int i = 0; i < 20000; i++) { Bytes b; uint32_t from; if (receive(b, from) && f(b, from)) return true; } return false; };
    Bytes ping{8, 0, 0, 0, 0, 1, 0, 1, 'h', 'i'}; const uint16_t c = sum(ping); ping[2] = uint8_t(c >> 8); ping[3] = uint8_t(c);
    ip(1, Internet::GATEWAY, ping);
    need(until([&](const Bytes& b, uint32_t f) { return f == Internet::GATEWAY && b[0] == 0 && b[8] == 'h' && sum(b) == 0; }), "a ping");
    Bytes q; put16(q, 5000); put16(q, 53); put16(q, 8 + 27); put16(q, 0);
    for (int v : {0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 9}) q.push_back(uint8_t(v));
    for (char x : std::string("localhost")) q.push_back(uint8_t(x));
    for (int v : {0, 0, 1, 0, 1}) q.push_back(uint8_t(v));
    ip(17, Internet::NAMES, q);
    need(until([&](const Bytes& b, uint32_t) { return b[8] == 0x12 && b[9] == 0x34 && get32(&b[b.size() - 4]) == INADDR_LOOPBACK; }), "looking up a name");

    // An address of this machine's that isn't 127.0.0.1, if it has one.
    const int s = socket(AF_INET, SOCK_DGRAM, 0); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(9); inet_pton(AF_INET, "192.0.2.77", &a.sin_addr);
    socklen_t n = sizeof a;
    if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || getsockname(s, reinterpret_cast<sockaddr*>(&a), &n)) { puts("no network here: the rest is skipped"); return 0; }
    const uint32_t there = ntohl(a.sin_addr.s_addr);
    srand(argc > 1 ? unsigned(atoi(argv[1])) : 1);
    exchange(there, echo.port, 2000, 0, 0);
    exchange(there, echo.port, 2001, 1, 0);
    exchange(there, echo.port, 2002, 300000, 0);
    exchange(there, echo.port, 2003, 60000, 25);
    ppp(0xC021, {5, 7, 0, 4}); need(hears("NO CARRIER"), "saying goodbye");
    // Rubbish, for a while.
    say("ATDT777\r");
    for (int i = 0; i < 300000; i++) { plug->take(uint8_t(rand() % 20 ? rand() : 0x7E)); if (i % 200 == 0) frame(); }
    plug->setLines(false, false); frame(); got.clear(); plug->setLines(true, true);
    say("CLIENT"); need(hears("CLIENTSERVER"), "a cable, as Windows thinks of it");
    ppp(0xC021, {1, 1, 0, 4}); frame(); need(carrier(), "a cable to the internet");
    puts("the modem works");
    return 0;
}
