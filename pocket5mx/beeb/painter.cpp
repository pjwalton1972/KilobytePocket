// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "painter.h"
#include <algorithm>
#include <cstring>

extern "C" const uint8_t beebLetters[];

namespace beeb {
namespace {
inline uint32_t mix(uint32_t h, uint32_t v) { h = (h ^ v) * 0x01000193u; return h ^ h >> 15; }
int perChar(const Look& l) { return l.control & 16 ? 8 : 16; }        // dots
// Where the 6845's looking, in eights of bytes.
uint32_t cellAt(uint32_t ma, int wrap) {
    static const uint16_t LENGTHS[4] = {0x800, 0x400, 0xA00, 0x500};
    ma &= 0x1FFF;
    return (ma & 0x1000 ? ma - LENGTHS[wrap] : ma) & 0xFFF;
}
uint8_t meant(const Look& l, int i) { const uint8_t c = l.palette[i]; return (c & 8 && l.control & 1 ? c ^ 7 : c) & 7; }
}

// Up to four colours each have a shade of their own, in order of brightness. More have to be made of dots.
void Painter::shades(uint8_t which) {
    static const uint8_t ORDER[8] = {0, 4, 1, 5, 2, 6, 3, 7}, LEVEL[8] = {0, 4, 8, 10, 2, 6, 9, 12};
    int n = 0;
    for (int c = 0; c < 8; c++) n += which >> c & 1;
    int k = 0;
    for (int c : ORDER) for (int odd = 0; odd < 2; odd++) {
        int a, b;
        if (n <= 4) {
            static const uint8_t SPREAD[5][4] = {{0}, {0}, {0, 3}, {0, 2, 3}, {0, 1, 2, 3}};
            a = b = n == 1 ? (c ? 3 : 0) : SPREAD[n][std::min(k, 3)];
            if (odd) k += which >> c & 1;
        } else {
            const int w = LEVEL[c] >> 2, f = LEVEL[c] & 3;
            a = w + (f > (odd ? 2 : 0)); b = w + (f > (odd ? 0 : 1));
            if (f == 1 && !odd) b = w;
        }
        if (!light) { a = 3 - a; b = 3 - b; }
        tone[odd][c] = uint8_t((a | b << 2) * 0x11);
    }
    static const uint8_t WORDS[8] = {0, 2, 2, 3, 2, 2, 3, 3}, BEHIND[8] = {0, 1, 2, 2, 1, 1, 2, 3};
    for (int f = 0; f < 8; f++) for (int b = 0; b < 8; b++) {
        const int back = BEHIND[b]; int front = b ? BEHIND[f] : WORDS[f];
        if (f != b && std::abs(front - back) < 2) front = back >= 2 ? 0 : 3;
        for (int v = 0; v < 4; v++) { const int s = back + ((front - back) * v + (front > back ? 1 : -1)) / 3; teletextTones[f][b][v] = uint8_t(light ? s : 3 - s); }
    }
    colours = which;
    for (auto& t : tables) t.ready = false;
}

Painter::Table& Painter::table(const Look& l) {
    Table* oldest = &tables[0];
    for (auto& t : tables) {
        if (t.ready && t.look == l) { t.used = ++uses; return t; }
        if (!t.ready || (oldest->ready && t.used < oldest->used)) oldest = &t;
    }
    Table& t = *oldest;
    t.look = l; t.ready = true; t.used = ++uses;
    const int dots = 8 >> (l.control >> 2 & 3), n = perChar(l) / dots;           // of each point; and how many points there are
    uint32_t pattern[2][16];
    for (int odd = 0; odd < 2; odd++) for (int i = 0; i < 16; i++) pattern[odd][i] = tone[odd][meant(l, i)] * 0x01010101u;
    const uint32_t first = dots == 16 ? ~0u : (1u << dots * 2) - 1;
    for (uint32_t b = 0; b < 256; b++) {
        uint32_t even = 0, odd = 0, s = b, m = first;
        for (int i = 0; i < n; i++, m <<= dots * 2, s = s << 1 | 1) {
            const uint32_t k = (s >> 4 & 8) | (s >> 3 & 4) | (s >> 2 & 2) | (s >> 1 & 1);
            even |= pattern[0][k] & m; odd |= pattern[1][k] & m;
        }
        t.words[0][b] = even; t.words[1][b] = odd;
    }
    return t;
}

// One row of mode 7, whose top line's y. skip: how many of its lines there isn't room for, from the top, where most letters have nothing.
bool Painter::teletext(Machine& m, const Field::Row& r, int n, int y, int skip, uint8_t* out, bool on) {
    int f = 7, b = 0, set = 0, heldSet = 0;
    uint8_t held = 32;
    bool pictures = false, apart = false, hold = false, tall = false, flash = false, any = false, blinks = false;
    const bool below = lower[n];
    const int across = std::min<int>(r.across, 40), lines = std::min<int>(r.lines, 10);
    uint32_t* const base = reinterpret_cast<uint32_t*>(out) + std::max(0, (40 - across) / 2);
    for (int x = 0; x < across; x++) {
        const uint32_t ma = r.start + uint32_t(x);
        uint8_t c = m.memory[ma & 0x2000 ? 0x3C00 | (ma & 0x800) << 3 | (ma & 0x3FF) : cellAt(ma, m.shown.wrap) << 3] & 127;
        int ink = f, letters = set;
        const bool wasTall = tall, wasFlash = flash;
        bool holdEnds = false, forget = false;
        if (c < 32) {
            switch (c) {
                case 1: case 2: case 3: case 4: case 5: case 6: case 7: pictures = false; f = c; set = 0; forget = true; break;
                case 8: flash = blinks = true; break;
                case 9: flash = false; break;
                case 12: if (tall) { tall = false; held = 0; } break;
                case 13: if (!tall) { tall = any = true; held = 0; } break;
                case 17: case 18: case 19: case 20: case 21: case 22: case 23: pictures = true; f = c & 7; set = apart ? 2 : 1; break;
                case 24: f = ink = b; break;
                case 25: if (pictures) set = 1; apart = false; break;
                case 26: if (pictures) set = 2; apart = true; break;
                case 28: b = 0; break;
                case 29: b = f; break;
                case 30: hold = true; break;
                case 31: holdEnds = true; break;
            }
            if (hold) { c = held & 32 ? held : 32; letters = heldSet; } else c = 32;
            if (wasTall != tall) c = 32;
            if (!hold || !pictures) held = 32;
        } else if (pictures && c & 32) { held = c; heldSet = letters; }
        const uint8_t* tones = teletextTones[ink][b];
        const uint32_t back = tones[0] * 0x55555555u;
        const bool blank = c == 32 || (wasFlash && !on) || (!tall && below);
        const uint32_t* from = reinterpret_cast<const uint32_t*>(beebLetters) + (letters * 96 + c - 32) * 10;
        const uint32_t d1 = (tones[0] ^ tones[1]) * 0x55555555u, d2 = (tones[0] ^ tones[2]) * 0x55555555u, d3 = (tones[0] ^ tones[3]) * 0x55555555u;
        for (int l = skip; l < lines; l++) {
            const int at = y + l - skip;
            if (at < 0 || at >= TALL) continue;
            uint32_t w = back;
            if (!blank) {
                const uint32_t v = from[wasTall ? (l >> 1) + (below ? 5 : 0) : l];
                if (v) {
                    const uint32_t lo = v & 0x55555555u, hi = v >> 1 & 0x55555555u;
                    const uint32_t all = lo & hi, one = lo ^ all, two = hi ^ all;
                    w ^= ((all | all << 1) & d3) ^ ((two | two << 1) & d2) ^ ((one | one << 1) & d1);
                }
            }
            base[at * (LINE / 4) + x] = w;
        }
        if (holdEnds) { hold = false; held = 32; }
        if (forget) held = 32;
    }
    flashes[n] = blinks;
    return any && !below;
}

void Painter::show(Machine& m, uint8_t* out, bool everything) {
    const Field& f = m.shown;
    const int n = f.nRows;
    // Which colours there are, and how it's all arranged.
    uint8_t which = 0;
    for (int i = 0; i < f.nChanges; i++) if (!(f.changes[i].look.control & 2)) {
        const Look& l = f.changes[i].look;
        for (int k = 0; k < 16; k++) which |= uint8_t(1 << meant(l, k));
    }
    if (light != lightWas || everything) { lightWas = light; colours = 0; shape = 0; }
    if (!which) which = 1;
    if (which != colours) { shades(which); memset(was, 0, sizeof was); }

    const int first = n ? f.rows[0].line : 0, total = n ? f.rows[n - 1].line + f.rows[n - 1].lines - first : 0;
    const int spare = std::max(0, total - TALL), drop = std::min(spare, 16), top = spare ? -(spare - drop) / 2 : (TALL - total) / 2;
    const uint8_t black = uint8_t((light ? 0 : 3) * 0x55);
    int16_t ys[Field::ROWS]; uint8_t drops[Field::ROWS];
    uint32_t h = 1;
    for (int i = 0, gone = 0; i < n; i++) {
        const int next = (i + 1) * drop / n;
        ys[i] = int16_t(top + f.rows[i].line - first - gone);
        drops[i] = uint8_t(std::min(next - gone, f.rows[i].lines - 1));
        gone = next;
        h = mix(h, uint32_t(ys[i]) << 16 | uint32_t(f.rows[i].lines) << 8 | f.rows[i].across);
    }
    if (h != shape) { shape = h; memset(out, black, LINE * TALL); memset(was, 0, sizeof was); memset(lower, 0, sizeof lower); }

    const bool on = (m.fields & 63) >= 16, turned = on != flashWas;
    flashWas = on;
    int change = 0, last = -1;                       // last: whose table's to hand
    const Table* t = nullptr;
    for (int i = 0; i < n; i++) {
        const Field::Row& r = f.rows[i];
        // Which looks it has, and from which of its lines.
        while (change + 1 < f.nChanges && f.changes[change + 1].line <= r.line) change++;
        int looks = change; uint32_t sum = mix(uint32_t(r.start) << 8 | (r.mode & 0x33), f.wrap);
        for (int k = change; k < f.nChanges && (k == change || f.changes[k].line < r.line + r.lines); k++) {
            looks = k;
            const Look& l = f.changes[k].look;
            sum = mix(sum, uint32_t(k == change ? 0 : f.changes[k].line - r.line) << 8 | l.control);
            uint32_t p[4]; memcpy(p, l.palette, 16);
            for (uint32_t w : p) sum = mix(sum, w);
        }
        sum |= 1;
        const Look& look = f.changes[change].look;
        const bool same = sum == was[i];
        was[i] = sum;
        const int y = ys[i], lines = r.lines, less = drops[i];
        uint8_t* const row = out + y * LINE;
        const bool hidden = (r.mode & 0x30) == 0x30;
        const uint16_t cursorNow = r.cursor;
        auto cursor = [&] {                          // where it is
            if (r.cursor == 0xFFFF) return;
            const int w = perChar(look) / 4, left = look.control & 2 ? std::max(0, (40 - r.across) / 2) * 4 : std::max(0, (LINE - r.across * w) / 2) & ~3;
            static const uint8_t BITS[4] = {0x80, 0x40, 0x20, 0x20};
            for (int c = 0; c < 4; c++) if (look.control & BITS[c]) {
                const int x = left + (r.cursor + c - (look.control & 2 ? 1 : 0)) * w;       // teletext's letters are one behind it
                if (x < 0 || x + w > LINE) continue;
                for (int l = f.cursorTop; l <= f.cursorBottom && l < lines; l++) {
                    const int at = look.control & 2 ? y + l - less : y + std::min(l, lines - less - 1);
                    if (at < 0 || at >= TALL || (l > f.cursorTop && l >= lines - less && !(look.control & 2))) continue;
                    for (int k = 0; k < w; k++) out[at * LINE + x + k] ^= 0xFF;
                }
            }
        };

        if (look.control & 2 && !hidden) {
            bool again = !same || (turned && flashes[i]) || cursorNow != cursorWas[i];
            if (!again) for (int c = 0; c < r.across && !again; c++) {
                const uint32_t ma = r.start + uint32_t(c);
                const uint32_t cell = ma & 0x2000 ? (0x3C00 | (ma & 0x800) << 3 | (ma & 0x3FF)) >> 3 : cellAt(ma, f.wrap);
                again = !m.touched[cell];
                if (ma & 0x2000) c += 7 - int(ma & 7);
            }
            cursorWas[i] = cursorNow;
            if (!again) continue;
            const bool next = teletext(m, r, i, y, less, out, on);
            if (i + 1 < n && lower[i + 1] != next) { lower[i + 1] = next; was[i + 1] = 0; }
            cursor();
            continue;
        }
        if (i + 1 < Field::ROWS) lower[i + 1] = false;

        const int w = perChar(look) / 4, across = std::min<int>(r.across, LINE / w), left = ((LINE - across * w) / 2) & ~3;
        if (hidden) { if (!same) for (int l = 0; l < lines - less; l++) if (y + l >= 0 && y + l < TALL) memset(row + l * LINE, black, LINE); continue; }
        if (cursorWas[i] != cursorNow || (cursorNow != 0xFFFF && !same)) {
            for (uint16_t c : {cursorWas[i], cursorNow}) if (c != 0xFFFF) for (uint32_t k = 0; k < 4; k++) m.touched[cellAt(r.start + c + k, f.wrap)] = 0;
        }
        else if (cursorNow != 0xFFFF) {              // it's all of it or none
            bool any = false;
            for (uint32_t k = 0; k < 4; k++) any |= !m.touched[cellAt(r.start + cursorNow + k, f.wrap)];
            if (any) for (uint32_t k = 0; k < 4; k++) m.touched[cellAt(r.start + cursorNow + k, f.wrap)] = 0;
        }
        cursorWas[i] = cursorNow;

        if (last != change) { t = &table(look); last = change; }
        const bool plain = looks == change && lines - less >= 7 && lines >= 8 && y >= 0 && y + lines - less <= TALL && (r.mode & 3) != 3 && !(r.start & 0x2000);
        bool blotted = false;                        // whether the cursor's been drawn over
        // A piece at a time, up to where the memory goes round.
        for (int c = 0; c < across;) {
            const uint32_t from = r.start + uint32_t(c), cell = cellAt(from, f.wrap);
            const int k = std::min<int>(across - c, int(0x1000 - (from & 0xFFF)));
            const uint8_t* s = m.memory + (cell << 3);
            uint8_t* touched = m.touched + cell;
            uint8_t* o = row + left + c * w;
            if (plain) {
                const uint32_t *even = t->words[y & 1], *odd = t->words[~y & 1];
                const bool merge = lines == 8 && less;
                for (int j = 0; j < k; j++, s += 8, o += w) {
                    if (same) { if (touched[j]) { if (!((j | int(cell)) & 3)) while (j + 4 < k) { uint32_t four; memcpy(&four, touched + j, 4); if (four != 0x01010101) break; j += 4; s += 32; o += w * 4; } if (touched[j]) continue; } }
                    blotted |= cursorNow != 0xFFFF && uint32_t(c + j - cursorNow) < 4;
                    if (lines > 8 && same) for (int l = 8; l < lines - less; l++) memset(o + l * LINE, black, size_t(w));        // where the cursor was
                    if (w == 2) {
                        #define PUT(l, v) *reinterpret_cast<uint16_t*>(o + (l) * LINE) = uint16_t(v)
                        PUT(0, even[s[0]]); PUT(1, odd[s[1]]); PUT(2, even[s[2]]); PUT(3, odd[s[3]]); PUT(4, even[s[4]]); PUT(5, odd[s[5]]);
                        if (!merge) { PUT(6, even[s[6]]); PUT(7, odd[s[7]]); }
                        // Two lines in one: whatever's on either of them, so that no letter loses its foot.
                        else PUT(6, light ? even[s[6]] | even[s[7]] : even[s[6]] & even[s[7]]);
                        #undef PUT
                    } else {
                        #define PUT(l, v) *reinterpret_cast<uint32_t*>(o + (l) * LINE) = v
                        PUT(0, even[s[0]]); PUT(1, odd[s[1]]); PUT(2, even[s[2]]); PUT(3, odd[s[3]]); PUT(4, even[s[4]]); PUT(5, odd[s[5]]);
                        if (!merge) { PUT(6, even[s[6]]); PUT(7, odd[s[7]]); }
                        else PUT(6, light ? even[s[6]] | even[s[7]] : even[s[6]] & even[s[7]]);
                        #undef PUT
                    }
                }
                if (!same) for (int l = 8; l < lines - less; l++) memset(row + left + c * w + l * LINE, black, size_t(k * w));
            } else {
                bool any = !same;
                for (int j = 0; j < k && !any; j++) any = !touched[j];
                if (any) {
                    blotted = true;
                    int l = 0;
                    for (int q = change; q <= looks; q++) {
                        const int until = q == looks ? lines - less : std::min<int>(lines - less, f.changes[q + 1].line - r.line);
                        const Look& lk = f.changes[q].look;
                        const Table& tt = table(lk);
                        last = -1;
                        const int ww = perChar(lk) / 4;
                        for (; l < until; l++) {
                            if (y + l < 0 || y + l >= TALL) continue;
                            uint8_t* to = row + l * LINE + left + c * w;
                            if (l & 8) { memset(to, black, size_t(k * w)); continue; }
                            const uint32_t* words = tt.words[(y + l) & 1];
                            const uint8_t* p = s + ((r.mode & 3) == 3 ? (l & 3) << 1 : l & 7);
                            if (ww != w) {}          // it's gone from slow to fast part of the way down a row, which can't be shown
                            else if (w == 2) for (int j = 0; j < k; j++, p += 8) reinterpret_cast<uint16_t*>(to)[j] = uint16_t(words[*p]);
                            else for (int j = 0; j < k; j++, p += 8) reinterpret_cast<uint32_t*>(to)[j] = words[*p];
                        }
                    }
                }
            }
            c += k;
        }
        if (cursorNow != 0xFFFF && blotted) {
            // It may only be part of it that was, so all of it's drawn again first.
            cursor();
        }
    }
    // It's all been seen to.
    int page = -1;
    for (int i = 0; i < n; i++) {
        const Field::Row& r = f.rows[i];
        if (r.start & 0x2000) { if (page == (r.start & 0x800)) continue; page = r.start & 0x800; memset(m.touched + ((0x3C00 | (r.start & 0x800) << 3) >> 3), 1, 128); continue; }
        for (int c = 0; c < r.across;) {
            const uint32_t from = r.start + uint32_t(c);
            const int k = std::min<int>(r.across - c, int(0x1000 - (from & 0xFFF)));
            const uint32_t cell = cellAt(from, f.wrap);
            memset(m.touched + cell, 1, size_t(k));
            c += k;
        }
    }
}
}
