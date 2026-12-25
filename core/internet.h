// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The internet, for a computer inside an emulator that can only send and receive IP packets. Each of its
// connections becomes one of ours, made with ordinary sockets, so it needs no special permission.
#pragma once
#include <cstdint>
#include <deque>
#include <list>
#include <memory>
#include <string>
#include <vector>

// Finds a name's address without making anyone wait.
class Lookup {
public:
    explicit Lookup(const std::string& name);
    bool done() const;
    uint32_t address() const;                        // 0 if there isn't one
private:
    struct Result;
    std::shared_ptr<Result> r;
};

// A socket on its way to somewhere, not made to wait. -1 if it can't be.
int startConnecting(uint32_t address, uint16_t port);
enum class Connecting { STILL, YES, NO };
Connecting connected(int fd);

class Internet {
public:
    static constexpr uint32_t GATEWAY = 0x0A000202, NAMES = 0x0A000203, GUEST = 0x0A00020F;    // 10.0.2.2, .3 and .15
    Internet() = default;
    ~Internet();
    Internet(const Internet&) = delete;
    Internet& operator=(const Internet&) = delete;

    void send(const uint8_t* packet, size_t size);   // from the computer
    void poll(uint64_t milliseconds);
    bool receive(std::vector<uint8_t>& packet);      // for the computer
    size_t waiting() const { return packets.size(); }
    size_t connections() const { return tcps.size(); }

private:
    struct Tcp {
        uint32_t me, there; uint16_t port, to; int fd;
        enum { CONNECTING, ANSWERED, OPEN } state;
        uint32_t next, first, sent, window;          // what's expected of it; the oldest not acknowledged; the next to send
        uint32_t offered;                            // the room it was last told about
        size_t most;
        std::deque<uint8_t> out, in;                 // for the computer, from "first"; and from it
        bool ended, finSent, itEnded, shut, tell, dead;
        uint64_t since, wait; int tries;
    };
    struct Udp { uint32_t me, there; uint16_t port, to; int fd; uint64_t used; };
    struct Question { uint32_t me, there; uint16_t port; std::vector<uint8_t> asked; Lookup lookup; };
    std::list<Tcp> tcps;
    std::list<Udp> udps;
    std::list<Question> questions;
    std::deque<std::vector<uint8_t>> packets;
    uint64_t now = 0;
    uint16_t id = 1;
    static constexpr size_t ROOM = 16384;

    void ip(int protocol, uint32_t from, uint32_t to, const std::vector<uint8_t>& body);
    void segment(Tcp& t, int flags, uint32_t seq, size_t offset, size_t size);
    void refuse(uint32_t me, uint32_t there, uint16_t port, uint16_t to, uint32_t seq, uint32_t ack, bool acked);
    void tcp(uint32_t me, uint32_t there, const uint8_t* p, size_t n);
    void udp(uint32_t me, uint32_t there, const uint8_t* p, size_t n);
    void reply(uint32_t me, uint32_t there, uint16_t port, uint16_t from, const uint8_t* p, size_t n);
    void answer(const Question& q);
    void work(Tcp& t);
};
