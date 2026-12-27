// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "link.h"
#include "hardware.h"
#include "random.h"
#include "zip.h"
#include <cstring>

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
constexpr size_t BIGGEST = 200000, FULL = 5;

uint16_t check(uint16_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1);
    return c;
}
}

void Link::trouble(const std::string& s) {
    messages.push_back({'E', s});
    want = false;
    if (!call.through()) call.hangUp();
}

void Link::close() {
    if (call.through() && tunnel.ready()) frame('X', 0, "");
    call.hangUp();
    tunnel.forget();
    want = false;
}

void Link::ask(const std::string& to, const Pass& who, const std::string& what) {
    messages.clear(); coming.clear(); held = false;
    request = what;
    std::vector<std::string> all{""};
    for (char c : to) if (c == ',' || c == ' ') { if (!all.back().empty()) all.push_back(""); } else all.back() += c;
    if (all.back().empty() && all.size() > 1) all.pop_back();
    for (auto& s : all) if (s.find(':') == std::string::npos && s != "cable") s += ":7755";
    const bool same = all == servers && who.id == pass.id && who.key == pass.key;
    if (!same) { servers = all; which = 0; }
    want = true; asked = false;
    next = 0;
    if (!++number) number = 1;
    if (same && call.through() && tunnel.ready() && hw::serialLive()) return;
    if (call.through() && tunnel.ready()) frame('X', 0, "");
    pass = who;
    left = int(servers.size()); unknown = false;
    dial();
}
void Link::dial() { left--; tunnel.forget(); call.to(servers[which], "the computer"); }

// On to the next address, if there's one that hasn't been tried.
bool Link::another() {
    if (!want || left <= 0) return false;
    which = (which + 1) % servers.size();
    dial();
    return true;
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
    raw("C" + tunnel.seal(b));
}
void Link::raw(const std::string& s) {
    std::string b = s;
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
    if (piece[0] == 'n' && !tunnel.ready() && piece.size() > 6) {
        if (!tunnel.finish({reinterpret_cast<const char*>(piece.data()) + 4, piece.size() - 6})) return;
        if (pass.id == std::string("pairing", 8)) { paired = tunnel.own(); pass = paired; }
        asked = false;
        return;
    }
    if (piece[0] == 'E' && !tunnel.ready()) return;  // no one can say anything that isn't in the tunnel
    std::string s;
    if (piece[0] != 'C' || !tunnel.open({reinterpret_cast<const char*>(piece.data()) + 1, piece.size() - 3}, s) || s.size() < 4) return;
    s += "..";
    piece.assign(s.begin(), s.end());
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
    if (b == 0x7E) { if (!piece.empty()) piecesDone(); piece.clear(); hidden = false; call.gone(0); return; }
    if (call.gone(b)) gone = true;                   // the modem says that, and not in a piece
    if (b == 0x7D) { hidden = true; return; }
    if (hidden) { b ^= 0x20; hidden = false; }
    if (piece.size() < 1100) piece.push_back(b);
}

bool Link::poll() {
    switch (call.poll()) {
        case Call::SAID: messages.push_back({'S', call.text}); break;
        case Call::FAILED:
            if (call.text.compare(0, 11, "Can't reach") == 0 && another()) break;
            if (want) trouble(unknown ? "The computer doesn't know this Psion: it needs pairing" : servers.size() > 1 && call.text[0] == 'C' ? "Can't reach the computer at any of its addresses" : call.text);
            break;
        case Call::THROUGH: {
            uint8_t fresh[32];
            rnd::bytes(fresh, 32);
            knock = tunnel.start(pass, fresh);
            for (uint8_t& b : fresh) b = 0;
            piece.clear(); hidden = gone = asked = false; tries = 0; at = hw::ticks();
            break;
        }
        default: break;
    }
    if (!call.through()) return !messages.empty();
    for (int b; (b = hw::serialRead()) >= 0;) hear(uint8_t(b));
    const uint32_t since = hw::ticks() - at;
    if (gone) {
        const bool w = want;
        const bool in = tunnel.ready();
        call.hangUp(); tunnel.forget(); gone = false;
        unknown |= !in;
        if (!in && another()) return !messages.empty();
        want = false;
        if (w && !in) messages.push_back({'E', "The computer doesn't know this Psion: it needs pairing"});
        else if (w) messages.push_back({'E', "The computer hung up"});
    }
    else if (!want) { if (since > SECOND * 20) close(); }
    else if (!tunnel.ready()) {
        if (asked && since < SECOND * 3) return !messages.empty();
        if (asked && ++tries > 4) {
            const bool cable = call.cable();
            call.hangUp();
            if (!another()) trouble(cable ? "Nothing's answering on the cable. Is Link running there, and has it met this Psion?" : "That isn't Link or the web server, or it needs updating");
            return !messages.empty();
        }
        asked = true; at = hw::ticks();
        raw(std::string{'N', char(number), 0, 0} + knock);
    }
    else if (!asked) { asked = true; tries = 0; at = hw::ticks(); frame('Q', 0, request); }
    else if (since > SECOND * 3) {
        at = hw::ticks();
        if (!held) {
            if (++tries > 5) { trouble("The computer has stopped answering"); close(); }
            else if (next) frame('R', next, "");
            else frame('Q', 0, request);
        }
    }
    return !messages.empty();
}
