// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "call.h"
#include "hardware.h"
#include <cstring>

namespace {
constexpr uint32_t SECOND = hw::TIMER;
constexpr int SPEEDS_N = 6;
const uint32_t SLOWER[SPEEDS_N] = {1200, 9600, 38400, 57600, 19200, 2400};
bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
}

void Call::say(const std::string& s) { hw::serialWrite(reinterpret_cast<const uint8_t*>(s.data()), uint32_t(s.size())); }
void Call::enter(State s) { state = s; asked = false; at = hw::ticks(); heard.clear(); }
void Call::hangUp() { if (state != OFF) hw::serialOff(); state = OFF; heard.clear(); }

void Call::to(const std::string& number, const std::string& name) {
    hangUp();
    called = number; who = name; text.clear();
    hw::serialOn(115200);
    tries = 0; faster = false;
    enter(WAKING);
}

bool Call::gone(uint8_t b) {
    static const char* const S = "NO CARRIER";
    if (heard.size() < 10 && b == uint8_t(S[heard.size()])) { heard += char(b); return heard.size() == 10; }
    heard.assign(b == 'N' ? 1 : 0, 'N');
    return false;
}

Call::Step Call::poll() {
    if (state == OFF) return NOTHING;
    if (!hw::serialLive()) return failed("It was switched off");
    if (state == ONLINE) return NOTHING;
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
                text = "Calling " + who;
                say("ATDT" + called + "\r");
                tries = 0;
                enter(DIALLING);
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
                // It leaves the shop like that. This is how the WiRSa and its relations are told otherwise.
                text = "Setting the WiFi modem's speed";
                faster = true;
                say("AT$SB=115200\r");
                hw::serialOn(115200);
                tries = 0;
                enter(WAKING);
                return SAID;
            } else if (has(heard, "OK")) return failed("The WiFi modem is set to " + std::to_string(SLOWER[tries]) + " baud. Set it to 115200");
            else if (since > SECOND * 3 / 2) {
                if (++tries == SPEEDS_N) return failed("The WiFi modem isn't answering");
                hw::serialOn(SLOWER[tries]);
                enter(SPEEDS);
            }
            break;
        case DIALLING: {
            const bool no = has(heard, "NO CARRIER") || has(heard, "NO ANSWER") || has(heard, "BUSY") || has(heard, "ERROR");
            if (no && !tries) { tries = 1; say("ATD\"" + called + "\"\r"); enter(DIALLING); }        // some want it like this
            else if (no || since > SECOND * 45) return failed("Can't reach " + who + (has(who, called.c_str()) ? "" : " at " + called));
            break;
        }
        default: break;
    }
    return NOTHING;
}
