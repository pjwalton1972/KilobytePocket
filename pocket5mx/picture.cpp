// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "picture.h"
#include "zip.h"
#include <algorithm>
#include <cstring>
#include <memory>

namespace picture {
static void nothing() {}
void (*breathe)() = nothing;
namespace {
uint32_t big32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint32_t big16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }

// Rows of a big picture come in one at a time, and each dot of the small one's the middling of those that it covers.
struct Shrink {
    int from, tall;                                  // the big one
    Grey& g;
    std::vector<uint32_t> sum;
    std::vector<uint16_t> across;                    // which small one each big one goes in
    std::vector<uint16_t> count;
    int y = 0, rows = 0;
    Shrink(int w, int h, int most, int mostTall, Grey& out) : from(w), tall(h), g(out) {
        // The same shape, and never bigger than it is.
        int nw = std::min(w, most), nh = std::max(1, int(int64_t(h) * nw / w));
        if (nh > mostTall) { nh = std::min(h, mostTall); nw = std::max(1, int(int64_t(w) * nh / h)); }
        g.w = nw; g.h = nh; g.dots.assign(size_t(nw) * size_t(nh), 255);
        sum.assign(size_t(nw), 0); count.assign(size_t(nw), 0); across.resize(size_t(w));
        for (int x = 0; x < w; x++) { across[size_t(x)] = uint16_t(int64_t(x) * nw / w); count[across[size_t(x)]]++; }
    }
    void row(const uint8_t* p) {
        if (y >= tall) return;
        for (int x = 0; x < from; x++) sum[across[size_t(x)]] += p[x];
        rows++;
        const int here = int(int64_t(y) * g.h / tall);
        if (++y == tall || int(int64_t(y) * g.h / tall) != here) {
            for (int x = 0; x < g.w; x++) g.dots[size_t(here * g.w + x)] = uint8_t(sum[size_t(x)] / uint32_t(count[size_t(x)] * rows));
            std::fill(sum.begin(), sum.end(), 0);
            rows = 0;
        }
        if (!(y & 31)) breathe();
    }
};

// ------------------------------------------------------------ PNG

struct Png {
    int w = 0, h = 0, depth = 0, kind = 0;
    uint8_t colours[256][4] = {};
    int clear = -1;                                  // the grey that's see-through
    size_t bytes = 0, each = 1;                      // in a row, and between a byte and the one like it to its left
    std::vector<uint8_t> now, was, grey;
    size_t at = 0;                                   // in now, whose first byte is how it's been squashed
    Shrink* to = nullptr;
    int rows = 0;

    static uint8_t mix(int r, int g, int b, int a) { return uint8_t(((r * 77 + g * 151 + b * 28) / 256 * a + 255 * (255 - a)) / 255); }
    bool row() {
        uint8_t* p = now.data() + 1;
        const uint8_t* u = was.data() + 1;
        switch (now[0]) {
            case 0: break;
            case 1: for (size_t i = each; i < bytes; i++) p[i] = uint8_t(p[i] + p[i - each]); break;
            case 2: for (size_t i = 0; i < bytes; i++) p[i] = uint8_t(p[i] + u[i]); break;
            case 3: for (size_t i = 0; i < bytes; i++) p[i] = uint8_t(p[i] + ((i >= each ? p[i - each] : 0) + u[i]) / 2); break;
            case 4: for (size_t i = 0; i < bytes; i++) { const int a = i >= each ? p[i - each] : 0, b = u[i], c = i >= each ? u[i - each] : 0, d = a + b - c, x = std::abs(d - a), y = std::abs(d - b), z = std::abs(d - c); p[i] = uint8_t(p[i] + (x <= y && x <= z ? a : y <= z ? b : c)); } break;
            default: return false;
        }
        const int step = depth == 16 ? 2 : 1;
        for (int x = 0; x < w; x++) {
            uint8_t v = 0;
            if (depth < 8) {
                const int bit = x * depth, n = p[bit / 8] >> (8 - depth - bit % 8) & ((1 << depth) - 1);
                v = kind == 3 ? mix(colours[n][0], colours[n][1], colours[n][2], colours[n][3]) : n == clear ? 255 : uint8_t(n * 255 / ((1 << depth) - 1));
            } else {
                const uint8_t* q = p + size_t(x) * each;
                switch (kind) {
                    case 0: v = *q == clear && depth == 8 ? 255 : *q; break;
                    case 2: v = mix(q[0], q[step], q[2 * step], 255); break;
                    case 3: v = mix(colours[*q][0], colours[*q][1], colours[*q][2], colours[*q][3]); break;
                    case 4: v = mix(q[0], q[0], q[0], q[step]); break;
                    default: v = mix(q[0], q[step], q[2 * step], q[3 * step]);
                }
            }
            grey[size_t(x)] = v;
        }
        to->row(grey.data());
        std::swap(now, was);
        rows++;
        return true;
    }
    static bool take(void* me, const uint8_t* p, size_t n) {
        Png& g = *static_cast<Png*>(me);
        while (n) {
            if (g.rows == g.h) return true;
            const size_t k = std::min(n, g.bytes + 1 - g.at);
            memcpy(g.now.data() + g.at, p, k);
            p += k; n -= k; g.at += k;
            if (g.at == g.bytes + 1) { g.at = 0; if (!g.row()) return false; }
        }
        return true;
    }
};

bool readPng(const std::string& f, int most, int tall, Grey& out) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(f.data());
    Png g;
    g.w = int(big32(p + 16)); g.h = int(big32(p + 20)); g.depth = p[24]; g.kind = p[25];
    if (g.w < 1 || g.h < 1 || g.w > 20000 || g.h > 20000 || p[28]) return false;      // (nor the kind that comes a bit at a time)
    static const uint8_t PARTS[] = {1, 0, 3, 1, 2, 0, 4};
    if (g.kind > 6 || !PARTS[g.kind] || (g.depth != 1 && g.depth != 2 && g.depth != 4 && g.depth != 8 && g.depth != 16) || (g.depth < 8 && g.kind != 0 && g.kind != 3) || (g.depth == 16 && g.kind == 3)) return false;
    const size_t bits = size_t(g.depth * PARTS[g.kind]);
    g.bytes = (size_t(g.w) * bits + 7) / 8; g.each = std::max<size_t>(1, bits / 8);
    for (auto& c : g.colours) c[3] = 255;
    std::string joined;                              // if it's in more than one piece
    std::string_view data;
    for (size_t i = 8; i + 12 <= f.size();) {
        const size_t n = big32(p + i);
        if (n > f.size() - i - 12) break;
        const std::string_view name(f.data() + i + 4, 4);
        const uint8_t* q = p + i + 8;
        if (name == "PLTE") for (size_t k = 0; k < std::min<size_t>(n / 3, 256); k++) memcpy(g.colours[k], q + k * 3, 3);
        else if (name == "tRNS") { if (g.kind == 3) for (size_t k = 0; k < std::min<size_t>(n, 256); k++) g.colours[k][3] = q[k]; else if (g.kind == 0 && n >= 2) g.clear = int(big16(q)); }
        else if (name == "IDAT") { if (data.empty() && joined.empty()) data = {f.data() + i + 8, n}; else { if (joined.empty()) joined = data; joined.append(f, i + 8, n); } }
        else if (name == "IEND") break;
        i += n + 12;
    }
    if (!joined.empty()) data = joined;
    if (data.size() < 3) return false;
    g.now.assign(g.bytes + 1, 0); g.was.assign(g.bytes + 1, 0); g.grey.assign(size_t(g.w), 0);
    Shrink s(g.w, g.h, most, tall, out);
    g.to = &s;
    inflate(reinterpret_cast<const uint8_t*>(data.data()) + 2, data.size() - 2, Png::take, &g);
    return g.rows > 0;
}

// ------------------------------------------------------------ JPEG

// How bright it is, and nothing about its colours. Each block of 8 by 8 comes out as 8, 4, 2 or 1 each way, whichever's
// nearest to what's wanted, as the less there is to work out the better. The kind that sharpens as it loads comes out as 2.
struct Jpeg {
    const uint8_t *p, *end;
    int w = 0, h = 0, parts = 0;
    bool slowly = false;                             // the kind that sharpens
    struct Part { int id, across, down, table, dc, ac, was; } part[4] = {};
    int most = 1, mostDown = 1;
    uint16_t scale[4][64] = {};
    struct Codes { uint8_t count[17] = {}; uint8_t value[256] = {}; uint16_t quick[256] = {}; bool there = false; } codes[2][4];
    int restart = 0;

    uint32_t hold = 0; int have = 0;
    static constexpr uint8_t ORDER[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

    void fill() {
        while (have <= 24) {
            int b = 0;
            if (p < end) { if (*p == 0xFF) { if (p + 1 < end && !p[1]) { b = 0xFF; p += 2; } } else b = *p++; }       // (nought from a marker on)
            hold |= uint32_t(b) << (24 - have);
            have += 8;
        }
    }
    int bits(int n) { if (!n) return 0; if (have < n) fill(); const int v = int(hold >> (32 - n)); hold <<= n; have -= n; return v; }
    int number(int n) { const int v = bits(n); return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
    int code(const Codes& c) {
        if (have < 16) fill();
        if (const uint16_t q = c.quick[hold >> 24]) { hold <<= q >> 8; have -= q >> 8; return q & 255; }
        int v = 0, first = 0, index = 0;
        for (int i = 1; i < 17; i++) {
            v = v << 1 | int(hold >> 31); hold <<= 1; have--;
            if (v - first < c.count[i]) return c.value[index + v - first];
            index += c.count[i]; first = (first + c.count[i]) << 1;
        }
        return 0;
    }
    void again() {                                   // after a restart marker
        hold = 0; have = 0;
        for (auto& q : part) q.was = 0;
        while (p + 1 < end && !(*p == 0xFF && p[1] >= 0xD0 && p[1] <= 0xD7)) { if (*p == 0xFF && p[1] && p[1] != 0xFF) return; p++; }
        p += 2;
    }

    // n by n dots from the first n by n waves.
    static void dots(const int* c, int n, uint8_t* out, int row) {
        // The heights of the waves in 4096ths: for 8, 4, 2 and 1.
        static const int16_t W8[8][8] = {{1448, 2009, 1892, 1703, 1448, 1138, 784, 400}, {1448, 1703, 784, -400, -1448, -2009, -1892, -1138}, {1448, 1138, -784, -2009, -1448, 400, 1892, 1703}, {1448, 400, -1892, -1138, 1448, 1703, -784, -2009},
            {1448, -400, -1892, 1138, 1448, -1703, -784, 2009}, {1448, -1138, -784, 2009, -1448, -400, 1892, -1703}, {1448, -1703, 784, 400, -1448, 2009, -1892, 1138}, {1448, -2009, 1892, -1703, 1448, -1138, 784, -400}};
        static const int16_t W4[4][4] = {{1448, 1892, 1448, 784}, {1448, 784, -1448, -1892}, {1448, -784, -1448, 1892}, {1448, -1892, 1448, -784}};
        static const int16_t W2[2][2] = {{1448, 1448}, {1448, -1448}};
        auto wave = [&](int x, int k) -> int { return n == 8 ? W8[x][k] : n == 4 ? W4[x][k] : W2[x][k]; };
        int half[64];
        for (int v = 0; v < n; v++) for (int x = 0; x < n; x++) { int s = 0; for (int k = 0; k < n; k++) if (const int a = c[v * 8 + k]) s += a * wave(x, k); half[v * n + x] = s >> 6; }
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) { int s = 0; for (int k = 0; k < n; k++) s += (half[k * n + x] >> 3) * wave(y, k); out[y * row + x] = uint8_t(std::clamp((s >> 15) + 128, 0, 255)); }
    }

    // One block. Its waves go in c, if they're wanted.
    void block(Part& q, int* c, int n) {
        const Codes &dc = codes[0][q.dc], &ac = codes[1][q.ac];
        q.was += number(std::min(code(dc), 15));
        const uint16_t* t = scale[q.table];
        if (c) { for (int y = 0; y < n; y++) memset(c + y * 8, 0, size_t(n) * sizeof(int)); c[0] = q.was * t[0]; }
        for (int k = 1; k < 64; k++) {
            const int s = code(ac), r = s >> 4, b = s & 15;
            if (!b) { if (r != 15) break; k += 15; continue; }
            k += r;
            const int v = number(b);
            if (k > 63) break;
            if (c) { const int o = ORDER[k]; if ((o & 7) < n && o >> 3 < n) c[o] = v * t[k]; }
        }
    }
    void out(const int* c, int n, uint8_t* o, int row) { if (n == 1) *o = uint8_t(std::clamp(c[0] / 8 + 128, 0, 255)); else dots(c, n, o, row); }

    int wantW, wantH;
    Grey& g;
    Jpeg(const std::string& f, int a, int b, Grey& o) : p(reinterpret_cast<const uint8_t*>(f.data()) + 2), end(p + f.size() - 2), wantW(a), wantH(b), g(o) {}

    bool frame(const uint8_t* q, size_t n) {
        if (n < 6 || q[0] != 8) return false;
        h = int(big16(q + 1)); w = int(big16(q + 3)); parts = q[5];
        if (!w || !h || parts < 1 || parts > 4 || n < size_t(6 + parts * 3)) return false;
        for (int i = 0; i < parts; i++) { const uint8_t* r = q + 6 + i * 3; part[i] = {r[0], r[1] >> 4, r[1] & 15, r[2] & 3, 0, 0, 0}; if (part[i].across < 1 || part[i].across > 4 || part[i].down < 1 || part[i].down > 4) return false; most = std::max(most, part[i].across); mostDown = std::max(mostDown, part[i].down); }
        if (parts == 1) part[0].across = part[0].down = most = mostDown = 1;
        return part[0].across == most && part[0].down == mostDown;                // (the brightness always has the most dots)
    }
    // How many of each block's dots to make.
    int wanted() const {
        const int nw = std::min(w, wantW), nh = std::max(1, int(int64_t(h) * nw / w)), k = nh > wantH ? std::max(1, h / std::max(1, std::min(h, wantH))) : w / nw;
        return k >= 8 ? 1 : k >= 4 ? 2 : k >= 2 ? 4 : 8;
    }

    bool scan() {                                    // everything, in one go
        const int n = wanted(), mw = (w + most * 8 - 1) / (most * 8), mh = (h + mostDown * 8 - 1) / (mostDown * 8);
        const int row = mw * most * n, sw = std::max(1, (w * n + 7) / 8), sh = std::max(1, (h * n + 7) / 8);
        std::vector<uint8_t> strip(size_t(row * mostDown * n), 128);
        Shrink s(sw, sh, wantW, wantH, g);
        int c[64], left = restart;
        for (int y = 0; y < mh; y++) {
            for (int x = 0; x < mw; x++) {
                if (restart && !left--) { again(); left = restart - 1; }
                for (int i = 0; i < parts; i++) for (int v = 0; v < part[i].down; v++) for (int u = 0; u < part[i].across; u++) {
                    block(part[i], i ? nullptr : c, n);
                    if (!i) out(c, n, &strip[size_t(v * n * row + (x * most + u) * n)], row);
                }
            }
            for (int k = 0; k < mostDown * n; k++) s.row(&strip[size_t(k * row)]);
            if (p >= end && y < mh / 2 && have <= 0) break;
        }
        while (s.y < s.tall) s.row(strip.data());
        return true;
    }

    // For the kind that sharpens: the first four waves of each block of brightness, from whichever scans have them.
    std::vector<int16_t> waves;
    int bw = 0, bh = 0;
    void some(int from, int to, int high, int low, const int* which, int n) {
        const bool all = n > 1;
        const int mw = all ? (w + most * 8 - 1) / (most * 8) : (w * part[which[0]].across + most * 8 - 1) / (most * 8), mh = all ? (h + mostDown * 8 - 1) / (mostDown * 8) : (h * part[which[0]].down + mostDown * 8 - 1) / (mostDown * 8);
        int left = restart, run = 0;
        auto at = [&](int x, int y) -> int16_t* { return x < bw && y < bh ? &waves[size_t((y * bw + x) * 4)] : nullptr; };
        for (int y = 0; y < mh; y++) { if (!(y & 7)) breathe(); for (int x = 0; x < mw; x++) {
            if (restart && !left--) { again(); left = restart - 1; run = 0; }
            if (!from) {
                for (int i = 0; i < n; i++) {
                    Part& q = part[which[i]];
                    for (int v = 0; v < (all ? q.down : 1); v++) for (int u = 0; u < (all ? q.across : 1); u++) {
                        int16_t* o = which[i] ? nullptr : at(all ? x * q.across + u : x, all ? y * q.down + v : y);
                        if (high) { if (bits(1) && o) o[0] = int16_t(o[0] | 1 << low); continue; }
                        q.was += number(std::min(code(codes[0][q.dc]), 15));
                        if (o) o[0] = int16_t(q.was * (1 << low));
                    }
                }
            } else {
                if (run) { run--; continue; }
                int16_t* o = at(x, y);
                for (int k = from; k <= to; k++) {
                    const int s = code(codes[1][part[0].ac]), r = s >> 4, b = s & 15;
                    if (!b) { if (r < 15) { run = (1 << r) - 1 + bits(r); break; } k += 15; continue; }
                    k += r;
                    const int v = number(b);
                    if (o && k < 5) { const int i = ORDER[k]; if (i == 1) o[1] = int16_t(v * (1 << low)); else if (i == 8) o[2] = int16_t(v * (1 << low)); else if (i == 9) o[3] = int16_t(v * (1 << low)); }
                }
            }
        } }
    }

    bool read(bool onlySize) {
        bool any = false;
        while (p + 4 <= end) {
            if (*p != 0xFF) { p++; continue; }
            const int m = p[1];
            if (m == 0xFF) { p++; continue; }
            if (m == 0 || (m >= 0xD0 && m <= 0xD8) || m == 1) { p += 2; continue; }
            if (m == 0xD9) break;
            const size_t n = big16(p + 2);
            if (n < 2 || size_t(end - p) < n + 2) break;
            const uint8_t* q = p + 4;
            const size_t k = n - 2;
            p += n + 2;
            if (m == 0xDB) for (size_t i = 0; i < k;) {
                const int wide = q[i] >> 4, t = q[i] & 3;
                i++;
                if (i + size_t(wide ? 128 : 64) > k) break;
                for (int j = 0; j < 64; j++) { scale[t][j] = uint16_t(wide ? big16(q + i) : q[i]); i += wide ? 2 : 1; }
            } else if (m == 0xC4) for (size_t i = 0; i + 17 <= k;) {
                Codes& c = codes[q[i] >> 4 & 1][q[i] & 3];
                c = {};
                size_t all = 0;
                for (int j = 1; j < 17; j++) all += c.count[j] = q[i + size_t(j)];
                i += 17;
                if (all > 256 || i + all > k) return false;
                memcpy(c.value, q + i, all);
                int v = 0, index = 0;
                for (int j = 1; j < 9; j++, v <<= 1) for (int e = 0; e < c.count[j]; e++, v++, index++) for (int f = v << (8 - j); f < (v + 1) << (8 - j) && f < 256; f++) c.quick[f] = uint16_t(j << 8 | c.value[index]);
                c.there = true;
                i += all;
            } else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
                if (w || !frame(q, k)) return false;
                if (onlySize) return true;
                slowly = m == 0xC2;
                if (slowly) { bw = (w + most * 8 - 1) / (most * 8) * most; bh = (h + mostDown * 8 - 1) / (mostDown * 8) * mostDown; if (int64_t(bw) * bh > 120000) return false; waves.assign(size_t(bw * bh * 4), 0); }
            } else if (m == 0xDD && k >= 2) restart = int(big16(q));
            else if (m > 0xC2 && m < 0xD0 && m != 0xC8 && m != 0xCC) return false;
            else if (m == 0xDA) {
                if (!w || !k || k < size_t(q[0] * 2 + 4)) return false;
                int which[4], n = std::min<int>(q[0], 4);
                for (int i = 0; i < n; i++) {
                    which[i] = 0;
                    for (int j = 0; j < parts; j++) if (part[j].id == q[1 + i * 2]) which[i] = j;
                    part[which[i]].dc = q[2 + i * 2] >> 4 & 3; part[which[i]].ac = q[2 + i * 2] & 3;
                }
                hold = 0; have = 0;
                for (auto& e : part) e.was = 0;
                if (!slowly) { if (n != parts) return false; return scan(); }
                const int from = q[1 + n * 2], to = q[2 + n * 2], high = q[3 + n * 2] >> 4, low = std::min(q[3 + n * 2] & 15, 13);
                if (!from || (!high && !which[0] && from < 5)) { some(from, to, high, low, which, n); any = true; }
                while (p + 1 < end && !(*p == 0xFF && p[1] && p[1] != 0xFF && !(p[1] >= 0xD0 && p[1] <= 0xD7))) p++;
            }
        }
        if (!any) return false;
        Shrink s(std::max(1, (w + 3) / 4), std::max(1, (h + 3) / 4), wantW, wantH, g);
        std::vector<uint8_t> strip(size_t(bw * 4));
        const uint16_t* t = scale[part[0].table];
        for (int y = 0; y < bh; y++) {
            for (int x = 0; x < bw; x++) { const int16_t* o = &waves[size_t((y * bw + x) * 4)]; int c[16] = {}; c[0] = o[0] * t[0]; c[1] = o[1] * t[1]; c[8] = o[2] * t[2]; c[9] = o[3] * t[4]; dots(c, 2, &strip[size_t(x * 2)], bw * 2); }
            s.row(strip.data()); s.row(strip.data() + bw * 2);
        }
        while (s.y < s.tall) s.row(strip.data());
        return true;
    }
};
constexpr uint8_t Jpeg::ORDER[64];

bool isPng(const std::string& f) { return f.size() > 45 && !f.compare(0, 8, "\x89PNG\r\n\x1a\n"); }
bool isJpeg(const std::string& f) { return f.size() > 100 && !f.compare(0, 2, "\xFF\xD8"); }
}

bool size(const std::string& f, int& w, int& h) {
    if (isPng(f)) { const uint8_t* p = reinterpret_cast<const uint8_t*>(f.data()); w = int(big32(p + 16)); h = int(big32(p + 20)); return w > 0 && h > 0 && w < 20001 && h < 20001; }
    if (!isJpeg(f)) return false;
    Grey g;
    auto j = std::make_unique<Jpeg>(f, 1, 1, g);
    if (!j->read(true)) return false;
    w = j->w; h = j->h;
    return true;
}
bool read(const std::string& f, int w, int h, Grey& out) {
    w = std::max(1, w); h = std::max(1, h);
    if (isPng(f)) return readPng(f, w, h, out);
    return isJpeg(f) && std::make_unique<Jpeg>(f, w, h, out)->read(false);
}

std::vector<uint8_t> shown(const Grey& g, int w, int h) {
    static const uint8_t MESH[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int row = (w + 3) / 4;
    std::vector<uint8_t> o(size_t(row * h), 0);
    for (int y = 0; y < h; y++) {
        const uint8_t* p = &g.dots[size_t(int64_t(y) * g.h / h * g.w)];
        for (int x = 0; x < w; x++) {
            const int dark = 255 - p[int64_t(x) * g.w / w], v = (dark * 3 * 16 + 255 * MESH[y & 3][x & 3] + 128) / (255 * 16);
            o[size_t(y * row + x / 4)] = uint8_t(o[size_t(y * row + x / 4)] | std::min(v, 3) << (x & 3) * 2);
        }
    }
    return o;
}

std::string png(const uint8_t* dots, int w, int h, int row) {
    std::string raw;                                 // two bits a dot, the first one highest, and 3 is white
    for (int y = 0; y < h; y++) { raw += '\0'; for (int x = 0; x < w; x += 4) { uint8_t b = 0; for (int k = 0; k < 4; k++) b = uint8_t(b << 2 | (x + k < w ? 3 - (dots[y * row + (x + k) / 4] >> ((x + k) & 3) * 2 & 3) : 3)); raw += char(b); } }
    std::string z = "\x78\x01";
    uint32_t a = 1, b = 0;
    for (char c : raw) { a = (a + uint8_t(c)) % 65521; b = (b + a) % 65521; }
    // Packed simply: what's the same as the row above, or as the byte before, is said to be. In the codes that need no table.
    uint32_t hold = 0; int have = 0;
    auto put = [&](uint32_t v, int n) { hold |= v << have; have += n; while (have > 7) { z += char(hold); hold >>= 8; have -= 8; } };
    auto code = [&](uint32_t v, int n) { uint32_t r = 0; for (int i = 0; i < n; i++) r |= (v >> i & 1) << (n - 1 - i); put(r, n); };
    auto letter = [&](int s) { if (s < 144) code(uint32_t(0x30 + s), 8); else if (s < 256) code(uint32_t(0x190 + s - 144), 9); else if (s < 280) code(uint32_t(s - 256), 7); else code(uint32_t(0xC0 + s - 280), 8); };
    auto match = [&](size_t back, size_t n) {        // 3 to 258
        static const uint16_t L[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, B[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        int i = 28; while (L[i] > n) i--;
        letter(257 + i); put(uint32_t(n - L[i]), i < 8 || i == 28 ? 0 : i / 4 - 1);
        int j = 29; while (B[j] > back) j--;
        code(uint32_t(j), 5); put(uint32_t(back - B[j]), j < 4 ? 0 : j / 2 - 1);
    };
    put(1, 1); put(1, 2);
    const size_t up = size_t((w + 3) / 4 + 1);
    for (size_t i = 0; i < raw.size();) {
        size_t best = 0, from = 0;
        for (size_t back : {size_t(1), up}) { if (back > i) continue; size_t n = 0; while (n < 258 && i + n < raw.size() && raw[i + n] == raw[i + n - back]) n++; if (n > best) { best = n; from = back; } }
        if (best >= 3) { match(from, best); i += best; } else letter(uint8_t(raw[i++]));
    }
    letter(256);
    if (have) put(0, 8 - have);
    auto big = [](std::string& s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += char(v >> i); };
    big(z, b << 16 | a);
    std::string o = "\x89PNG\r\n\x1a\n";
    auto part = [&](const char* name, const std::string& data) { big(o, uint32_t(data.size())); const std::string t = name + data; o += t; big(o, crc32(reinterpret_cast<const uint8_t*>(t.data()), t.size())); };
    std::string head;
    big(head, uint32_t(w)); big(head, uint32_t(h));
    head += char(2); head += '\0'; head += '\0'; head += '\0'; head += '\0';
    part("IHDR", head); part("IDAT", z); part("IEND", "");
    return o;
}
}
