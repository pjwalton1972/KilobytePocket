// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "link.h"
#include "hardware.h"
#include <cstring>

// ------------------------------------------------------------ unpacking

uint32_t crc32(const uint8_t* p, size_t n) {
    static uint32_t table[256];
    if (!table[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1; table[i] = c; }
    uint32_t c = ~0u;
    while (n--) c = c >> 8 ^ table[(c ^ *p++) & 255];
    return ~c;
}

namespace {
struct Bits {
    const uint8_t *p, *end;
    uint32_t hold = 0; int have = 0; bool bad = false;
    uint32_t take(int n) {
        while (have < n) { if (p == end) { bad = true; return 0; } hold |= uint32_t(*p++) << have; have += 8; }
        const uint32_t v = hold & ((1u << n) - 1);
        hold >>= n; have -= n;
        return v;
    }
};
struct Codes {
    uint16_t count[16], symbol[288];
    bool make(const uint8_t* length, int n) {
        memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++) count[length[i]]++;
        count[0] = 0;
        int left = 1;
        for (int i = 1; i < 16; i++) { left = left * 2 - count[i]; if (left < 0) return false; }
        uint16_t at[16]; at[1] = 0;
        for (int i = 1; i < 15; i++) at[i + 1] = uint16_t(at[i] + count[i]);
        for (int i = 0; i < n; i++) if (length[i]) symbol[at[length[i]]++] = uint16_t(i);
        return true;
    }
    int read(Bits& b) const {
        int code = 0, first = 0, index = 0;
        for (int i = 1; i < 16; i++) {
            code |= int(b.take(1));
            if (b.bad) return -1;
            if (code - count[i] < first) return symbol[index + code - first];
            index += count[i]; first = (first + count[i]) << 1; code <<= 1;
        }
        return -1;
    }
};
}

bool inflate(const uint8_t* p, size_t n, uint8_t* out, size_t size) {
    static const uint16_t LENGTH[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t LENGTH_MORE[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t BACK[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t BACK_MORE[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static Codes letters, backs;
    Bits b{p, p + n};
    size_t at = 0;
    for (bool last = false; !last;) {
        last = b.take(1);
        const uint32_t kind = b.take(2);
        uint8_t lengths[320];
        if (kind == 0) {
            b.hold = 0; b.have = 0;
            if (b.end - b.p < 4) return false;
            const size_t k = size_t(b.p[0] | b.p[1] << 8);
            if (k != size_t(~(b.p[2] | b.p[3] << 8) & 0xFFFF) || size_t(b.end - b.p) < k + 4 || k > size - at) return false;
            memcpy(out + at, b.p + 4, k);
            b.p += k + 4; at += k;
            continue;
        }
        if (kind == 1) {
            memset(lengths, 8, 144); memset(lengths + 144, 9, 112); memset(lengths + 256, 7, 24); memset(lengths + 280, 8, 8);
            letters.make(lengths, 288);
            memset(lengths, 5, 30);
            backs.make(lengths, 30);
        } else if (kind == 2) {
            static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int a = int(b.take(5)) + 257, c = int(b.take(5)) + 1, d = int(b.take(4)) + 4;
            if (a > 286 || c > 30) return false;
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < d; i++) lengths[ORDER[i]] = uint8_t(b.take(3));
            if (!letters.make(lengths, 19)) return false;
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < a + c;) {
                const int s = letters.read(b);
                if (s < 0) return false;
                if (s < 16) { lengths[i++] = uint8_t(s); continue; }
                if (s == 16 && !i) return false;
                const uint8_t v = s == 16 ? lengths[i - 1] : 0;
                int times = s == 16 ? 3 + int(b.take(2)) : s == 17 ? 3 + int(b.take(3)) : 11 + int(b.take(7));
                if (i + times > a + c) return false;
                while (times--) lengths[i++] = v;
            }
            uint8_t rest[30];
            memcpy(rest, lengths + a, size_t(c));
            if (!letters.make(lengths, a) || !backs.make(rest, c)) return false;
        } else return false;
        for (;;) {
            const int s = letters.read(b);
            if (s < 0 || b.bad) return false;
            if (s == 256) break;
            if (s < 256) { if (at == size) return false; out[at++] = uint8_t(s); continue; }
            if (s > 285) return false;
            const size_t k = LENGTH[s - 257] + b.take(LENGTH_MORE[s - 257]);
            const int d = backs.read(b);
            if (d < 0 || d > 29) return false;
            const size_t back = BACK[d] + b.take(BACK_MORE[d]);
            if (b.bad || back > at || k > size - at) return false;
            for (size_t i = 0; i < k; i++, at++) out[at] = out[at - back];
        }
    }
    return !b.bad && at == size;
}

bool unpack(const std::string& s, size_t at, size_t most, std::string& out) {
    if (s.size() < at + 8) return false;
    auto word = [&](size_t i) { uint32_t v = 0; for (size_t k = 0; k < 4; k++) v |= uint32_t(uint8_t(s[i + k])) << k * 8; return v; };
    const uint32_t size = word(at), check = word(at + 4);
    if (size > most) return false;
    out.resize(size);
    uint8_t* o = reinterpret_cast<uint8_t*>(out.data());
    return inflate(reinterpret_cast<const uint8_t*>(s.data()) + at + 8, s.size() - at - 8, o, size) && crc32(o, size) == check;
}

// ------------------------------------------------------------ calling

namespace {
constexpr uint32_t SECOND = hw::TIMER;
constexpr int SPEEDS_N = 6;
const uint32_t SLOWER[SPEEDS_N] = {1200, 9600, 38400, 57600, 19200, 2400};
constexpr size_t BIGGEST = 200000, FULL = 5;

uint16_t check(uint16_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1);
    return c;
}
bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
}

void Link::say(const char* s) { hw::serialWrite(reinterpret_cast<const uint8_t*>(s), uint32_t(strlen(s))); }
void Link::enter(State s) { state = s; asked = false; at = hw::ticks(); heard.clear(); }

void Link::trouble(const std::string& s) {
    messages.push_back({'E', s});
    want = false;
    if (state != ONLINE) close();
}

void Link::close() {
    if (state == ONLINE) { frame('X', 0, ""); }
    if (state != OFF) hw::serialOff();
    state = OFF;
    want = false;
}

void Link::ask(const std::string& to, const std::string& what) {
    messages.clear(); coming.clear(); held = false;
    request = what; server = to;
    if (server.find(':') == std::string::npos) server += ":7755";
    want = true; asked = false;
    next = 0;
    if (!++number) number = 1;
    if (state == ONLINE && server == called && hw::serialLive()) return;
    if (state == ONLINE) { frame('X', 0, ""); hw::serialOff(); }
    called = server;
    messages.push_back({'S', "Finding the WiFi modem"});
    hw::serialOn(115200);
    tries = 0; faster = false;
    enter(WAKING);
}

bool Link::take(Message& m) {
    if (messages.empty()) return false;
    m = std::move(messages.front());
    messages.erase(messages.begin());
    if (held && messages.size() < FULL) { held = false; frame('A', next, ""); }
    return true;
}

void Link::frame(char kind, uint16_t index, const std::string& data) {
    std::string b{kind, char(number), char(index & 0xFF), char(index >> 8)};
    b += data;
    uint16_t c = 0xFFFF;
    for (char x : b) c = check(c, uint8_t(x));
    c = uint16_t(~c);
    b += char(c & 0xFF); b += char(c >> 8);
    std::string o = "\x7E";
    for (char x : b) {
        const uint8_t v = uint8_t(x);
        if (v == 0x7E || v == 0x7D || v == 0x11 || v == 0x13 || v == 0xFF) { o += '\x7D'; o += char(v ^ 0x20); } else o += x;
    }
    o += '\x7E';
    hw::serialWrite(reinterpret_cast<const uint8_t*>(o.data()), uint32_t(o.size()));
}

// Asks for what's missing, though not over and over while more is on its way.
void Link::missed() {
    if (!want || !next || hw::ticks() - again < SECOND / 3) return;
    again = hw::ticks();
    frame('R', next, "");
}

void Link::piecesDone() {
    uint16_t c = 0xFFFF;
    for (uint8_t b : piece) c = check(c, b);
    if (piece.size() < 6 || c != 0xF0B8) { if (piece.size() > 5) missed(); return; }
    const uint8_t kind = piece[0];
    const uint16_t index = uint16_t(piece[2] | piece[3] << 8);
    if (piece[1] != number || !want) return;
    at = hw::ticks(); tries = 0;
    if (kind == 'H') return;
    if (index != next) { if (index > next) missed(); return; }
    next++;
    coming.append(reinterpret_cast<const char*>(piece.data()) + 4, piece.size() - 6);
    if (coming.size() > BIGGEST) { trouble("That's too much for a Psion"); return; }
    // If no one's taking them, it isn't told to send more.
    if (messages.size() >= FULL) held = true; else if (next % 4 == 0) frame('A', next, "");
    if (kind & 0x80) return;
    if (kind == 'D' || kind == 'E') want = false;
    if (!coming.empty() || kind == 'D') messages.push_back({char(kind), std::move(coming)});
    coming.clear();
}

void Link::hear(uint8_t b) {
    if (state != ONLINE) {
        if (b == '\r' || b == '\n' || (b >= 32 && b < 127)) heard += char(b);
        if (heard.size() > 400) heard.erase(0, 200);
        return;
    }
    if (b == 0x7E) { if (!piece.empty()) piecesDone(); piece.clear(); hidden = false; heard.clear(); return; }
    // What the modem says when the other end goes. It isn't in a piece.
    if (b >= 32 && b < 127) { heard += char(b); if (heard.size() > 10) heard.erase(0, 1); if (heard == "NO CARRIER") gone = true; }
    if (b == 0x7D) { hidden = true; return; }
    if (hidden) { b ^= 0x20; hidden = false; }
    if (piece.size() < 1100) piece.push_back(b);
}

bool Link::poll() {
    if (state != OFF && !hw::serialLive()) { state = OFF; if (want) trouble("It was switched off"); }
    if (state == OFF) return !messages.empty();
    for (int b; (b = hw::serialRead()) >= 0;) hear(uint8_t(b));
    const uint32_t since = hw::ticks() - at;
    switch (state) {
        case WAKING:
            if (since < (faster ? SECOND * 6 : SECOND / 5)) break;        // a WiRSa thinks about its new speed for five seconds
            say("\rAT\r");
            enter(HELLO);
            break;
        case HELLO:
            if (has(heard, "OK") && tries == 1) {    // it was in a call: that's to end
                tries = 2;
                say("ATH\r");
                enter(HELLO);
            } else if (has(heard, "OK") && faster) { // and it should stay at this speed
                faster = false; tries = 3;
                say("AT&W\r");
                enter(HELLO);
            } else if (has(heard, "OK")) {
                messages.push_back({'S', "Calling the web server"});
                say(("ATDT" + called + "\r").c_str());
                tries = 0;
                enter(DIALLING);
            } else if (since > SECOND + SECOND / 4) {
                // It may still think it's in a call: a pause, three pluses and another pause gets its attention.
                tries++;
                if (tries == 1) { say("+++"); enter(HELLO); }
                else if (tries < 4) { say(tries == 2 ? "\rATH\r" : "\rAT\r"); enter(HELLO); }
                else { tries = 0; hw::serialOn(SLOWER[0]); enter(SPEEDS); }
            }
            break;
        case SPEEDS:
            if (!asked) { if (since > SECOND / 5) { asked = true; say("\rAT\r"); } }
            else if (has(heard, "OK") && !faster) {
                // It leaves the shop like that. This is how the WiRSa and its relations are told otherwise.
                messages.push_back({'S', "Setting the WiFi modem's speed"});
                faster = true;
                say("AT$SB=115200\r");
                hw::serialOn(115200);
                tries = 0;
                enter(WAKING);
            } else if (has(heard, "OK")) trouble("The WiFi modem is set to " + std::to_string(SLOWER[tries]) + " baud. Set it to 115200");
            else if (since > SECOND * 3 / 2) {
                if (++tries == SPEEDS_N) trouble("The WiFi modem isn't answering");
                else { hw::serialOn(SLOWER[tries]); enter(SPEEDS); }
            }
            break;
        case DIALLING: {
            const size_t c = heard.find("CONNECT");
            if (c != std::string::npos && heard.find('\n', c) != std::string::npos) { enter(ONLINE); piece.clear(); hidden = gone = false; break; }
            const bool no = has(heard, "NO CARRIER") || has(heard, "NO ANSWER") || has(heard, "BUSY") || has(heard, "ERROR");
            if (no && !tries) { tries = 1; say(("ATD\"" + called + "\"\r").c_str()); enter(DIALLING); }        // some want it like this
            else if (no || since > SECOND * 45) trouble("Can't reach the web server at " + called);
            break;
        }
        case ONLINE:
            if (gone) {
                const bool w = want;
                hw::serialOff(); state = OFF; want = false;
                if (w) messages.push_back({'E', "The web server hung up"});
                break;
            }
            if (!want) { if (since > SECOND * 20) close(); break; }
            if (!asked) { asked = true; tries = 0; at = hw::ticks(); frame('Q', 0, request); break; }
            if (since > SECOND * 3) {
                at = hw::ticks();
                if (held) break;
                if (++tries > 5) { trouble("The web server has stopped answering"); close(); break; }
                if (next) frame('R', next, ""); else frame('Q', 0, request);
            }
            break;
        default: break;
    }
    return !messages.empty();
}
