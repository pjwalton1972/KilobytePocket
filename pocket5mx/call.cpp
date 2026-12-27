// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "call.h"
#include "hardware.h"
#include <cstring>

namespace {
constexpr uint32_t SECOND = hw::TIMER;
constexpr int SPEEDS_N = 7;
// How they leave the shop, first: 1200 for a WiRSa and Zimodem, 300 for The Old Net's.
const uint32_t SLOWER[SPEEDS_N] = {1200, 300, 19200, 9600, 38400, 57600, 2400};
const char* const FASTER[] = {"AT$SB=115200\r", "ATB115200\r", "AT+IPR=115200\r"};
bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
// An answer has a line to itself. What was sent is echoed, and could have anything in it.
bool good(const std::string& s) { return has(s, "\nOK"); }
bool bad(const std::string& s) { return has(s, "\nERROR"); }
}

void Call::say(const std::string& s) { hw::serialWrite(reinterpret_cast<const uint8_t*>(s.data()), uint32_t(s.size())); }
void Call::enter(State s) { state = s; asked = false; at = hw::ticks(); heard.clear(); }
void Call::forget() { for (std::string* s : {&network, &password}) { for (char& c : *s) *const_cast<volatile char*>(&c) = 0; s->clear(); } }
void Call::hangUp() { if (state != OFF) hw::serialOff(); state = OFF; heard.clear(); forget(); }

void Call::to(const std::string& number, const std::string& name) {
    hangUp();
    called = number; who = name;
    wired = number.compare(0, 5, "cable") == 0;
    if (wired) { text.clear(); hw::serialOn(115200); enter(DIALLING); return; }
    start();
}
void Call::start() {
    text.clear();
    hw::serialOn(115200);
    tries = 0; faster = false;
    enter(WAKING);
}
void Call::join(const std::string& n, const std::string& p) {
    hangUp();
    wired = false;
    network = n; password = p;
    start();
}

// Without the quotes is usual, and Zimodem would sooner have them. Whichever's first, the other's next.
void Call::dial() {
    say(quoted ? "ATD\"" + called + "\"\r" : "ATDT" + called + "\r");
    enter(DIALLING);
}

Call::Step Call::joining() {
    const uint32_t since = hw::ticks() - at;
    const bool yes = good(heard), no = bad(heard);
    auto next = [&](int n, const std::string& s) { part = n; say(s); enter(JOINING); return NOTHING; };
    static const char* const WRONG = " wouldn't let it in. Is the password right?";
    switch (part) {
        case 0: {
            if (yes) return next(1, "AT$PASS=" + password + "\r");
            if (!no) break;
            if (network.find_first_of(",\"") != std::string::npos || password.find('"') != std::string::npos) return failed("This modem can't be told a name with a comma or a quote in it from here");
            text = "Joining " + network;
            next(4, "ATW\"" + network + "," + password + "\"\r");
            return SAID;
        }
        case 1:
            if (no) return failed("The modem wouldn't take the password");
            if (!yes) break;
            text = "Joining " + network;
            next(2, "ATC1\r");
            return SAID;
        case 2: case 4:
            if (yes) { joined = true; return next(3, "AT&W\r"); }
            // It says no straight away if that isn't something that it's told. Those join when they start.
            if (no && part == 2 && since < SECOND / 2) { joined = false; return next(3, "AT&W\r"); }
            if (no) return failed(network + WRONG);
            if (since > SECOND * 45) return failed(network + " isn't answering the modem");
            return NOTHING;
        case 3:
            if (!yes && !no) break;
            if (joined) return done("The modem has joined " + network);
            return next(5, "ATZ\r");
        case 5:
            if (yes || since > SECOND * 3) return done("The modem has that now, and is joining " + network);
            return NOTHING;
    }
    return since > SECOND * 5 ? failed("The WiFi modem has stopped answering") : NOTHING;
}

bool Call::gone(uint8_t b) {
    static const char* const S = "NO CARRIER";
    if (wired) return false;
    if (heard.size() < 10 && b == uint8_t(S[heard.size()])) { heard += char(b); return heard.size() == 10; }
    heard.assign(b == 'N' ? 1 : 0, 'N');
    return false;
}

Call::Step Call::poll() {
    if (state == OFF) return NOTHING;
    if (!hw::serialLive()) return failed("It was switched off");
    if (state == ONLINE) return NOTHING;
    if (wired) { text = "Looking for the computer on the cable"; enter(ONLINE); return THROUGH; }
    if (text.empty()) { text = "Finding the WiFi modem"; return SAID; }
    for (int b; (b = hw::serialRead()) >= 0;) {
        if (b == '\r' || b == '\n' || (b >= 32 && b < 127)) heard += char(b);
        if (heard.size() > 400) heard.erase(0, 200);
        // It's through at the end of that line, and what's after it is the other end's.
        if (state == DIALLING && b == '\n' && has(heard, "CONNECT")) { enter(ONLINE); return THROUGH; }
    }
    const uint32_t since = hw::ticks() - at;
    switch (state) {
        case WAKING:
            if (since < (faster ? SECOND * 5 : SECOND / 5)) break;        // a WiRSa thinks about its new speed for five seconds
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
                tries = 0;
                if (!network.empty()) { text = "Telling the modem about " + network; part = 0; joined = false; say("AT$SSID=" + network + "\r"); enter(JOINING); return SAID; }
                text = "Calling " + who;
                // The Old Net's looks after telnet itself unless it's told not to, and that would spoil everything else.
                say("ATNET0\r");
                enter(PLAIN);
                return SAID;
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
                text = "Setting the WiFi modem's speed";
                part = 0;
                say(FASTER[0]);
                enter(CHANGING);
                return SAID;
            } else if (has(heard, "OK")) return failed("The WiFi modem is set to " + std::to_string(SLOWER[tries]) + " baud. Set it to 115200");
            else if (since > SECOND * 3 / 2) {
                if (++tries == SPEEDS_N) return failed("The WiFi modem isn't answering");
                hw::serialOn(SLOWER[tries]);
                enter(SPEEDS);
            }
            break;
        case CHANGING:
            // One that knows how says nothing, or says it at the new speed.
            if (bad(heard)) { if (++part == 3) return failed("The WiFi modem is set to " + std::to_string(SLOWER[tries]) + " baud. Set it to 115200"); say(FASTER[part]); enter(CHANGING); }
            else if (since > SECOND * 3 / 2) { faster = true; tries = 0; hw::serialOn(115200); enter(WAKING); }
            break;
        case PLAIN:
            if (good(heard) || bad(heard) || since > SECOND) { quoted = bad(heard); dial(); }
            break;
        case JOINING: return joining();
        case DIALLING: {
            const bool no = has(heard, "NO CARRIER") || has(heard, "NO ANSWER") || has(heard, "BUSY") || has(heard, "ERROR");
            if (no && !tries) { tries = 1; quoted = !quoted; dial(); }
            else if (no || since > SECOND * 45) return failed("Can't reach " + who + (has(who, called.c_str()) ? "" : " at " + called));
            break;
        }
        default: break;
    }
    return NOTHING;
}
