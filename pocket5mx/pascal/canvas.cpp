// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "canvas.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>
#include "letters.h"
#include "../../core/font8x8.inc"

namespace pascal {
const uint8_t* const LETTERS = FONT8;
namespace {
const uint8_t FILLS[12][8] = {{0}, {255, 255, 255, 255, 255, 255, 255, 255}, {255, 255, 0, 0, 255, 255, 0, 0}, {1, 2, 4, 8, 16, 32, 64, 128}, {0xE0, 0xC1, 0x83, 7, 14, 28, 0x38, 0x70}, {0xF0, 0x78, 0x3C, 0x1E, 0x0F, 0x87, 0xC3, 0xE1},
    {0xA5, 0xD2, 0x69, 0xB4, 0x5A, 0x2D, 0x96, 0x4B}, {255, 0x88, 0x88, 0x88, 255, 0x88, 0x88, 0x88}, {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}, {0xCC, 0x33, 0xCC, 0x33, 0xCC, 0x33, 0xCC, 0x33}, {0x80, 0, 8, 0, 0x80, 0, 8, 0}, {0x88, 0, 0x22, 0, 0x88, 0, 0x22, 0}};
uint32_t root(uint64_t v) { uint64_t r = 0, b = uint64_t(1) << 62; while (b > v) b >>= 2; for (; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; } return uint32_t(r); }
}

void Canvas::reset() {
    vx0 = vy0 = 0; vx1 = W - 1; vy1 = H - 1; clip = true;
    x = y = 0; ink = 15; back = 0; style = 0; wide = 1; pattern = 0xFFFF; exclusive = false;
    setFill(1, 15);
    font = 0; upright = 0; size = 1; across = 0; down = 2;
    clear();
}
void Canvas::setFill(int f, uint8_t c) { fill = f; fillInk = c; if (f >= 0 && f < 12) memcpy(fillPattern, FILLS[f], 8); }

void Canvas::solid(int a, int b, int py, uint8_t c) {
    uint8_t* row = dots + py * LINE;
    if (a & 1) { row[a / 2] = uint8_t((row[a / 2] & 15) | c << 4); a++; }
    if (!(b & 1) && b >= a) { row[b / 2] = uint8_t((row[b / 2] & 240) | c); b--; }
    if (b > a) memset(row + a / 2, c * 17, size_t((b - a + 1) / 2));
    if (py < from) from = py;
    if (py >= to) to = py + 1;
}
void Canvas::span(int a, int b, int py) {
    if (a > b) std::swap(a, b);
    a += vx0; b += vx0; py += vy0;
    a = std::max(a, clip ? std::max(0, vx0) : 0); b = std::min(b, clip ? std::min(W - 1, vx1) : W - 1);
    if (a > b || py < 0 || py >= H || (clip && (py < vy0 || py > vy1))) return;
    const uint8_t p = fillPattern[py & 7];
    if (p == 255 || !p) { solid(a, b, py, p ? fillInk : back); return; }
    for (int i = a; i <= b; i++) set(i, py, p >> (7 - (i & 7)) & 1 ? fillInk : back);
}
void Canvas::bar(int a, int b, int c, int d) { if (b > d) std::swap(b, d); b = std::max(b, -vy0); d = std::min(d, H - vy0); for (; b <= d; b++) span(a, c, b); }

void Canvas::one(int a, int b, int c, int d) {
    if (b == d && pattern == 0xFFFF && !exclusive) {          // most of them go straight across
        if (a > c) std::swap(a, c);
        a = std::max(a + vx0, clip ? std::max(0, vx0) : 0); c = std::min(c + vx0, clip ? std::min(W - 1, vx1) : W - 1); b += vy0;
        if (a <= c && b >= 0 && b < H && (!clip || (b >= vy0 && b <= vy1))) solid(a, c, b, ink);
        return;
    }
    // One that's far longer than the screen isn't followed all the way: only as far as could matter.
    constexpr int FAR = 5000;
    a = std::clamp(a, -FAR, FAR); b = std::clamp(b, -FAR, FAR); c = std::clamp(c, -FAR, FAR); d = std::clamp(d, -FAR, FAR);
    const int dx = std::abs(c - a), dy = -std::abs(d - b), sx = a < c ? 1 : -1, sy = b < d ? 1 : -1;
    int e = dx + dy, n = 0;
    for (;;) {
        if (pattern >> (n++ & 15) & 1) dot(a, b);
        if (a == c && b == d) return;
        const int f = 2 * e;
        if (f >= dy) { e += dy; a += sx; }
        if (f <= dx) { e += dx; b += sy; }
    }
}
void Canvas::line(int a, int b, int c, int d) {
    one(a, b, c, d);
    if (wide < 3) return;
    if (std::abs(c - a) >= std::abs(d - b)) { one(a, b - 1, c, d - 1); one(a, b + 1, c, d + 1); } else { one(a - 1, b, c - 1, d); one(a + 1, b, c + 1, d); }
}

namespace {
// Whether something in one direction from the middle is between two angles, which go round the other way from a clock.
struct Between {
    bool all, more; int64_t ax, ay, bx, by;
    Between(int start, int stop, int rx, int ry) {
        const int n = ((stop - start) % 360 + 360) % 360;
        all = stop - start >= 360 || stop - start <= -360 || (n == 0 && stop != start);
        more = n > 180;
        const double k = 3.14159265358979 / 180;
        ax = int64_t(cos(start * k) * 65536 * rx); ay = int64_t(-sin(start * k) * 65536 * ry);
        bx = int64_t(cos(stop * k) * 65536 * rx); by = int64_t(-sin(stop * k) * 65536 * ry);
    }
    bool operator()(int x, int y) const {
        if (all) return true;
        const bool past = ax * y - ay * x <= 0, before = bx * y - by * x >= 0;            // (y goes down)
        return more ? past || before : past && before;
    }
};
}

void Canvas::ellipse(int cx, int cy, int start, int stop, int rx, int ry) {
    rx = std::clamp(rx, 0, 2000); ry = std::clamp(ry, 0, 2000);
    const Between in(start, stop, rx, ry);
    const double k = 3.14159265358979 / 180;
    arcAt = {cx, cy, cx + int(std::lround(cos(start * k) * rx)), cy - int(std::lround(sin(start * k) * ry)), cx + int(std::lround(cos(stop * k) * rx)), cy - int(std::lround(sin(stop * k) * ry))};
    const uint16_t was = pattern;
    auto four = [&](int dx, int dy) {
        auto p = [&](int ax, int ay) { if (!in(ax, ay)) return; dot(cx + ax, cy + ay); if (wide >= 3) { if (std::abs(ax) * ry > std::abs(ay) * rx) { dot(cx + ax - 1, cy + ay); dot(cx + ax + 1, cy + ay); } else { dot(cx + ax, cy + ay - 1); dot(cx + ax, cy + ay + 1); } } };
        p(dx, dy);
        if (dx) p(-dx, dy);
        if (dy) p(dx, -dy);
        if (dx && dy) p(-dx, -dy);
    };
    // The edge is where each row's half width is, and there's no gap between that and the next one's.
    int last = -1;
    for (int dy = ry; dy >= 0; dy--) {
        const int w = ry ? int((uint64_t(root(uint64_t(int64_t(ry) * ry - int64_t(dy) * dy) << 16)) * uint64_t(rx) / uint64_t(ry) + 128) >> 8) : rx;
        for (int i = std::min(last + 1, w); i <= w; i++) four(i, dy);
        last = w;
    }
    pattern = was;
}
void Canvas::sector(int cx, int cy, int start, int stop, int rx, int ry) {
    rx = std::clamp(rx, 0, 2000); ry = std::clamp(ry, 0, 2000);
    const Between in(start, stop, rx, ry);
    for (int dy = -ry; dy <= ry; dy++) {
        if (cy + dy + vy0 < 0 || cy + dy + vy0 >= H) continue;
        const int w = ry ? int((uint64_t(root(uint64_t(int64_t(ry) * ry - int64_t(dy) * dy) << 16)) * uint64_t(rx) / uint64_t(ry) + 128) >> 8) : rx;
        if (in.all) { span(cx - w, cx + w, cy + dy); continue; }
        const int a = std::max(-w, -cx - vx0 - 1), b = std::min(w, W - cx - vx0);
        for (int i = a; i <= b;) { while (i <= b && !in(i, dy)) i++; const int s = i; while (i <= b && in(i, dy)) i++; if (i > s) span(cx + s, cx + i - 1, cy + dy); }
    }
    ellipse(cx, cy, start, stop, rx, ry);
    if (!in.all) { line(cx, cy, arcAt.x0, arcAt.y0); line(cx, cy, arcAt.x1, arcAt.y1); }
}

void Canvas::polygon(const int16_t* p, int n, bool filled) {
    if (n < 1) return;
    if (filled) {
        int lo = 32767, hi = -32768;
        for (int i = 0; i < n; i++) { lo = std::min<int>(lo, p[i * 2 + 1]); hi = std::max<int>(hi, p[i * 2 + 1]); }
        lo = std::max(lo, -vy0); hi = std::min(hi, H - 1 - vy0);
        std::vector<int> at;
        for (int r = lo; r <= hi; r++) {
            at.clear();
            for (int i = 0; i < n; i++) {
                const int j = (i + 1) % n, ax = p[i * 2], ay = p[i * 2 + 1], bx = p[j * 2], by = p[j * 2 + 1];
                if ((ay <= r) != (by <= r)) at.push_back(ax + int((int64_t(r - ay) * (bx - ax)) / (by - ay)));
            }
            std::sort(at.begin(), at.end());
            for (size_t i = 0; i + 1 < at.size(); i += 2) span(at[i], at[i + 1], r);
        }
    }
    for (int i = 0; i + 1 < n; i++) line(p[i * 2], p[i * 2 + 1], p[i * 2 + 2], p[i * 2 + 3]);
    if (filled) line(p[n * 2 - 2], p[n * 2 - 1], p[0], p[1]);
}

bool Canvas::flood(int px, int py, uint8_t border) {
    px += vx0; py += vy0;
    if (!seen(px, py)) return true;
    const int x0 = clip ? std::max(0, vx0) : 0, x1 = clip ? std::min(W - 1, vx1) : W - 1, y0 = clip ? std::max(0, vy0) : 0, y1 = clip ? std::min(H - 1, vy1) : H - 1;
    std::unique_ptr<uint8_t[]> done(new (std::nothrow) uint8_t[W / 8 * H]);
    if (!done) return false;
    memset(done.get(), 0, W / 8 * H);
    auto open = [&](int a, int b) { return !(done[size_t(b * (W / 8) + a / 8)] >> (a & 7) & 1) && (dots[b * LINE + a / 2] >> (a & 1) * 4 & 15) != border; };
    std::vector<uint32_t> left;
    left.push_back(uint32_t(py) << 16 | uint32_t(px));
    while (!left.empty()) {
        const uint32_t v = left.back(); left.pop_back();
        const int b = int(v >> 16); int a = int(v & 0xFFFF);
        if (!open(a, b)) continue;
        while (a > x0 && open(a - 1, b)) a--;
        const int first = a;
        bool up = false, under = false;
        for (; a <= x1 && open(a, b); a++) {
            done[size_t(b * (W / 8) + a / 8)] |= uint8_t(1 << (a & 7));
            if (b > y0) { const bool o = open(a, b - 1); if (o && !up) left.push_back(uint32_t(b - 1) << 16 | uint32_t(a)); up = o; }
            if (b < y1) { const bool o = open(a, b + 1); if (o && !under) left.push_back(uint32_t(b + 1) << 16 | uint32_t(a)); under = o; }
        }
        if (left.size() > 20000) return false;
        // It isn't filled in until the end, as what it's filled with may look like the border.
        (void)first;
    }
    for (int b = y0; b <= y1; b++) for (int a = x0; a <= x1; a++) if (done[size_t(b * (W / 8) + a / 8)] >> (a & 7) & 1) set(a, b, fillPattern[b & 7] >> (7 - (a & 7)) & 1 ? fillInk : back);
    return true;
}

// The others that there were are drawn with lines, and size 4 of those is about 32 dots high.
int Canvas::scale() const { static const uint8_t S[11] = {4, 2, 3, 3, 4, 5, 7, 8, 10, 12, 16}; return std::max(1, font == 0 ? size : font == 2 ? (size + 2) / 4 : int(S[std::clamp(size, 0, 10)])); }

void Canvas::text(int px, int py, const std::string& s) {
    const int k = scale(), w = wideText(s), t = tallText();
    if (!upright) { px -= across == 1 ? w / 2 : across == 2 ? w : 0; py -= down == 1 ? t / 2 : down == 0 ? t : 0; }
    else { px -= across == 1 ? t / 2 : across == 2 ? t : 0; py += down == 1 ? w / 2 : down == 2 ? w : 0; }
    for (size_t i = 0; i < s.size(); i++) {
        const uint8_t* g = LETTERS + uint8_t(s[i]) * 8;
        for (int b = 0; b < 8; b++) for (int a = 0; a < 8; a++) if (g[b] >> (7 - a) & 1) {
            for (int j = 0; j < k; j++) for (int q = 0; q < k; q++) {
                const int along = int(i) * 8 * k + a * k + q, out = b * k + j;
                if (upright) dot(px + out, py - along); else dot(px + along, py + out);
            }
        }
    }
}

void Canvas::take(int a, int b, int c, int d, uint8_t* o) const {
    if (a > c) std::swap(a, c);
    if (b > d) std::swap(b, d);
    const uint16_t head[3] = {uint16_t(c - a), uint16_t(d - b), 0};
    memcpy(o, head, 6); o += 6;
    for (int j = b; j <= d; j++) for (int i = a; i <= c; i += 2) *o++ = uint8_t(get(i, j) | (i < c ? get(i + 1, j) << 4 : 0));
}
void Canvas::give(int a, int b, const uint8_t* f, int how) {
    uint16_t head[3];
    memcpy(head, f, 6); f += 6;
    for (int j = 0; j <= head[1]; j++) for (int i = 0; i <= head[0]; i++) {
        uint8_t v = i & 1 ? *f++ >> 4 : *f & 15;
        if (i == head[0] && !(i & 1)) f++;
        const int px = a + i + vx0, py = b + j + vy0;
        if (!seen(px, py)) continue;
        const uint8_t was = dots[py * LINE + px / 2] >> (px & 1) * 4 & 15;
        switch (how) { case 1: v ^= was; break; case 2: v |= was; break; case 3: v &= was; break; case 4: v = ~v & 15; break; }
        set(px, py, v);
    }
}
}
