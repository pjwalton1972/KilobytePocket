// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The web, by way of a server at home that does the hard part. It starts with somewhere to type an address, or what to look
// for, and under it the bookmarks and the pages kept on the card, which need no connection.
#include "web.h"
#include "fat.h"
#include "hardware.h"
#include "link.h"
#include "page.h"
#include "secrets.h"
#include "zip.h"
#include "ui.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
using namespace ui;
constexpr const char *FOLDER = "WEB", *KEY = "KEY.DAT";
constexpr const char* LIST = "WEB.TXT";
constexpr int TOP = 24, FOOT = 220, ROW = 21, FIRST = TOP + 38, ROWS = (FOOT - FIRST) / ROW;
constexpr size_t PAGE_MOST = 240000, KEPT_MOST = 700000, SAVED_MOST = 400000;

struct Kept {                                        // a page as it came
    std::string page;
    std::vector<std::string> pictures;
    int top = 0;
    size_t size() const { size_t n = page.size(); for (auto& p : pictures) n += p.size(); return n; }
};
struct Getting {                                     // a file that's coming, or several
    std::string name, folder, data;
    uint32_t size = 0, check = 0;
    int number = 0, count = 0;
    bool on = false;
};
struct Place { bool saved; std::string title, where; };          // where: its address, or its file

struct Book {
    std::string server, me;
    bool pictures = true, whole = false;
    std::vector<Place> places;

    void load(Fat& card) {
        std::string s;
        card.read(FOLDER, LIST, s, 200000);
        for (size_t i = 0; i < s.size();) {
            const size_t e = std::min(s.find('\n', i), s.size());
            std::string l = s.substr(i, e - i);
            i = e + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            const size_t a = l.find('\t');
            if (a == std::string::npos) continue;
            const std::string k = l.substr(0, a), v = l.substr(a + 1);
            const size_t c = v.find('\t');
            if (k == "server") server = v;
            else if (k == "me") me = v;
            else if (k == "pictures") pictures = v != "no";
            else if ((k == "mark" || k == "page") && c != std::string::npos) places.push_back({k == "page", v.substr(0, c), v.substr(c + 1)});
        }
        if (me.empty()) { uint32_t n = hw::clock() * 2654435761u ^ hw::ticks(); for (int i = 0; i < 8; i++, n = n >> 4 ^ n * 7919) me += char('a' + n % 16); }
    }
    bool save(Fat& card) const {
        std::string s = "server\t" + server + "\r\nme\t" + me + "\r\npictures\t" + (pictures ? "yes" : "no") + "\r\n";
        for (auto& p : places) s += (p.saved ? "page\t" : "mark\t") + p.title + "\t" + p.where + "\r\n";
        const Now t = now();
        card.makeFolder(FOLDER, t.dos);
        return card.write(FOLDER, LIST, s, t.dos);
    }
};

std::string plain(std::string s) { for (char& c : s) if (uint8_t(c) < 32) c = ' '; return s; }

// Where the web server is, and the code that it's giving out if this Psion's new to it. True if they were given.
bool askServer(Book& book, Fat& card, const Pass& pass, std::string& code, int& go) {
    Field f[2];
    f[0].set(book.server); f[0].most = 120;
    f[1].most = 20;
    int on = book.server.empty() ? 0 : 1;
    const char* wrong = nullptr;
    constexpr int Y[2] = {54, 135};
    auto fields = [&] {
        f[0].draw(24, Y[0], 420, on == 0, "192.168.1.50");
        f[1].draw(24, Y[1], 220, on == 1);
        fill(256, Y[1], W - 256, 24, 0);
        if (wrong) ui::text(256, Y[1] + 2, wrong, SMALL);
        else if (!pass.id.empty()) ui::text(256, Y[1] + 2, "Leave it empty to stay paired as it is.", SMALL, 2);
    };
    auto draw = [&] {
        fill(0, 0, W, H, 0);
        ui::text(10, 0, "The web server", BOLD);
        invert(0, 0, W, TOP - 1);
        ui::text(24, 30, "Its address", BOLD);
        ui::text(24, 79, "It's the computer that gets pages ready for this one. If it has another for when you're away", SMALL, 2);
        ui::text(24, 93, "from home, put both, with a comma between.", SMALL, 2);
        ui::text(24, 111, "Pairing code", BOLD);
        ui::text(24, 162, "Its settings page and its installer give you one. Dashes and capitals don't matter.", SMALL, 2);
        ui::text(24, 184, "No one else can read what passes between them, or use it without a code of their own.", SMALL, 2);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, "Enter saves    Tab goes to the other box    Esc leaves it as it was", SMALL, 2);
        ui::text(W - 14 - width("Save", SMALL), FOOT + 1, "Save", SMALL);
        fields();
    };
    draw();
    for (;;) {
        Event e = wait();
        bool done = e.kind == Event::PEN && e.y >= FOOT && e.x > W - 80;
        if (e.kind == Event::PEN && !done) { on = e.y >= 105; fields(); }
        if (e.kind == Event::KEY) {
            if (e.key == DO_CLIP || e.key == DO_MENU) e = clipMenu();
            if (isGo(e.key) && e.key != GO_WEB) { go = e.key; return false; }
            if (e.key == ESC) return false;
            if (e.key == ENTER) { if (on == 0 && f[1].text.empty() && pass.id.empty()) { on = 1; fields(); } else done = true; }
            else if (e.key == TAB || e.key == UP || e.key == DOWN) { on = !on; fields(); }
            else if (e.key && f[on].key(e)) { wrong = nullptr; fields(); }
        }
        if (!done) continue;
        std::string s;
        for (char c : f[0].text) if (uint8_t(c) > 32 && c != '"') s += c; else if (c == ' ' && !s.empty() && s.back() != ',') s += ',';
        for (size_t i; (i = s.find("http://")) != std::string::npos;) s.erase(i, 7);
        for (size_t i; (i = s.find('/')) != std::string::npos;) s.erase(i, 1);
        while (!s.empty() && s.back() == ',') s.pop_back();
        if (s.empty()) { on = 0; fields(); continue; }
        if (!f[1].text.empty() && pairing(f[1].text).id.empty()) { wrong = "A code is twelve letters and numbers"; on = 1; fields(); continue; }
        if (f[1].text.empty() && pass.id.empty()) { wrong = "It needs one, the first time"; on = 1; fields(); continue; }
        book.server = s;
        code = f[1].text;
        if (!book.save(card)) ask("That couldn't be saved", "The card may be full, locked or out of its slot.", "OK");
        return true;
    }
}

Link link;
// Something new has come. It's only said once: a menu that's open lets it wait, and the next tick finds it.
bool heard() { static size_t was = 0; link.poll(); const size_t n = link.waiting(); const bool more = n > was; was = n; return more; }

class Web {
public:
    explicit Web(Fat& f) : card(f) {
        book.load(card);
        std::string s;
        if (card.read(FOLDER, KEY, s, 44) && s.size() == 44 && s.compare(0, 4, "KPW1") == 0) pass = {s.substr(4, 8), s.substr(12)};
    }
    ~Web() { watch = nullptr; link.close(); }

    int run(bool asks) {
        watch = heard;
        address.most = 1000;
        draw();
        if (asks) server();
        if (go) return go;
        for (;;) {
            Event e = wait();
            switch (e.kind) {
                case Event::TICK: header(); arrived(); break;
                case Event::DATA: arrived(); break;
                case Event::PEN: note.clear(); if (reading) press(e); else tap(e); break;
                case Event::MOVE: if (reading) drag(e); break;
                case Event::UP: if (reading) lift(e); break;
                case Event::KEY:
                    if (!note.empty()) { note.clear(); foot(); }
                    if (e.key == DO_MENU || (e.key == DO_CLIP && !typing())) e = reading ? pageMenu() : startMenu();
                    else if (e.key == DO_CLIP) e = clipMenu();
                    if (e.key == GO_WEB) { if (reading) start(); break; }
                    if (isGo(e.key)) { if (keepGetting()) break; return e.key; }
                    if (e.key) { if (reading) pageKey(e); else startKey(e); }
                    break;
            }
            if (go) return go;
        }
    }

private:
    Pass pass;                                       // what this Psion's known by
    std::string code;                                // or the pairing code that's to be tried
    bool greeting = false;
    Fat& card;
    Book book;
    int go = 0;
    bool reading = false;                            // or it's at the start
    std::string head, note, status;
    bool forward = true;                             // where what's coming goes
    bool taking = false;                             // the pictures that are coming are for this page
    std::string wanted;
    Getting file;

    // ---- the start
    Field address;
    int chosen = -1, first = 0;                      // -1: the address

    // ---- a page
    Page page;
    Kept kept;
    std::vector<Kept> past;
    std::vector<std::string> was;                    // what was in the boxes
    int top = 0, on = -1;                            // the first line shown, and which run is chosen
    Field box;                                       // what's being typed into a box
    bool addressing = false;                         // typing an address over a page
    int penY = 0, penTop = 0; bool dragged = false;

    bool typing() const { return !reading ? chosen < 0 : addressing || (onBox() >= 0 && page.boxes[size_t(onBox())].kind == 't'); }
    int onLink() const { return on < 0 ? -1 : page.runs[size_t(on)].link; }
    int onBox() const { return on < 0 ? -1 : page.runs[size_t(on)].box; }

    void header() {
        const Now t = now();
        const char c[6] = {char('0' + t.hour / 10), char('0' + t.hour % 10), ':', char('0' + t.minute / 10), char('0' + t.minute % 10), 0};
        const std::string h = reading ? page.title : "Web";
        if (head == c + h) return;
        head = c + h;
        fill(0, 0, W, TOP - 1, 0);
        ui::text(10, 0, fitted(h, 540, BOLD), BOLD);
        ui::text(W - 14 - width(c), 0, c);
        invert(0, 0, W, TOP - 1);
    }

    void foot() {
        fill(0, FOOT, W, H - FOOT, 0);
        fill(0, FOOT, W, 1, 2);
        if (!note.empty()) { const std::string s = fitted(note, W - 24, SMALL); ui::text(10, FOOT + 1, s, SMALL); ui::text(11, FOOT + 1, s, SMALL); return; }
        if (link.busy()) { ui::text(10, FOOT + 1, fitted(status, 420, SMALL), SMALL); ui::text(W - 14 - width("Esc stops", SMALL), FOOT + 1, "Esc stops", SMALL, 2); return; }
        const char* f;
        if (reading) {
            ui::text(10, FOOT + 1, "Back", SMALL); ui::text(64, FOOT + 1, "Address", SMALL);
            const int l = onLink();
            if (l >= 0) { const std::string& to = page.links[size_t(l)]; const std::string s = to.compare(0, 11, "pocketfile:") ? fitted(to, 440, SMALL) : "Enter puts it on the card"; ui::text(W - 14 - width(s, SMALL), FOOT + 1, s, SMALL, 2); return; }
            f = "Tab finds links    Enter opens    Space for more    Esc back";
        } else f = chosen < 0 ? "Type an address, or what to look for, and press Enter" : "Enter opens    Ctrl+D deletes    Esc home";
        ui::text(W - 14 - width(f, SMALL), FOOT + 1, f, SMALL, 2);
    }

    void draw() {
        head.clear();
        fill(0, TOP - 1, W, H, 0);
        header();
        if (reading) lines(); else list();
        foot();
    }

    // ------------------------------------------------ the start

    void list() {
        address.draw(10, TOP + 5, W - 20, chosen < 0, "Address, or what to look for");
        const int n = int(book.places.size());
        if (chosen >= 0) { if (chosen < first) first = chosen; if (chosen >= first + ROWS) first = chosen - ROWS + 1; }
        for (int i = 0; i < ROWS; i++) {
            const int y = FIRST + i * ROW, k = first + i;
            fill(0, y, W, ROW, 0);
            if (k >= n) continue;
            const Place& p = book.places[size_t(k)];
            // A ribbon, or a page.
            if (p.saved) { frame(14, y + 3, 11, 14, 3); fill(17, y + 7, 5, 1, 3); fill(17, y + 10, 5, 1, 3); fill(17, y + 13, 5, 1, 3); }
            else { fill(15, y + 3, 9, 14, 3); for (int j = 0; j < 4; j++) fill(19 - j, y + 13 + j, j * 2 + 1, 1, 0); }
            const std::string about = p.saved ? "On the card" : fitted(p.where, 230, SMALL);
            ui::text(34, y - 1, fitted(p.title, 340));
            ui::text(390, y + 1, about, SMALL, 2);
            if (k == chosen) invert(6, y, W - 12, ROW);
        }
        if (!n) ui::text(34, FIRST + 6, "Bookmarks, and pages kept on the card, will be here.", TEXT, 2);
    }

    void start() {
        reading = addressing = false; on = -1;
        page = Page(); kept = Kept(); past.clear();
        address.set(""); chosen = -1;
        draw();
    }

    void startKey(const Event& e) {
        const int n = int(book.places.size());
        if (e.key == ESC) { if (link.busy()) stop(); else if (!address.text.empty()) { address.set(""); chosen = -1; list(); foot(); } else go = GO_HOME; return; }
        if (e.ctrl && (e.key | 32) == 'd' && chosen >= 0) { bin(); return; }
        if (e.ctrl && (e.key | 32) == 'l') { chosen = -1; list(); foot(); return; }
        if (e.ctrl && e.key == 'u') { server(); return; }
        if (e.ctrl && e.key == 'p') { pictures(); return; }
        switch (e.key) {
            case UP: if (chosen >= 0) { chosen--; list(); foot(); } return;
            case DOWN: case TAB: if (chosen < n - 1) { chosen++; list(); foot(); } return;
            case PAGEDOWN: if (n) { chosen = std::min(n - 1, chosen + ROWS); list(); foot(); } return;
            case PAGEUP: chosen = std::max(-1, chosen - ROWS); list(); foot(); return;
            case ENTER: if (chosen < 0) { if (!address.text.empty()) open(address.text, true); } else openPlace(size_t(chosen)); return;
        }
        if (chosen >= 0 && e.key > ' ' && e.key < UP && !e.ctrl) { chosen = -1; address.set(""); }
        if (chosen < 0 && address.key(e)) { list(); foot(); }
    }

    void tap(const Event& e) {
        if (e.y >= TOP && e.y < FIRST) { chosen = -1; list(); foot(); return; }
        const int k = first + (e.y - FIRST) / ROW;
        if (e.y >= FIRST && e.y < FIRST + ROWS * ROW && k < int(book.places.size())) { chosen = k; list(); foot(); openPlace(size_t(k)); }
        else foot();
    }

    void bin() {
        const Place p = book.places[size_t(chosen)];
        if (ask(p.saved ? "Delete this page?" : "Delete this bookmark?", fitted("\u201C" + p.title + "\u201D", 420), "Delete", "Keep it") == 0) {
            if (p.saved) card.remove(FOLDER, p.where);
            book.places.erase(book.places.begin() + chosen);
            keep();
            chosen = std::min(chosen, int(book.places.size()) - 1);
        }
        draw();
    }

    void openPlace(size_t n) {
        const Place& p = book.places[n];
        if (!p.saved) { open(p.where, true); return; }
        std::string s;
        Kept k;
        bool good = card.read(FOLDER, p.where, s, SAVED_MOST) && s.compare(0, 4, "KPW1") == 0;
        for (size_t at = 4; good && at < s.size();) {
            if (at + 4 > s.size()) { good = false; break; }
            size_t size = 0;
            for (size_t i = 0; i < 4; i++) size |= size_t(uint8_t(s[at + i])) << i * 8;
            at += 4;
            if (size > s.size() - at) { good = false; break; }
            if (k.page.empty()) k.page = s.substr(at, size); else k.pictures.push_back(s.substr(at, size));
            at += size;
        }
        s.clear();
        if (!good || !show(std::move(k))) { draw(); say("That page can't be read"); }
    }

    Event startMenu() {
        const Item I[] = {{"Go to an address", 'l', true}, {"Delete this one", 'd', true}, {book.pictures ? "Pictures: on" : "Pictures: off", 'p', true}, {"The web server", 'u', true}, {"Home", GO_HOME}};
        return menu(I, 5);
    }
    void server() {
        if (keepGetting()) return;
        const bool good = askServer(book, card, pass, code, go);
        draw();
        if (good && !code.empty()) { greeting = true; request("H"); }       // to see that it's right
    }
    void keep() { if (!book.save(card)) ask("That couldn't be saved", "The card may be full, locked or out of its slot.", "OK"); }
    void pictures() { book.pictures = !book.pictures; keep(); draw(); say(book.pictures ? "Pictures are on" : "Pictures are off, from the next page"); }
    void say(const std::string& s) { note = s; foot(); }

    // ------------------------------------------------ getting things

    // Whether to go on with a file that's coming, rather than do something else.
    bool keepGetting() {
        if (!file.on) return false;
        const bool stopIt = ask("Stop the download?", fitted(file.name + " hasn't all come yet.", 400), "Stop it", "Carry on") == 0;
        draw();
        if (!stopIt) return true;
        file = Getting();
        link.close();
        return false;
    }

    void failed(const std::string& why) { link.close(); file = Getting(); draw(); say(why); }

    static bool fine(const std::string& s, bool folder) {            // it's a name for DOS, and nothing else
        const size_t dot = s.find('.'), a = std::min(dot, s.size());
        if (!a || a > 8 || (dot != std::string::npos && (folder || s.size() - dot > 4 || s.size() - dot < 2))) return false;
        for (size_t i = 0; i < s.size(); i++) if (i != dot && !strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-~", s[i])) return false;
        return true;
    }
    // The name with a number in it, if there's one like it already.
    static std::string unused(const std::string& name, const std::vector<Fat::Entry>& there) {
        const size_t dot = std::min(name.find('.'), name.size());
        std::string s = name;
        for (int n = 1; std::any_of(there.begin(), there.end(), [&](const Fat::Entry& f) { return f.name == s; }); n++) {
            const std::string k = "~" + std::to_string(n);
            s = name.substr(0, std::min(dot, 8 - k.size())) + k + name.substr(dot);
        }
        return s;
    }

    void begin(const std::string& m) {
        auto word = [&](size_t i, size_t n) { uint32_t v = 0; while (n--) v = v << 8 | uint8_t(m[i + n]); return v; };
        const size_t a = m.size() > 14 ? m.find('\0', 12) : std::string::npos, b = a == std::string::npos ? a : m.find('\0', a + 1);
        if (b == std::string::npos) { failed("That file came damaged"); return; }
        const std::string name = m.substr(12, a - 12), folder = m.substr(a + 1, b - a - 1);
        const std::string was = file.on ? file.folder : "";
        file = Getting();
        file.size = word(0, 4); file.check = word(4, 4); file.number = int(word(8, 2)); file.count = int(word(10, 2));
        if (!fine(name, false) || (!folder.empty() && !fine(folder, true)) || file.size > Fat::BIGGEST) { failed("That file can't go on the card"); return; }
        if (card.freeKB() < file.size / 1024 + 64) { failed("There isn't room on the card for " + name); return; }
        // Room in memory: pages gone by make way for it.
        for (;;) {
            if (void* p = malloc(file.size + 100000)) { free(p); break; }
            if (past.empty()) { failed("There isn't enough memory for " + name); return; }
            past.erase(past.begin());
        }
        const Now t = now();
        std::vector<Fat::Entry> there;
        if (folder.empty()) { file.folder = "DOWNLOAD"; card.makeFolder(file.folder, t.dos); }       // if there isn't one
        else if (file.number) file.folder = was;
        else { card.list("", there); file.folder = unused(folder, there); there.clear(); if (!card.makeFolder(file.folder, t.dos)) { failed("The folder couldn't be made on the card"); return; } }
        if (!card.list(file.folder, there)) { failed("The card can't be written to"); return; }
        file.name = unused(name, there);
        file.data.reserve(file.size);
        file.on = true;
        progress();
        if (!file.size) finish();
    }
    void progress() {
        active();
        status = (file.count > 1 ? std::to_string(file.number + 1) + " of " + std::to_string(file.count) + ": " : "") + file.name + "    " + std::to_string((file.data.size() + 1023) / 1024) + " of " + std::to_string((file.size + 1023) / 1024) + " KB";
        foot();
    }
    void more(const std::string& m) {
        std::string s;
        if (!file.on) return;
        if (!unpack(m, 0, 16384, s) || s.size() > file.size - file.data.size()) { failed(file.name + " came damaged"); return; }
        file.data += s;
        progress();
        if (file.data.size() == file.size) finish();
    }
    void finish() {
        if (crc32(reinterpret_cast<const uint8_t*>(file.data.data()), file.data.size()) != file.check) { failed(file.name + " came damaged"); return; }
        if (!card.write(file.folder, file.name, file.data, now().dos)) { failed(file.name + " couldn't be saved: is the card full, or locked?"); return; }
        file.data = std::string();
    }

    void request(const std::string& what) {
        if (keepGetting()) return;
        if ((book.server.empty() || (pass.id.empty() && code.empty())) && !askServer(book, card, pass, code, go)) { if (!go) draw(); return; }
        if (!secrets(card)) { draw(); return; }
        taking = false; note.clear();
        status = "Calling the web server";
        link.ask(book.server, code.empty() ? pass : pairing(code), "POCKET1\n" + book.me + "\n" + (book.pictures ? "p" : "") + (book.whole ? "w" : "") + "d\n" + what);
        draw();
    }
    void open(const std::string& what, bool onwards) { greeting = false; forward = onwards; wanted = what; request("O " + plain(what)); }
    void stop() { const bool part = file.on; file = Getting(); link.close(); taking = false; say(part ? "Stopped. What hadn't all come wasn't kept" : "Stopped"); }

    void arrived() {
        if (!link.paired.id.empty()) {
            pass = link.paired; link.paired = {}; code.clear();
            if (!card.write(FOLDER, KEY, "KPW1" + pass.id + pass.key, now().dos)) ask("The pairing couldn't be saved", "The card may be full, locked or out of its slot.", "OK");
            keepSecrets(card);
        }
        Link::Message m;
        while (link.take(m)) switch (m.kind) {
            case 'S': status = m.data; foot(); break;
            case 'E': file = Getting(); greeting = false; draw(); say(m.data); break;
            case 'F': begin(m.data); break;
            case 'B': more(m.data); break;
            case 'P': {
                Kept k;
                k.page = std::move(m.data);
                addressing = false;
                if (show(std::move(k), forward)) taking = true; else say("That page came damaged");
                break;
            }
            case 'I': if (taking) { kept.pictures.push_back(std::move(m.data)); if (picture(kept.pictures.back())) { again(); if (!addressing) { lines(); foot(); } } } break;
            case 'D':
                if (file.on) {
                    const std::string s = file.count > 1 ? std::to_string(file.count) + " files are on the card, in " + file.folder : file.name + " is on the card, in " + file.folder;
                    file = Getting();
                    say(s);
                } else if (greeting) { greeting = false; say("They're paired. Type an address, or something to look for"); } else foot();
                break;
        }
    }

    bool picture(const std::string& s) {
        if (s.size() < 6) return false;
        auto n = [&](size_t i) { return int(uint8_t(s[i]) | uint8_t(s[i + 1]) << 8); };
        std::string dots;
        if (n(2) > 600 || n(4) > 400 || !unpack(s, 6, 60000, dots)) return false;
        page.picture(size_t(n(0)), n(2), n(4), std::move(dots));
        return true;
    }

    bool show(Kept k, bool onwards = true) {
        std::string s;
        Page p;
        if (!unpack(k.page, 0, PAGE_MOST, s) || !p.parse(s)) return false;
        s.clear();
        if (reading && onwards) {
            kept.top = top;
            past.push_back(std::move(kept));
            size_t all = 0;
            for (auto& x : past) all += x.size();
            while (past.size() > 1 && (all > KEPT_MOST || past.size() > 40)) { all -= past.front().size(); past.erase(past.begin()); }
        }
        kept = std::move(k);
        page = std::move(p);
        for (auto& x : kept.pictures) picture(x);
        reading = true; on = -1;
        was.clear();
        for (auto& b : page.boxes) was.push_back(b.value);
        page.setOut(settings.size);
        top = std::clamp(kept.top, 0, furthest());
        draw();
        return true;
    }

    void back() {
        if (past.empty()) { start(); return; }
        Kept k = std::move(past.back());
        past.pop_back();
        taking = false;
        if (!show(std::move(k), false)) start();
    }

    // ------------------------------------------------ a page

    // Set out afresh, with the same words at the top.
    void again() {
        const bool start = top == 0;
        uint32_t at = 0;
        for (size_t i = size_t(top); i < page.lines.size() && !at; i++) for (uint32_t r = page.lines[i].first; r < page.lines[i].first + page.lines[i].runs; r++) if (page.runs[r].size) { at = page.runs[r].at + 1; break; }
        const int l = onLink(), b = onBox();
        const uint32_t from = on >= 0 ? page.runs[size_t(on)].at : 0;
        page.setOut(settings.size);
        top = 0; on = -1;
        for (size_t i = 0; i < page.runs.size(); i++) if ((l >= 0 && page.runs[i].link == l && page.runs[i].at + page.runs[i].size >= from) || (b >= 0 && page.runs[i].box == b)) { on = int(i); break; }
        if (!start && at) for (size_t i = 0; i < page.lines.size(); i++) { const auto& x = page.lines[i]; if (x.runs && page.runs[x.first].size && page.runs[x.first].at < at) top = int(i); }
        top = std::min(top, furthest());
    }

    int furthest() const {                           // the last line that can be at the top
        int h = 0, i = int(page.lines.size());
        while (i > 0 && h + page.lines[size_t(i - 1)].h <= FOOT - TOP - 4) h += page.lines[size_t(--i)].h;
        return i;
    }
    int lineOf(int run) const { for (size_t i = 0; i < page.lines.size(); i++) if (page.lines[i].runs && uint32_t(run) >= page.lines[i].first && uint32_t(run) < page.lines[i].first + page.lines[i].runs) return int(i); return 0; }
    int bottom() const { int y = TOP + 2, i = top; while (i < int(page.lines.size()) && y + page.lines[size_t(i)].h <= FOOT) y += page.lines[size_t(i++)].h; return i; }     // the first that isn't seen
    bool seen(int run) const { const int l = lineOf(run); return l >= top && l < bottom(); }

    void lines() {
        fill(0, TOP - 1, W, FOOT - TOP + 1, 0);
        int y = TOP + 2;
        for (size_t i = size_t(top); i < page.lines.size(); i++) {
            const auto& l = page.lines[i];
            if (y + l.h > FOOT) break;
            page.draw(l, y, onLink(), onBox());
            if (l.runs && onBox() >= 0 && page.boxes[size_t(onBox())].kind == 't')
                for (uint32_t r = l.first; r < l.first + l.runs; r++) if (int(r) == on) box.draw(page.runs[r].x, y + 2, page.runs[r].w, true, page.boxes[size_t(onBox())].hint.c_str(), 24);
            y += l.h;
        }
        const int most = furthest();
        if (most) {                                  // how far down it is
            const int room = FOOT - TOP - 8, h = std::max(16, room * (bottom() - top) / int(page.lines.size()));
            fill(W - 8, TOP + 4, 1, room, 1);
            fill(W - 10, TOP + 4 + (room - h) * top / most, 5, h, 2);
        }
        if (addressing) { fill(0, TOP, W, 38, 0); address.draw(10, TOP + 5, W - 20, true, "Address, or what to look for"); fill(0, TOP + 37, W, 1, 3); }
    }

    void scroll(int to) {
        to = std::clamp(to, 0, furthest());
        if (to == top) return;
        top = to;
        leaveBox();
        if (on >= 0 && !seen(on)) on = -1;
        lines(); foot();
    }

    void leaveBox() { if (const int b = onBox(); b >= 0 && page.boxes[size_t(b)].kind == 't') page.boxes[size_t(b)].value = box.text; }
    void choose(int run) {
        leaveBox();
        on = run;
        if (const int b = onBox(); b >= 0 && page.boxes[size_t(b)].kind == 't') box.set(page.boxes[size_t(b)].value);
        if (on >= 0 && !seen(on)) {
            int t = lineOf(on);                      // half way down, if there's that much after it
            for (int h = 0; t > 0 && h + page.lines[size_t(t - 1)].h < (FOOT - TOP) / 2; t--) h += page.lines[size_t(t - 1)].h;
            top = std::min(t, furthest());
        }
        lines(); foot();
    }
    void step(int by) {                              // to the next thing that can be chosen
        const int n = int(page.runs.size());
        int i = on;
        if (on < 0 || !seen(on)) { i = -1; for (int l = top; l < int(page.lines.size()); l++) if (page.lines[size_t(l)].runs) { i = int(page.lines[size_t(l)].first) - 1; break; } if (by < 0) i++; }
        const int l = on >= 0 ? onLink() : -1;
        for (i += by; i >= 0 && i < n; i += by) {
            const auto& r = page.runs[size_t(i)];
            if (r.box < 0 && (r.link < 0 || r.link == l)) continue;
            if (by < 0) while (i > 0 && r.link >= 0 && page.runs[size_t(i - 1)].link == r.link) i--;
            choose(i);
            return;
        }
    }

    void activate() {
        if (on < 0) { step(1); return; }
        const int l = onLink(), n = onBox();
        if (l >= 0) { open(page.links[size_t(l)], true); return; }
        if (n < 0) return;
        Page::Box& b = page.boxes[size_t(n)];
        switch (b.kind) {
            case 'c': b.value = b.value == "1" ? "0" : "1"; lines(); return;
            case 'r': for (auto& x : page.boxes) if (x.kind == 'r' && x.hint == b.hint) x.value = "0"; b.value = "1"; lines(); return;
            case 's': pick(b); draw(); return;
            default: send(b.number);
        }
    }

    void send(int press) {
        leaveBox();
        std::string s = "F " + std::to_string(page.number) + " " + std::to_string(press);
        for (size_t i = 0; i < page.boxes.size(); i++) { const auto& b = page.boxes[i]; if (b.kind != 'b' && b.value != was[i] && s.size() < 2500) s += "\n" + std::to_string(b.number) + "=" + plain(b.value); }
        forward = true;
        request(s);
    }

    void pick(Page::Box& b) {                        // one of a list
        const int n = int(b.options.size()), each = 21, rows = std::min(n, 9), w = 360, h = rows * each + 6, x = (W - w) / 2, y = TOP + (FOOT - TOP - h) / 2;
        int c = std::clamp(atoi(b.value.c_str()), 0, std::max(0, n - 1)), from = 0;
        if (!n) return;
        auto draw = [&] {
            if (c < from) from = c;
            if (c >= from + rows) from = c - rows + 1;
            fill(x + 4, y + 4, w, h, 2); fill(x, y, w, h, 0); frame(x, y, w, h, 3); frame(x + 1, y + 1, w - 2, h - 2, 3);
            for (int i = 0; i < rows; i++) { ui::text(x + 14, y + 2 + i * each, fitted(b.options[size_t(from + i)], w - 40)); if (from + i == c) invert(x + 3, y + 3 + i * each, w - 6, each); }
            if (n > rows) { const int room = h - 12, t = std::max(12, room * rows / n); fill(x + w - 9, y + 6 + (room - t) * from / (n - rows), 4, t, 2); }
        };
        draw();
        for (;;) {
            const Event e = wait();
            if (e.kind == Event::PEN) {
                const int i = (e.y - y - 3) / each;
                if (e.x < x || e.x >= x + w || e.y < y || e.y >= y + h) return;
                if (i >= 0 && i < rows) { b.value = std::to_string(from + i); return; }
            }
            if (e.kind != Event::KEY) continue;
            switch (e.key) {
                case ESC: case DO_MENU: return;
                case ENTER: case ' ': b.value = std::to_string(c); return;
                case UP: c = std::max(0, c - 1); break;
                case DOWN: c = std::min(n - 1, c + 1); break;
                case PAGEUP: c = std::max(0, c - rows); break;
                case PAGEDOWN: c = std::min(n - 1, c + rows); break;
                case ui::HOME: c = 0; break;
                case END: c = n - 1; break;
                default:
                    if (isGo(e.key)) { go = e.key; return; }
                    for (int k = 1; k <= n; k++) if (const auto& o = b.options[size_t((c + k) % n)]; !o.empty() && (o[0] | 32) == (e.key | 32)) { c = (c + k) % n; break; }
            }
            draw();
        }
    }

    Event pageMenu() {
        const Item I[] = {{"Go to an address", 'l', true}, {"Back", 'b', true}, {"Add a bookmark", 'd', true}, {"Keep it on the card", 's', true}, {"Load it again", 'r', true},
                          {book.whole ? "Just the main part" : "The whole page", 'w', true}, {book.pictures ? "Pictures: on" : "Pictures: off", 'p', true}, {"Bookmarks", 't', true}, {"Home", GO_HOME}};
        return menu(I, 9);
    }

    void pageKey(const Event& e) {
        if (e.ctrl) switch (e.key | 32) {
            case 'l': addressing = true; address.set(""); lines(); return;
            case 'b': back(); return;
            case 'd':
                if (std::any_of(book.places.begin(), book.places.end(), [&](const Place& p) { return !p.saved && p.where == page.url; })) { say("It's in the bookmarks already"); return; }
                book.places.insert(book.places.begin(), {false, plain(page.title), page.url}); keep(); draw(); say("It's in the bookmarks"); return;
            case 's': saveIt(); return;
            case 'r': open(page.url, false); kept.top = 0; return;
            case 'w': book.whole = !book.whole; open(page.url, false); return;
            case 'p': pictures(); return;
            case 't': if (link.busy()) link.close(); start(); return;
        }
        if (addressing) {
            if (e.key == ESC) { addressing = false; lines(); }
            else if (e.key == ENTER) { addressing = false; if (address.text.empty()) lines(); else open(address.text, true); }
            else if (address.key(e)) address.draw(10, TOP + 5, W - 20, true, "Address, or what to look for");
            return;
        }
        if (e.key == ESC) { if (link.busy() && !taking) stop(); else if (on >= 0) choose(-1); else { if (link.busy()) link.close(); back(); } return; }
        if (e.key == DO_BIGGER || e.key == DO_SMALLER) {
            const int to = std::clamp(settings.size + (e.key == DO_BIGGER ? 1 : -1), 0, 3);
            if (to == settings.size) return;
            leaveBox();
            settings.size = uint8_t(to); settingsChanged = true;
            again(); lines();
            return;
        }
        if (e.key == TAB) { step(e.shift ? -1 : 1); return; }
        const int b = onBox();
        if (b >= 0 && page.boxes[size_t(b)].kind == 't' && e.key != ENTER && e.key != UP && e.key != DOWN && e.key != PAGEUP && e.key != PAGEDOWN) { if (box.key(e)) lines(); return; }
        switch (e.key) {
            case ENTER: activate(); return;
            case ' ': if (b >= 0) { activate(); return; } [[fallthrough]];
            case PAGEDOWN: scroll(std::max(top + 1, bottom() - 1)); return;
            case PAGEUP: { int h = 0, i = top; while (i > 0 && h + page.lines[size_t(i - 1)].h <= FOOT - TOP - 24) h += page.lines[size_t(--i)].h; scroll(std::min(i, top - 1)); return; }
            case DOWN: scroll(top + 3); return;
            case UP: scroll(top - 3); return;
            case RIGHT: step(1); return;
            case LEFT: step(-1); return;
            case ui::HOME: scroll(0); return;
            case END: scroll(furthest()); return;
            case BACK: back(); return;
        }
        if (e.key > ' ' && e.key < UP && !e.ctrl) { addressing = true; address.set(utf8(uint32_t(e.key))); lines(); }
    }

    void saveIt() {
        const Now t = now();
        std::string s = "KPW1";
        auto add = [&](const std::string& x) { for (int i = 0; i < 4; i++) s += char(x.size() >> i * 8); s += x; };
        if (kept.size() > SAVED_MOST - 1000) { say("That page is too big to keep"); return; }
        add(kept.page);
        for (auto& p : kept.pictures) add(p);
        card.makeFolder(FOLDER, t.dos);
        std::vector<Fat::Entry> files;
        card.list(FOLDER, files);
        std::string name;
        for (int n = 1; n < 1000; n++) {
            name = "PAGE" + std::string(n < 10 ? "00" : n < 100 ? "0" : "") + std::to_string(n) + ".KPW";
            if (std::none_of(files.begin(), files.end(), [&](const Fat::Entry& f) { return f.name == name; })) break;
        }
        if (!card.write(FOLDER, name, s, t.dos)) { ask("The page couldn't be kept", "The card may be full, locked or out of its slot.", "OK"); draw(); return; }
        book.places.insert(book.places.begin(), {true, plain(page.title), name});
        keep();
        draw();
        say(link.busy() ? "It's on the card, with the pictures that have come so far" : "It's on the card");
    }

    // ---- the pen: a tap opens, and dragging moves the page
    void press(const Event& e) {
        dragged = true;
        if (addressing) { if (e.y > TOP + 38) { addressing = false; lines(); } return; }
        if (e.y >= FOOT) { if (link.busy() && !taking) { if (e.x > W - 100) stop(); } else if (e.x < 50) back(); else if (e.x < 130) { addressing = true; address.set(""); lines(); } else foot(); return; }
        if (e.y < TOP) { foot(); return; }
        if (e.x >= W - 18) { scroll(furthest() * std::clamp(e.y - TOP - 8, 0, FOOT - TOP - 16) / (FOOT - TOP - 16)); return; }
        dragged = false; penY = e.y; penTop = top;
        foot();
    }
    void drag(const Event& e) {
        if ((dragged && penTop < 0) || addressing || !penY) return;
        const int by = (penY - e.y) / 14;
        if (!by && !dragged) return;
        if (!dragged) { dragged = true; }
        scroll(penTop + by);
    }
    void lift(const Event& e) {
        const bool tapped = !dragged && penY;
        penY = 0;
        if (!tapped) return;
        int y = TOP + 2;
        for (int i = top; i < bottom(); i++) {
            const auto& l = page.lines[size_t(i)];
            if (e.y >= y && e.y < y + l.h) for (uint32_t r = l.first; r < l.first + l.runs; r++) {
                const auto& x = page.runs[r];
                if (e.x < x.x - 3 || e.x > x.x + x.w + 3 || (x.link < 0 && x.box < 0)) continue;
                choose(int(r));
                if (x.box < 0 || page.boxes[size_t(x.box)].kind != 't') activate();
                return;
            }
            y += l.h;
        }
        if (on >= 0) choose(-1);
    }
};
}

int web(Fat& card, bool server) { auto w = Web(card); return w.run(server); }
