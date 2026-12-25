// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "internet.h"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {
constexpr int FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16;
uint16_t get16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }
void put32(std::vector<uint8_t>& v, uint32_t x) { put16(v, x >> 16); put16(v, x & 0xFFFF); }
uint32_t sum(const uint8_t* p, size_t n, uint32_t s = 0) {
    for (size_t i = 0; i + 1 < n; i += 2) s += get16(p + i);
    if (n & 1) s += uint32_t(p[n - 1]) << 8;
    return s;
}
uint16_t fold(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return uint16_t(~s); }
uint32_t withAddresses(uint32_t from, uint32_t to, int protocol, const std::vector<uint8_t>& b) {
    return sum(b.data(), b.size()) + (from >> 16) + (from & 0xFFFF) + (to >> 16) + (to & 0xFFFF) + uint32_t(protocol) + uint32_t(b.size());
}
sockaddr_in where(uint32_t address, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(address); a.sin_port = htons(port);
    return a;
}
bool letGo(int fd) { const int f = fcntl(fd, F_GETFL); return f >= 0 && fcntl(fd, F_SETFL, f | O_NONBLOCK) == 0; }
// Not this device's own services, nor everyone's at once.
bool allowed(uint32_t a) { return a >> 24 != 0 && a >> 24 != 127 && a >> 28 < 14; }
bool later() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
}

struct Lookup::Result { std::atomic<bool> done{false}; uint32_t address = 0; };

Lookup::Lookup(const std::string& name) : r(std::make_shared<Result>()) {
    try {
        std::thread([r = r, name] {
            addrinfo want{}, *got = nullptr;
            want.ai_family = AF_INET; want.ai_socktype = SOCK_STREAM;
            if (!getaddrinfo(name.c_str(), nullptr, &want, &got) && got) {
                sockaddr_in a; memcpy(&a, got->ai_addr, sizeof a);
                r->address = ntohl(a.sin_addr.s_addr);
            }
            if (got) freeaddrinfo(got);
            r->done = true;
        }).detach();
    } catch (...) { r->done = true; }
}
bool Lookup::done() const { return r->done; }
uint32_t Lookup::address() const { return r->done ? r->address : 0; }

int startConnecting(uint32_t address, uint16_t port) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    const sockaddr_in a = where(address, port);
    if (letGo(fd) && (!connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) || errno == EINPROGRESS)) return fd;
    close(fd);
    return -1;
}

Connecting connected(int fd) {
    pollfd p{fd, POLLOUT, 0};
    if (::poll(&p, 1, 0) <= 0) return Connecting::STILL;
    int e = 0; socklen_t n = sizeof e;
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n) || e ? Connecting::NO : Connecting::YES;
}

Internet::~Internet() {
    for (auto& t : tcps) if (t.fd >= 0) close(t.fd);
    for (auto& u : udps) close(u.fd);
}

bool Internet::receive(std::vector<uint8_t>& p) {
    if (packets.empty()) return false;
    p = std::move(packets.front());
    packets.pop_front();
    return true;
}

void Internet::ip(int protocol, uint32_t from, uint32_t to, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> p{0x45, 0};
    put16(p, uint32_t(20 + body.size())); put16(p, id++); put16(p, 0x4000);
    p.push_back(64); p.push_back(uint8_t(protocol)); put16(p, 0);
    put32(p, from); put32(p, to);
    const uint16_t c = fold(sum(p.data(), 20));
    p[10] = uint8_t(c >> 8); p[11] = uint8_t(c);
    p.insert(p.end(), body.begin(), body.end());
    packets.push_back(std::move(p));
}

void Internet::send(const uint8_t* p, size_t size) {
    if (size < 20 || p[0] >> 4 != 4) return;
    const size_t head = size_t(p[0] & 15) * 4, all = get16(p + 2);
    if (head < 20 || all < head || all > size || (get16(p + 6) & 0x3FFF) || fold(sum(p, head))) return;     // and no pieces of packets
    const uint32_t me = get32(p + 12), there = get32(p + 16);
    const uint8_t* b = p + head;
    const size_t n = all - head;
    switch (p[9]) {
        case 1:                                      // a ping, which only goes as far as us
            if (n >= 8 && b[0] == 8 && (there == GATEWAY || there == NAMES)) {
                std::vector<uint8_t> r(b, b + n);
                r[0] = r[2] = r[3] = 0;
                const uint16_t c = fold(sum(r.data(), n));
                r[2] = uint8_t(c >> 8); r[3] = uint8_t(c);
                ip(1, there, me, r);
            }
            return;
        case 6: tcp(me, there, b, n); return;
        case 17: udp(me, there, b, n); return;
    }
}

// ------------------------------------------------------------ UDP, and names

void Internet::reply(uint32_t me, uint32_t there, uint16_t port, uint16_t from, const uint8_t* p, size_t n) {
    if (n > 1472) return;
    std::vector<uint8_t> b;
    put16(b, from); put16(b, port); put16(b, uint32_t(8 + n)); put16(b, 0);
    b.insert(b.end(), p, p + n);
    uint16_t c = fold(withAddresses(there, me, 17, b));
    if (!c) c = 0xFFFF;
    b[6] = uint8_t(c >> 8); b[7] = uint8_t(c);
    ip(17, there, me, b);
}

void Internet::udp(uint32_t me, uint32_t there, const uint8_t* p, size_t n) {
    if (n < 8 || get16(p + 4) < 8 || get16(p + 4) > n) return;
    const uint16_t port = get16(p), to = get16(p + 2);
    n = get16(p + 4) - 8u; p += 8;
    if (to == 53) {                                  // whoever it asks, this device answers
        if (n < 17 || get16(p + 4) != 1 || p[2] & 0x80 || questions.size() > 30) return;
        std::string name;
        size_t at = 12;
        while (at < n && p[at] && p[at] < 64 && at + p[at] < n) { if (!name.empty()) name += '.'; name.append(reinterpret_cast<const char*>(p + at + 1), p[at]); at += p[at] + 1u; }
        if (at + 5 > n || p[at] || name.empty() || name.size() > 253 || name.find('\0') != std::string::npos) return;
        for (const auto& q : questions) if (q.port == port && q.asked[0] == p[0] && q.asked[1] == p[1]) return;     // asked again
        questions.push_back({me, there, port, std::vector<uint8_t>(p, p + at + 5), Lookup(name)});
        return;
    }
    if (!allowed(there)) return;
    auto u = std::find_if(udps.begin(), udps.end(), [&](const Udp& x) { return x.me == me && x.there == there && x.port == port && x.to == to; });
    if (u == udps.end()) {
        if (udps.size() > 60) { close(udps.front().fd); udps.pop_front(); }
        const int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return;
        const sockaddr_in a = where(there, to);
        if (!letGo(fd) || connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a)) { close(fd); return; }
        u = udps.insert(udps.end(), {me, there, port, to, fd, now});
    }
    u->used = now;
    (void)!::send(u->fd, p, n, MSG_NOSIGNAL);
}

void Internet::answer(const Question& q) {
    std::vector<uint8_t> r = q.asked;
    const uint16_t type = get16(&r[r.size() - 4]);
    const uint32_t a = q.lookup.address();
    r[2] = uint8_t(0x80 | (r[2] & 1)); r[3] = uint8_t(0x80 | (a ? 0 : 3));
    r[6] = 0; r[7] = a && type == 1; r[8] = r[9] = r[10] = r[11] = 0;
    if (r[7]) { put16(r, 0xC00C); put16(r, 1); put16(r, 1); put32(r, 300); put16(r, 4); put32(r, a); }
    reply(q.me, q.there, q.port, 53, r.data(), r.size());
}

// ------------------------------------------------------------ TCP

void Internet::segment(Tcp& t, int flags, uint32_t seq, size_t offset, size_t size) {
    std::vector<uint8_t> b;
    put16(b, t.to); put16(b, t.port); put32(b, seq); put32(b, t.next);
    b.push_back(flags & SYN ? 0x60 : 0x50); b.push_back(uint8_t(flags));
    t.offered = uint32_t(ROOM - std::min(ROOM, t.in.size()));
    put16(b, t.offered); put16(b, 0); put16(b, 0);
    if (flags & SYN) { b.push_back(2); b.push_back(4); put16(b, 1460); }
    b.insert(b.end(), t.out.begin() + long(offset), t.out.begin() + long(offset + size));
    const uint16_t c = fold(withAddresses(t.there, t.me, 6, b));
    b[16] = uint8_t(c >> 8); b[17] = uint8_t(c);
    t.tell = false;
    ip(6, t.there, t.me, b);
}

void Internet::refuse(uint32_t me, uint32_t there, uint16_t port, uint16_t to, uint32_t seq, uint32_t ack, bool acked) {
    std::vector<uint8_t> b;
    put16(b, to); put16(b, port); put32(b, seq); put32(b, ack);
    b.push_back(0x50); b.push_back(uint8_t(RST | (acked ? ACK : 0)));
    put16(b, 0); put16(b, 0); put16(b, 0);
    const uint16_t c = fold(withAddresses(there, me, 6, b));
    b[16] = uint8_t(c >> 8); b[17] = uint8_t(c);
    ip(6, there, me, b);
}

void Internet::tcp(uint32_t me, uint32_t there, const uint8_t* p, size_t n) {
    if (n < 20) return;
    const uint16_t port = get16(p), to = get16(p + 2);
    uint32_t seq = get32(p + 4);
    const uint32_t ack = get32(p + 8);
    const size_t head = size_t(p[12] >> 4) * 4;
    int flags = p[13];
    const uint32_t window = get16(p + 14);
    if (head < 20 || head > n) return;
    const uint8_t* data = p + head;
    size_t size = n - head;
    auto found = std::find_if(tcps.begin(), tcps.end(), [&](const Tcp& x) { return x.me == me && x.there == there && x.port == port && x.to == to; });
    if (found == tcps.end()) {
        if (flags & RST) return;
        const uint32_t after = seq + uint32_t(size) + (flags & SYN ? 1 : 0) + (flags & FIN ? 1 : 0);
        const int fd = (flags & (SYN | ACK)) == SYN && allowed(there) && tcps.size() < 60 ? startConnecting(there, to) : -1;
        if (fd < 0) { if (flags & ACK) refuse(me, there, port, to, ack, 0, false); else refuse(me, there, port, to, 0, after, true); return; }
        Tcp t{};
        t.me = me; t.there = there; t.port = port; t.to = to; t.fd = fd; t.state = Tcp::CONNECTING;
        t.next = seq + 1; t.window = window; t.most = 536; t.since = now; t.wait = 3000;
        t.first = t.sent = uint32_t(now * 250 + id * 64007u);
        for (size_t i = 20; i < head && p[i];) {     // how much it can take at once
            if (p[i] == 1) { i++; continue; }
            if (i + 1 >= head || p[i + 1] < 2 || i + p[i + 1] > head) break;
            if (p[i] == 2 && p[i + 1] == 4) t.most = std::clamp<size_t>(get16(p + i + 2), 64, 1460);
            i += p[i + 1];
        }
        tcps.push_back(std::move(t));
        return;
    }
    Tcp& t = *found;
    if (flags & RST) { if (seq - t.next < ROOM || t.state == Tcp::CONNECTING) t.dead = true; return; }
    if (t.state == Tcp::CONNECTING) return;
    if (flags & SYN) { t.tell = true; if (t.state == Tcp::ANSWERED) segment(t, SYN | ACK, t.first, 0, 0); return; }
    if (!(flags & ACK)) return;

    // What it has had from us.
    uint32_t had = ack - t.first;
    // Perhaps more than "sent", if we thought some was lost and went back.
    const size_t could = t.state == Tcp::ANSWERED ? 1 : t.out.size() + (t.ended ? 1 : 0);
    if (had <= could) {
        t.window = window;
        if (had) {
            t.since = now; t.wait = 3000; t.tries = 0;
            if (had > t.sent - t.first) t.sent = ack;
            if (t.state == Tcp::OPEN && had > t.out.size()) t.finSent = true;
            t.first = ack;
            if (t.state == Tcp::ANSWERED) { t.state = Tcp::OPEN; had--; }
            t.out.erase(t.out.begin(), t.out.begin() + long(std::min<size_t>(had, t.out.size())));
        }
    }
    if (t.state != Tcp::OPEN) return;

    // What it's sending.
    if (size || (flags & FIN)) t.tell = true;
    if (const uint32_t old = t.next - seq; old && old <= size + (flags & FIN ? 1 : 0)) {
        const size_t skip = std::min<size_t>(old, size);
        data += skip; size -= skip; seq += uint32_t(skip);
        if (old > skip) return;
    }
    if (seq != t.next || t.itEnded) return;
    const size_t fits = std::min(size, ROOM - std::min(ROOM, t.in.size()));
    t.in.insert(t.in.end(), data, data + fits);
    t.next += uint32_t(fits);
    if ((flags & FIN) && fits == size) { t.next++; t.itEnded = true; }
}

void Internet::work(Tcp& t) {
    if (t.dead) return;
    if (t.state == Tcp::CONNECTING) {
        const Connecting c = connected(t.fd);
        if (c == Connecting::NO || (c == Connecting::STILL && now - t.since > 60000)) { refuse(t.me, t.there, t.port, t.to, 0, t.next, true); t.dead = true; return; }
        if (c == Connecting::STILL) return;
        t.state = Tcp::ANSWERED;
        t.since = now;
        segment(t, SYN | ACK, t.first, 0, 0);
        t.sent = t.first + 1;
        return;
    }
    if (t.state == Tcp::ANSWERED) {
        if (now - t.since < t.wait) return;
        if (++t.tries > 5) { t.dead = true; return; }
        t.since = now; t.wait *= 2;
        segment(t, SYN | ACK, t.first, 0, 0);
        return;
    }
    uint8_t b[2048];
    while (!t.in.empty()) {
        const size_t n = std::min(sizeof b, t.in.size());
        std::copy_n(t.in.begin(), n, b);
        const ssize_t k = ::send(t.fd, b, n, MSG_NOSIGNAL);
        if (k <= 0) { if (k < 0 && later()) break; t.dead = true; refuse(t.me, t.there, t.port, t.to, t.sent, t.next, true); return; }
        t.in.erase(t.in.begin(), t.in.begin() + k);
    }
    if (t.itEnded && t.in.empty() && !t.shut) { shutdown(t.fd, SHUT_WR); t.shut = true; }
    if (ROOM - t.in.size() >= t.offered + 4096 || (t.offered == 0 && t.in.empty())) t.tell = true;
    while (!t.ended && t.out.size() < ROOM) {
        const ssize_t k = recv(t.fd, b, sizeof b, 0);
        if (k > 0) { t.out.insert(t.out.end(), b, b + k); continue; }
        if (k < 0 && later()) break;
        if (k < 0) { t.dead = true; refuse(t.me, t.there, t.port, t.to, t.sent, t.next, true); return; }
        t.ended = true;
    }
    const uint32_t flying = t.sent - t.first;
    if (flying && now - t.since >= t.wait) {         // lost: from the oldest again
        if (++t.tries > 8) { t.dead = true; return; }
        t.sent = t.first; t.finSent = false; t.since = now; t.wait = std::min<uint64_t>(t.wait * 2, 60000);
    }
    while (packets.size() < 4) {
        const size_t at = t.sent - t.first;
        if (at >= t.out.size()) break;
        size_t room = t.window > at ? t.window - at : 0;
        if (!room) {                                 // it's full: try a byte now and then
            if (at || now - t.since < t.wait) break;
            room = 1; t.wait = std::min<uint64_t>(t.wait * 2, 60000);
        }
        const size_t n = std::min({room, t.most, t.out.size() - at});
        if (n < t.most && at && n < t.out.size() - at) break;       // not in crumbs
        if (!at) t.since = now;
        segment(t, ACK | (at + n == t.out.size() ? PSH : 0), t.sent, at, n);
        t.sent += uint32_t(n);
    }
    if (t.ended && !t.finSent && t.sent - t.first == t.out.size()) {
        segment(t, FIN | ACK, t.sent, 0, 0);
        if (t.sent == t.first) t.since = now;
        t.sent++;
        t.finSent = true;
    }
    if (t.tell) segment(t, ACK, t.sent, 0, 0);
    if (t.finSent && t.first == t.sent && t.itEnded && t.in.empty()) t.dead = true;
}

void Internet::poll(uint64_t ms) {
    now = ms;
    for (auto q = questions.begin(); q != questions.end();) if (q->lookup.done()) { answer(*q); q = questions.erase(q); } else ++q;
    for (auto u = udps.begin(); u != udps.end();) {
        uint8_t b[2048];
        ssize_t n;
        for (int i = 0; i < 8 && (n = recv(u->fd, b, sizeof b, 0)) >= 0; i++) { u->used = now; reply(u->me, u->there, u->port, u->to, b, size_t(n)); }
        if (now - u->used > 60000 && now > u->used) { close(u->fd); u = udps.erase(u); } else ++u;
    }
    for (auto& t : tcps) work(t);
    for (auto t = tcps.begin(); t != tcps.end();) if (t->dead) { if (t->fd >= 0) close(t->fd); t = tcps.erase(t); } else ++t;
    if (tcps.size() > 1) tcps.splice(tcps.end(), tcps, tcps.begin());       // take turns
}
