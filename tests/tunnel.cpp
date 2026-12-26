// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The two halves of the web server's encryption, against each other and against someone in the middle. "tunnel vector" prints
// what fixed numbers give, for tests/server.py to compare with the server's own and with Python's.
#include "../pocket5mx/tunnel.h"
#include <cstdio>
#include <cstdlib>
static void need(bool ok, const char* what) { if (!ok) { printf("wrong: %s\n", what); exit(1); } }
static void hex(const std::string& s) { for (char c : s) printf("%02x", uint8_t(c)); puts(""); }

int main(int argc, char**) {
    uint8_t a[32], b[32];
    for (int i = 0; i < 32; i++) { a[i] = uint8_t(i + 1); b[i] = uint8_t(200 - i); }
    const Pass p = pairing("abcd-efgh jkm2"), q = pairing("ABCDEFGHJKM3");
    need(p.id.size() == 8 && p.key == pairing(" ABCD EFGH JKM2").key && p.key != q.key, "a code");
    need(pairing("0123-4567-89ab").key == pairing("oi23 4567 89AB").key, "letters like numbers");
    need(pairing("ABCD").id.empty() && pairing("ABCDEFGHJKM2X").id.empty() && pairing("ABCDEFGHJKMU").id.empty(), "what isn't one");
    Tunnel x, y;
    const std::string s = x.start(p, a), r = y.answer(s, p.key, b);
    need(!r.empty() && y.ready(), "answering");
    { std::string bad = r; for (size_t i = 0; i < bad.size(); i++) { bad = r; bad[i] ^= 4; need(!x.finish(bad), "a changed answer"); } }
    need(x.finish(r) && x.ready(), "finishing");
    need(x.own().id == y.own().id && x.own().key == y.own().key && x.own().id.size() == 8 && x.own().key.size() == 32, "the same secret");
    if (argc > 1) { hex(s); hex(r); hex(x.own().id + x.own().key); hex(x.seal("hello")); hex(x.seal("")); hex(y.seal("and hello")); return 0; }
    std::string o, last;
    for (int i = 0; i < 2000; i++) {
        const std::string m(size_t(rand() % 700), char(i)), c = x.seal(m);
        if (i % 7 == 0) continue;                    // lost
        std::string bad = c; bad[size_t(rand()) % bad.size()] ^= char(1 << rand() % 8);
        need(!y.open(bad, o), "a changed piece");
        need(y.open(c, o) && o == m, "a piece");
        need(!y.open(c, o), "the same one again");
        if (!last.empty()) need(!y.open(last, o), "an old one");
        need(!x.open(c, o), "its own, back again");
        last = c;
    }
    Tunnel z;
    need(z.answer(x.start(p, a), q.key, b).empty() && !z.ready(), "the wrong code");
    for (size_t i = 0; i < 56; i++) { std::string t = x.start(p, a); t[i] ^= 1; need(z.answer(t, p.key, b).empty(), "a changed start"); }
    need(!z.open(last, o), "one that isn't on");
    puts("the tunnel holds");
}
