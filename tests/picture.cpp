// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pictures: what's written comes back, and damaged ones do no harm. picture IN OUT.pgm W H: tries one.
#include "../pocket5mx/picture.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
static uint32_t seed = 7;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
int main(int argc, char** argv) {
    if (argc == 5) {
        std::ifstream f(argv[1], std::ios::binary);
        const std::string s{std::istreambuf_iterator<char>(f), {}};
        picture::Grey g; int w = 0, h = 0;
        const bool known = picture::size(s, w, h);
        if (!picture::read(s, atoi(argv[3]), atoi(argv[4]), g)) { printf("no (%d %d x %d)\n", known, w, h); return 1; }
        printf("%d x %d, as %d x %d\n", w, h, g.w, g.h);
        std::ofstream o(argv[2], std::ios::binary);
        o << "P5 " << g.w << " " << g.h << " 255\n"; o.write(reinterpret_cast<char*>(g.dots.data()), long(g.dots.size()));
        // And with a few bytes spoiled.
        for (int k = 0; k < 200; k++) { std::string t = s; for (int n = int(1 + rnd() % 5); n--;) t[rnd() % (rnd() % 2 ? t.size() : std::min<size_t>(t.size(), 700))] = char(rnd()); if (rnd() % 4 == 0) t.resize(rnd() % t.size()); picture::size(t, w, h); picture::read(t, 50, 50, g); }
        return 0;
    }
    for (int k = 0; k < 200; k++) {
        const int w = int(1 + rnd() % 130), h = int(1 + rnd() % 60), row = (w + 3) / 4;
        std::vector<uint8_t> d(size_t(row * h));
        for (auto& b : d) b = rnd() % 4 ? uint8_t(rnd() % 3 * 0x55) : uint8_t(rnd());
        const std::string s = picture::png(d.data(), w, h, row);
        picture::Grey g;
        int a = 0, b = 0;
        if (!picture::size(s, a, b) || a != w || b != h || !picture::read(s, 1000, 1000, g) || g.w != w || g.h != h) { puts("a sketch doesn't come back"); return 1; }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (g.dots[size_t(y * w + x)] != 255 - (d[size_t(y * row + x / 4)] >> (x & 3) * 2 & 3) * 85) { puts("a sketch comes back wrong"); return 1; }
        const auto o = picture::shown(g, w, h);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if ((o[size_t(y * row + x / 4)] ^ d[size_t(y * row + x / 4)]) >> (x & 3) * 2 & 3) { puts("a sketch is shown wrong"); return 1; }
        for (int n = 0; n < 5; n++) { std::string t = s; t[rnd() % t.size()] = char(rnd()); picture::read(t, 40, 40, g); }
    }
    puts("pictures come back");
}
