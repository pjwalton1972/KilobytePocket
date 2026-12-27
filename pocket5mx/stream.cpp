// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "stream.h"
#include "hardware.h"
#include "random.h"

namespace {
constexpr uint32_t SECOND = hw::TIMER;
uint16_t check(uint16_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = uint16_t(c & 1 ? c >> 1 ^ 0x8408 : c >> 1);
    return c;
}
}

void Stream::raw(const std::string& s) {
    std::string o = "\x7E";
    uint16_t c = 0xFFFF;
    auto put = [&](uint8_t v) { if (v == 0x7E || v == 0x7D || v == 0x11 || v == 0x13 || v == 0xFF) { o += '\x7D'; o += char(v ^ 0x20); } else o += char(v); };
    o.reserve(s.size() + s.size() / 16 + 16);
    for (char x : s) { c = check(c, uint8_t(x)); put(uint8_t(x)); }
    c = uint16_t(~c);
    put(uint8_t(c)); put(uint8_t(c >> 8));
    o += '\x7E';
    hw::serialWrite(reinterpret_cast<const uint8_t*>(o.data()), uint32_t(o.size()));
}

void Stream::seal(char kind, uint16_t n, const std::string& s) {
    raw("C" + tunnel.seal(std::string{kind, 0, char(n), char(n >> 8)} + s));
    said = hw::ticks();
}

void Stream::close() {
    if (state == OFF) return;
    if (state == ONLINE && hw::serialLive()) seal('x', 0);
    state = OFF;
    if (wired) hw::serialOff(); else call.hangUp();
    tunnel.forget();
    out.clear(); coming.clear();
}

void Stream::cable() {
    close();
    in.clear();
    // Whoever has hold of the other end of the cable needs no code.
    pass = {std::string("cable\0\0\0", 8), sha256("Kilobyte Pocket cable")};
    wired = true;
    hw::serialOn(115200);
    begin();
}
void Stream::wifi(const std::string& number, const Pass& p) {
    close();
    in.clear();
    pass = p; wired = false;
    call.to(number.find(':') == std::string::npos ? number + ":7755" : number, "the computer");
    state = CALLING;
}
void Stream::begin() {
    uint8_t fresh[32];
    rnd::bytes(fresh, 32);
    knock = tunnel.start(pass, fresh);
    for (uint8_t& b : fresh) *const_cast<volatile uint8_t*>(&b) = 0;
    state = KNOCKING;
    piece.clear(); hidden = gone = owed = false;
    first = next = 0; going = 0; tries = 0;
    at = hw::ticks() - SECOND * 2;
}

void Stream::send(const std::string& s) {
    if (state != ONLINE) return;
    size_t n = 0;
    do { const size_t k = s.size() - n > PIECE ? PIECE : s.size() - n; out.push_back((n + k == s.size() ? "M" : "m") + s.substr(n, k)); n += k; } while (n < s.size());
}

bool Stream::take(std::string& s) {
    if (in.empty()) return false;
    s = std::move(in.front());
    in.erase(in.begin());
    return true;
}

void Stream::whole() {
    uint16_t c = 0xFFFF;
    for (uint8_t b : piece) c = check(c, b);
    if (piece.size() < 6 || c != 0xF0B8) return;
    const std::string p(reinterpret_cast<const char*>(piece.data()), piece.size() - 2);
    if (state == KNOCKING) {
        if (p[0] != 'n' || !tunnel.finish(p.substr(4))) return;
        state = ONLINE; tries = 0;
        heard = at = hw::ticks();
        return;
    }
    std::string s;
    if (p[0] != 'C' || !tunnel.open(p.substr(1), s) || s.size() < 4) return;
    heard = hw::ticks();
    const uint16_t n = uint16_t(uint8_t(s[2]) | uint8_t(s[3]) << 8);
    switch (s[0]) {
        case 'x': gone = true; break;
        case 'a': {
            const uint16_t done = uint16_t(n - first);
            if (done && done <= out.size()) {
                out.erase(out.begin(), out.begin() + done);
                first = n; tries = 0; at = heard;
                going = going > done ? going - done : 0;
            } else if (!done && going && heard - again > SECOND / 2 && s.size() > 4) { again = heard; going = 0; }      // it's missed one
            break;
        }
        case 'm': case 'M':
            if (n != next) { owed = true; if (uint16_t(n - next) < 100 && heard - again > SECOND / 4) { again = heard; seal('a', next, "?"); owed = false; } break; }
            next++; owed = true;
            coming.append(s, 4);
            if (coming.size() > BIGGEST) coming.clear();
            if (s[0] == 'M') { in.push_back(std::move(coming)); coming.clear(); }
            if (s[0] == 'M' || next % 3 == 0) { seal('a', next); owed = false; }
            break;
        default: break;
    }
}

void Stream::hear(uint8_t b) {
    if (b == 0x7E) { if (!piece.empty()) whole(); piece.clear(); hidden = false; if (!wired) call.gone(0); return; }
    if (!wired && call.gone(b)) gone = true;
    if (b == 0x7D) { hidden = true; return; }
    if (hidden) { b ^= 0x20; hidden = false; }
    if (piece.size() < 1100) piece.push_back(b);
}

Stream::Step Stream::poll() {
    if (state == OFF) return NOTHING;
    if (!hw::serialLive()) return lost("It was switched off");
    if (!wired) switch (call.poll()) {
        case Call::SAID: text = call.text; return SAID;
        case Call::FAILED: return lost(call.text);
        case Call::THROUGH: begin(); break;
        default: break;
    }
    if (state == CALLING) return NOTHING;
    const bool was = state == ONLINE;
    // Not so many at once that they pile up.
    for (int b; in.size() < 4 && !gone && (b = hw::serialRead()) >= 0;) hear(uint8_t(b));
    if (gone) return lost(was ? "The computer has finished with it" : "The computer doesn't know this Psion: it needs pairing");
    const uint32_t t = hw::ticks();
    if (state == KNOCKING) {
        if (t - at < SECOND * 3 / 2) return NOTHING;
        if (!wired && ++tries > 6) return lost("That isn't Kilobyte Pocket Link, or it doesn't know this Psion");
        at = t;
        raw(std::string("N\0\0\0", 4) + knock);
        return NOTHING;
    }
    if (!was) return THROUGH;
    if (t - heard > SECOND * 25) return lost("The computer has stopped answering");
    if (going && t - at > SECOND * 2) { at = t; if (++tries > 10) return lost("The computer has stopped answering"); going = 0; }
    while (going < WINDOW && going < out.size()) {
        if (!going) at = t;
        const std::string& p = out[going];
        seal(p[0], uint16_t(first + going), p.substr(1));
        going++; owed = false;
    }
    if (owed || t - said > SECOND * 8) { seal('a', next); owed = false; }
    return NOTHING;
}
