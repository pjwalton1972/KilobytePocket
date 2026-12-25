// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sums.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr double PI = 3.14159265358979323846;

struct Reader {
    std::string_view s;
    double ans;
    size_t i = 0;
    int deep = 0;
    const char* why = nullptr;

    double fail(const char* w) { if (!why) why = w; i = s.size(); return 0; }
    void skip() { while (i < s.size() && s[i] == ' ') i++; }
    // The signs on the keyboard, and the ones that are printed: 0 if it's none of these.
    char sign() {
        skip();
        if (i >= s.size()) return 0;
        const std::string_view r = s.substr(i);
        if (r.substr(0, 2) == "\xC3\x97") return '*';
        if (r.substr(0, 2) == "\xC3\xB7") return '/';
        if (r.substr(0, 3) == "\xE2\x88\x92" || r.substr(0, 3) == "\xE2\x80\x93") return '-';
        return s[i];
    }
    void take() { i += uint8_t(s[i]) < 0x80 ? 1 : uint8_t(s[i]) < 0xE0 ? 2 : 3; }

    double number() {
        std::string n;
        bool point = false, digit = false;
        for (; i < s.size(); i++) {
            const char c = s[i];
            if (c >= '0' && c <= '9') { n += c; digit = true; }
            else if (c == '.' && !point) { n += c; point = true; }
            else if (c == ',' && digit && !point) continue;                       // 1,000
            else if ((c == 'e' || c == 'E') && digit && i + 1 < s.size() && ((s[i + 1] >= '0' && s[i + 1] <= '9') || (i + 2 < s.size() && (s[i + 1] == '-' || s[i + 1] == '+') && s[i + 2] >= '0' && s[i + 2] <= '9'))) { n += c; n += s[++i]; point = true; }
            else break;
        }
        if (!digit) return fail("There's a number missing");
        return strtod(n.c_str(), nullptr);
    }

    double one() {
        const char c = sign();
        if (!c) return fail("It isn't finished");
        if (++deep > 60) return fail("That's too complicated");
        double v;
        if (c == '(') { take(); v = sum(); if (sign() == ')') take(); else if (i < s.size()) v = fail("There's a bracket missing"); }        // one at the end can be left off
        else if (c == '-') { take(); v = -power(); }
        else if (c == '+') { take(); v = power(); }
        else if ((c >= '0' && c <= '9') || c == '.') v = number();
        else if ((c | 32) >= 'a' && (c | 32) <= 'z') {
            std::string w;
            while (i < s.size() && (s[i] | 32) >= 'a' && (s[i] | 32) <= 'z') w += char(s[i++] | 32);
            if (w == "pi") v = PI;
            else if (w == "ans") v = ans;
            else {
                if (w != "sqrt" && w != "sin" && w != "cos" && w != "tan" && w != "ln" && w != "log") return fail("I don't know that word");
                const double x = one();
                // Exactly right at the angles people try.
                const double turn = std::fmod(x, 360);
                if (w == "sqrt") v = x < 0 ? fail("You can't take the square root of less than nothing") : std::sqrt(x);
                else if (w == "sin") v = std::fmod(turn, 180) == 0 ? 0 : std::sin(turn * PI / 180);
                else if (w == "cos") v = std::fmod(turn, 180) == 90 || std::fmod(turn, 180) == -90 ? 0 : std::cos(turn * PI / 180);
                else if (w == "tan") v = std::fmod(turn, 180) == 90 || std::fmod(turn, 180) == -90 ? fail("That has no answer") : std::fmod(turn, 180) == 0 ? 0 : std::tan(turn * PI / 180);
                else v = x <= 0 ? fail("That has no logarithm") : w == "ln" ? std::log(x) : std::log10(x);
            }
        } else return fail("I can't read that");
        deep--;
        return v;
    }

    double power() {
        const double v = one();
        if (sign() != '^') return v;
        take();
        if (++deep > 60) return fail("That's too complicated");
        const double p = power(), r = std::pow(v, p);
        deep--;
        return r;
    }

    // percent: it ended in one, and hasn't been divided by a hundred for it yet.
    double product(bool& percent) {
        percent = false;
        auto part = [&] { double v = power(); percent = false; while (sign() == '%') { take(); if (percent) v /= 100; percent = true; } return v; };
        double v = part();
        for (;;) {
            const char c = sign();
            const bool times = c == '*' || c == '(' || ((c | 32) >= 'a' && (c | 32) <= 'z');            // 2pi, 3(4+5)
            if (!times && c != '/') return v;
            if (percent) v /= 100;
            if (c == '*' || c == '/') take();
            double w = part();
            if (percent) { w /= 100; percent = false; }
            if (c == '/') { if (w == 0) return why ? 0 : fail("You can't divide by nothing"); v /= w; } else v *= w;
        }
    }

    double sum() {
        bool percent;
        double v = product(percent);
        if (percent) v /= 100;
        for (;;) {
            const char c = sign();
            if (c != '+' && c != '-') return v;
            take();
            double w = product(percent);
            if (percent) w = v * w / 100;            // of what there is so far
            v = c == '+' ? v + w : v - w;
        }
    }
};
}

bool work(std::string_view s, double ans, double& result, const char*& why) {
    Reader r{s, ans};
    result = r.sum();
    if (!r.why && r.sign()) r.fail(r.sign() == ')' ? "There's a bracket too many" : "I can't read that");
    if (!r.why && !std::isfinite(result)) r.fail("That's too big");
    why = r.why;
    return !why;
}

std::string showNumber(double v) {
    char s[40];
    if (v == 0) return "0";
    snprintf(s, sizeof s, "%.12g", v);
    return s;
}
