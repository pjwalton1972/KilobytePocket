// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Asks what Pascal's Graph unit draws on for anything at all, and checks that it stays where it should. Best with -fsanitize=address,undefined.
#include "../pocket5mx/pascal/canvas.h"
#include <cstdio>
#include <memory>
#include <vector>

static uint32_t seed = 3;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

int main() {
    auto c = std::make_unique<pascal::Canvas>();
    std::vector<uint8_t> image(90000);
    bool have = false;
    for (int t = 0; t < 6000; t++) {
        auto n = [] { const uint32_t r = rnd() % 16; return r == 0 ? int(int16_t(rnd())) : r < 3 ? -int(rnd() % 40) : int(rnd() % 660); };
        auto small = [] { return rnd() % 24 ? int(rnd() % 90) : int(rnd() & 0xFFFF); };
        auto angle = [] { return rnd() % 10 ? int(rnd() % 400) : int(rnd() & 0xFFFF); };
        switch (rnd() % 16) {
            case 0: c->line(n(), n() / 3, n(), n() / 3); break;
            case 1: c->bar(n(), n() / 3, n(), n() / 3); break;
            case 2: c->ellipse(n(), n() / 3, angle(), angle(), small(), small()); break;
            case 3: c->sector(n(), n() / 3, angle(), angle(), small(), small()); break;
            case 4: { int16_t p[14]; for (int16_t& v : p) v = int16_t(n() / 2); c->polygon(p, int(rnd() % 8), rnd() & 1); break; }
            case 5: if (!(rnd() & 7)) c->flood(n(), n() / 3, uint8_t(rnd() & 15)); break;
            case 6: c->font = int(rnd() % 5); c->size = 1 + int(rnd() % 10); c->upright = rnd() & 1; c->across = int(rnd() % 3); c->down = int(rnd() % 3); if (c->size > 4 && c->font == 0) c->size = 1; c->text(n(), n() / 3, "A \xDB word"); break;
            case 7: { const int a = n(), b = n() / 3, x = a + int(rnd() % 90), y = b + int(rnd() % 60); if (pascal::Canvas::imageSize(a, b, x, y) <= image.size()) { c->take(a, b, x, y, image.data()); have = true; } break; }
            case 8: if (have) c->give(n(), n() / 3, image.data(), int(rnd() % 5)); break;
            case 9: { const int a = int(rnd() % 640), b = int(rnd() % 240); c->view(a, b, a + int(rnd() % uint32_t(640 - a)), b + int(rnd() % uint32_t(240 - b)), rnd() & 3); break; }
            case 10: c->view(0, 0, 639, 239, true); break;
            case 11: c->ink = uint8_t(rnd() & 15); c->exclusive = !(rnd() & 7); c->wide = rnd() & 1 ? 3 : 1; c->pattern = rnd() & 1 ? 0xFFFF : uint16_t(rnd()); break;
            case 12: c->setFill(int(rnd() % 13), uint8_t(rnd() & 15)); break;
            case 13: c->put(n(), n(), uint8_t(rnd() & 15)); (void)c->get(n(), n()); break;
            default: c->rectangle(n(), n() / 3, n(), n() / 3);
        }
        if (c->from < 0 || c->to > 240) { puts("it's lost track of what's changed"); return 1; }
    }
    // Nothing goes outside where it's to be.
    c->reset(); c->view(100, 50, 200, 100, true); c->wide = 3;
    c->line(-500, -500, 900, 900); c->ellipse(50, 25, 0, 360, 90, 90); c->sector(0, 0, 20, 300, 300, 300); c->bar(-50, -50, 40, 500); c->text(-20, 0, "outside, some of it"); c->flood(10, 10, 15);
    c->view(0, 0, 639, 239, true);
    for (int y = 0; y < 240; y++) for (int x = 0; x < 640; x++) if (c->get(x, y) && (x < 100 || x > 200 || y < 50 || y > 100)) { printf("it drew at %d,%d\n", x, y); return 1; }
    puts("fine");
}
