// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The mail on the card: post CARD.img. Whether it's all there when it's read back, and rubbish from the server does no harm.
#include "../pocket5mx/fat.h"
#include "../pocket5mx/hardware.h"
#include "../pocket5mx/post.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

static uint32_t seed = 5;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static std::vector<uint8_t> disk;
static bool sector(uint32_t n, uint8_t* p, bool write) {
    if ((uint64_t(n) + 1) * 512 > disk.size()) return false;
    if (write) memcpy(&disk[n * 512], p, 512); else memcpy(p, &disk[n * 512], 512);
    return true;
}
namespace hw {
static uint8_t dots[LINE * HEIGHT];
uint8_t* screen = dots;
void rest() {}
bool tick() { return true; }
uint32_t clock() { return 851537200; }
void setClock(uint32_t) {}
void keys(uint8_t c[8]) { memset(c, 0, 8); }
bool off(uint32_t) { return false; }
void beep(uint32_t) {}
uint32_t ticks() { return 0; }
bool charging() { return true; }
bool penDown() { return false; }
bool pen(int&, int&) { return false; }
}
static int bad = 0;
static void is(const char* what, const std::string& got, const std::string& want) { if (got != want) { printf("%s: %s, not %s\n", what, got.c_str(), want.c_str()); bad++; } }
static std::string w32(uint32_t v) { std::string s; for (int i = 0; i < 4; i++) s += char(v >> i * 8); return s; }
static const std::string Z(1, '\0');
static std::string message(int box, uint32_t uid, uint32_t date, uint8_t flags, const std::string& subject) {
    return std::string(1, char(box)) + w32(uid) + w32(date) + char(flags) + '\1' + w32(500) + "Anna" + Z + "anna@a.example" + Z + "me@a.example" + Z + Z + subject + Z + "<" + std::to_string(uid) + "@a>" + Z + Z + "the page";
}
static std::string state(int box, uint32_t valid, bool fresh, const std::string& gone, const std::string& seen, const std::string& star, const std::string& answered) {
    return std::string(1, char(box)) + w32(valid) + char(fresh) + w32(9) + w32(2) + gone + Z + seen + Z + star + Z + answered + Z;
}
static std::string all(const Post& p) {
    std::string s = std::to_string(p.keep) + ";";
    for (auto& b : p.boxes) {
        s += b.account + "/" + b.folder + " " + std::to_string(b.valid) + ":";
        for (auto& m : b.messages) s += " " + std::to_string(m.uid) + "," + std::to_string(m.date) + "," + std::to_string(m.flags) + "," + std::to_string(m.todo) + "," + m.who + "," + m.address + "," + m.subject + "," + m.to;
        s += ";";
    }
    return s;
}

int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    disk.assign(std::istreambuf_iterator<char>(f), {});
    Fat card;
    if (!card.mount(sector)) { puts("can't read the card"); return 1; }

    is("ranges", Post::ranges({1, 2, 3, 5, 8, 9}), "1:3,5,8:9");
    is("none", Post::ranges({}), "");
    { std::string s; for (auto& [a, b] : Post::unranges("1:3,5,x,8:9,")) s += std::to_string(a) + "-" + std::to_string(b) + " "; is("and back", s.substr(0, 8), "1-3 5-5 "); }

    Post::Letter l, m;
    l.account = "ab"; l.to = "\"X, Y\" <x@a.example>, z@a.example"; l.cc = "c@a.example"; l.bcc = "d@a.example"; l.subject = "Caf\u00e9\tand tea"; l.answers = "5 6 INBOX"; l.answersId = "<1@x>";
    l.text = "To\tnobody\n\n\nHello \u00a3\nSubject\tx\n"; l.files = {"WEB/A long name.txt", "NOTES/B.TXT"};
    if (!m.parse(l.format())) { puts("a letter can't be read back"); return 1; }
    is("to", m.to, l.to); is("cc", m.cc, l.cc); is("bcc", m.bcc, l.bcc); is("answers", m.answers + m.answersId, l.answers + l.answersId); is("text", m.text, l.text);
    is("files", m.files.size() == 2 ? m.files[0] + "|" + m.files[1] : "?", "WEB/A long name.txt|NOTES/B.TXT");
    for (int i = 0; i < 20000; i++) { std::string s = l.format(); for (int k = int(rnd() % 6); k--;) s[rnd() % s.size()] = char(rnd()); if (rnd() & 1) s.resize(rnd() % s.size()); Post::Letter x; if (x.parse(s)) (void)x.format(); }

    {
        Post p(card);
        p.load();
        p.nowHas({{"ab", "me@a.example", "Me", "Bye"}, {"cd", "me@b.example", "Me", ""}});
        p.box("ab", "Work \u00e9");
        std::vector<size_t> asked;
        bool fresh;
        (void)p.request(asked);
        if (asked.size() != 3) { printf("%zu boxes, not 3\n", asked.size()); return 1; }
        size_t in = 0;
        while (in < p.boxes.size() && !(p.boxes[in].account == "ab" && p.boxes[in].inbox())) in++;
        const int box = int(in);
        p.updated(state(box, 7, false, "", "", "", ""), asked);
        for (uint32_t u = 1; u <= 9; u++) if (!p.arrived(message(box, u, 1000 + u % 4, u == 3 ? 1 : 0, "Subject " + std::to_string(u)), asked, fresh) || fresh != (u != 3)) { puts("a message didn't get in"); return 1; }
        Post::Box& b = p.boxes[in];
        std::string order;
        for (auto& x : b.messages) order += std::to_string(x.uid);
        is("newest first", order, "736295184");
        b.messages[size_t(b.find(1))].flags |= Post::SEEN; b.messages[size_t(b.find(1))].todo |= Post::DO_SEEN;
        b.messages[size_t(b.find(2))].todo |= Post::GONE;
        b.messages[size_t(b.find(4))].todo |= Post::MOVED; b.messages[size_t(b.find(4))].to = "Old/Things";
        b.changed = true;
        const std::string r = p.request(asked);
        for (const char* w : {"C\tab\tINBOX\t7\t1\tS\t\n", "C\tab\tINBOX\t7\t2\tD\t\n", "C\tab\tINBOX\t7\t4\tV\tOld/Things\n", "B\tab\tINBOX\t7\t1:9\n", "K\t100\n"}) if (r.find(w) == r.npos) { printf("it doesn't ask %s", w); bad++; }
        p.updated(state(box, 7, false, "2,4,8:9", "1,3,5", "6", "3"), asked);
        std::string now;
        for (auto& x : b.messages) now += std::to_string(x.uid) + ":" + std::to_string(x.flags) + " ";
        is("what the server says", now, "7:0 3:5 6:2 5:1 1:1 ");
        if (!p.save()) { puts("it won't save"); return 1; }
        Post q(card);
        q.load();
        is("read back", all(q), all(p));
        Post::Whole w;
        if (!q.read(q.boxes[in], 6, w)) { puts("a message can't be read"); return 1; }
        is("and one of them", w.to + "|" + w.subject + "|" + w.id + "|" + w.page, "me@a.example|Subject 6|<6@a>|the page");
        if (q.read(q.boxes[in], 2, w)) { puts("the deleted one's still there"); bad++; }

        std::string name, second;
        Post::Letter d = l;
        if (!q.put(Post::DRAFTS, d, name) || !q.put(Post::DRAFTS, d, second) || name == second) { puts("drafts won't keep"); return 1; }
        q.move(Post::DRAFTS, name, Post::WAITING);
        q.wrong(q.shelf[Post::WAITING].empty() ? "" : q.shelf[Post::WAITING][0].name, "No such person");
        is("why", q.shelf[Post::WAITING].empty() ? "?" : q.shelf[Post::WAITING][0].wrong, "No such person");
        Post s(card);
        s.load();
        is("shelves", std::to_string(s.shelf[0].size()) + std::to_string(s.shelf[1].size()) + std::to_string(s.shelf[2].size()), "110");
        if (s.shelf[1].size() == 1) { if (!s.take(Post::WAITING, s.shelf[1][0].name, d)) bad++; is("its words", d.text, l.text); }

        // The mail server's numbers have started again: none of them are what they were.
        (void)s.request(asked);
        s.updated(state(box, 8, true, "", "", "", ""), asked);
        if (!s.boxes[in].messages.empty()) { puts("old messages stayed"); bad++; }

        for (int i = 0; i < 3000; i++) {
            const bool u = rnd() % 4 == 0;
            std::string x = u ? state(int(rnd() % 3), 1 + rnd() % 2, rnd() % 40 == 0, std::to_string(rnd() % 40) + ":" + std::to_string(rnd() % 40), "1:9", "3,x", "99999999999:1") : message(int(rnd() % 3), rnd() % 40, rnd(), uint8_t(rnd()), "S");
            if (rnd() % 3 == 0) x[rnd() % x.size()] = char(rnd());
            if (rnd() % 6 == 0) x.resize(rnd() % x.size());
            if (u) s.updated(x, asked); else s.arrived(x, asked, fresh);
            if (i % 300 == 0) { s.request(asked); s.save(); }
        }
        s.save();
        Post t(card);
        t.load();
        is("after a lot of rubbish", all(t), all(s));
        t.nowHas({{"cd", "me@b.example", "Me", ""}});
        {                                            // the same account by way of another computer, which has its own word for it
            size_t before = 0, after = 0;
            for (auto& x : t.boxes) before += x.messages.size();
            Post::Letter l; l.account = "cd"; l.to = "a@b.example"; std::string name, k;
            t.put(Post::WAITING, l, name);
            if (!t.without({{"ef", "ME@b.example", "Me", ""}}).empty() || (before && t.without({{"ef", "you@b.example", "Me", ""}}) != "me@b.example")) { puts("whether an account would go"); bad++; }
            t.nowHas({{"ef", "ME@b.example", "Me", ""}});
            for (auto& x : t.boxes) { after += x.messages.size(); if (x.account != "ef") bad++; }
            Post::Letter m;
            if (before != after || !t.take(Post::WAITING, name, m) || m.account != "ef") { printf("%zu messages came to %zu by way of another computer\n", before, after); bad++; }
            t.nowHas({{"cd", "me@b.example", "Me", ""}});
            t.bin(Post::WAITING, name);
        }
        for (auto& x : t.boxes) if (x.account != "cd") { puts("an account's mail outlived it"); bad++; }
        t.save();
        std::vector<Fat::Entry> e;
        card.list("MAIL", e);
        size_t n = 0, held = 0;
        for (auto& x : e) n += x.name.size() > 4 && x.name.compare(x.name.size() - 4, 4, ".KPM") == 0;
        for (auto& x : t.boxes) held += x.messages.size();
        if (n != held) { printf("%zu messages on the card, and %zu in the boxes\n", n, held); bad++; }
    }
    if (!bad) puts("the mail's all there");
    return bad != 0;
}
