// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "micro.h"
#include "beeb/machine.h"
#include "beeb/painter.h"
#include "alarms.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "hardware.h"
#include "ui.h"
#include <algorithm>
#include <cstring>
#include <memory>

namespace {
using namespace ui;
using beeb::Machine;
constexpr const char *FOLDER = "BEEB", *LAST = "_LAST", *SETUP = "_SETUP";
constexpr uint32_t FIELD = hw::TIMER / 50;
constexpr size_t BIGGEST = 409600;
const FileUse USE = {"RetroBeeb Mini", FOLDER, "No disc, just the BBC", {{".ssd", "Disc"}, {".dsd", "Two sides"}}, GO_MICRO};

std::string big(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }
std::string stem(const std::string& s) { return s.substr(0, s.rfind('.')); }

// Which of the BBC's keys a word means: a letter, or a name. -1 if it's none of them.
int keyNamed(const std::string& w) {
    static const struct { const char* name; int key; } NAMED[] = {{"SPACE", Machine::SPACE}, {"RETURN", Machine::RETURN}, {"ENTER", Machine::RETURN}, {"SHIFT", Machine::SHIFT}, {"CTRL", Machine::CTRL}, {"TAB", Machine::TAB}, {"COPY", Machine::COPY},
        {"DELETE", Machine::DELETE}, {"DEL", Machine::DELETE}, {"ESCAPE", Machine::ESCAPE}, {"LEFT", Machine::LEFT}, {"RIGHT", Machine::RIGHT}, {"UP", Machine::UP}, {"DOWN", Machine::DOWN}, {"CAPS", Machine::CAPS}};
    const std::string b = big(w);
    for (auto& n : NAMED) if (b == n.name) return n.key;
    size_t i = 0;
    int k; bool shift;
    if (b.empty()) return -1;
    const uint32_t c = next(b, i);
    return i == b.size() && Machine::keyFor(c, k, shift) ? k : -1;
}

class Micro {
public:
    explicit Micro(Fat& c) : card(c) {}

    int run(const char* disc) {
        m.reset(new Machine); picture.reset(new beeb::Painter);
        card.makeFolder(FOLDER, now().dos);
        setUp();
        const bool capsWas = caps;
        std::string note;
        if (disc) {
            const std::string s = disc; const size_t cut = s.rfind('/');
            if (insert(0, {cut == s.npos ? "" : s.substr(0, cut), s.substr(cut + 1)})) boot();
            guest = true;
        } else if (!resume(LAST) && !choose(0)) { go = go ? go : GO_HOME; return go; }
        begin();
        while (!go) turn();
        hw::beep(0);
        writeBack(true);
        if (!guest) keep(LAST);
        caps = capsWas;
        return go;
    }

private:
    Fat& card;
    std::unique_ptr<Machine> m;
    std::unique_ptr<beeb::Painter> picture;
    int go = 0;
    bool guest = false, quiet = false, trouble = false;
    FilePlace places[2];
    uint32_t sizes[2] = {};                          // of the files that they came from

    // ------------------------------------------------ time

    uint32_t due = 0, heard = 0;
    int undrawn = 0;

    void begin() {
        settle();
        hw::keys(before);
        for (auto& h : held) h = {};
        m->allUp();
        for (int c = 0; c < 8; c++) ignored[c] = before[c];
        memset(hw::screen, 0, size_t(hw::LINE * hw::HEIGHT));
        picture->show(*m, hw::screen, true);
        due = hw::ticks();
        heard = 0; hw::beep(0);
        caps = m->lights(0);
    }
    void turn() {
        keys();
        m->field();
        due += FIELD;
        if (const uint32_t h = quiet ? 0 : m->hertz(); h != heard) hw::beep(heard = h);
        const int32_t ahead = int32_t(due - hw::ticks());
        // Every other one's drawn, if there's time, and one in six whether there is or not.
        if (++undrawn >= 2 && (ahead > 0 || undrawn >= 6)) { undrawn = 0; picture->show(*m, hw::screen); }
        if (ahead < -int32_t(hw::TIMER / 4)) due = hw::ticks();              // it's too far behind to catch up
        for (;;) {
            if (hw::tick()) { beat(); if (go) return; }
            if (int32_t(due - hw::ticks()) <= 0) break;
            hw::rest();
        }
    }
    int beats = 0;
    void beat() {
        const bool capsBefore = caps;
        ui::looked();
        if (caps != capsBefore) { tapping = Machine::CAPS; tapFor = 4; due = hw::ticks(); }
        else if (!tapFor) caps = m->lights(0);
        events();
        beats++;
        if (!(beats & 63)) { if (alarms::due()) { hw::beep(0); alarms::attend(); heard = 0; due = hw::ticks(); } writeBack(false); }
        idle(true);
    }

    // ------------------------------------------------ keys

    struct Held { int key = -1, shift = -1; bool function = false, gone = false; int fields = 0; };       // shift: whether the BBC needs it, or -1 for as it is
    Held held[64];
    uint8_t before[8] = {}, ignored[8] = {};
    int arrows[5] = {Machine::LEFT, Machine::RIGHT, Machine::UP, Machine::DOWN, Machine::RETURN};
    std::string arrowWords;                          // the same, as they were asked for
    int tapping = -1, tapFor = 0;
    std::string typing; size_t typed_ = 0; int typePause = 0; bool typeShift = false;      // what's being pasted

    Held means(int code, bool shift, bool fn, bool ctrl) const {
        static const uint8_t F[10] = {0x20, 0x71, 0x72, 0x73, 0x14, 0x74, 0x75, 0x16, 0x76, 0x77};
        Held h;
        const int plain = ui::typed(code, false, false, true);
        if (ctrl && !fn && plain >= '0' && plain <= '9') { h.key = F[plain - '0']; h.function = true; return h; }
        const int c = ui::typed(code, shift, fn, false);
        switch (c) {
            case 0: return h;
            case ui::LEFT: h.key = arrows[0]; return h;
            case ui::RIGHT: h.key = arrows[1]; return h;
            case ui::UP: h.key = arrows[2]; return h;
            case ui::DOWN: h.key = arrows[3]; return h;
            case ENTER: h.key = arrows[4]; return h;
            case ESC: h.key = Machine::ESCAPE; return h;
            case TAB: h.key = Machine::TAB; return h;
            case BACK: case FORWARD: h.key = Machine::DELETE; return h;
            case END: h.key = Machine::COPY; h.shift = -1; return h;
        }
        bool s;
        if (c > ' ' && c < 0x10000 && Machine::keyFor(uint32_t(c), h.key, s)) { if ((c | 32) < 'a' || (c | 32) > 'z') h.shift = s; }
        else if (c == ' ') h.key = Machine::SPACE;
        return h;
    }
    void keys() {
        uint8_t k[8];
        hw::keys(k);
        const bool shift = (k[7] | k[6]) & 0x40, ctrl = k[4] & 0x40, fn = k[5] & 0x40;
        for (int c = 0; c < 8; c++) {
            ignored[c] &= k[c];
            const uint8_t now_ = k[c] & ~ignored[c], changed = now_ ^ before[c];
            before[c] = now_;
            for (int b = 0; b < 6 + (c == 2); b++) if (changed >> b & 1) {
                Held& h = held[c * 8 + b];
                if (now_ >> b & 1) { if (fn && c == 4 && b == 5) continue; const Held n = means(c << 4 | b, shift, fn, ctrl); if (h.key >= 0 && h.key != n.key) m->key(h.key, false); h = n; }
                else h.gone = true;
            }
        }
        // A symbol that needs Shift, or needs it not, has its way while it's down. Each stays down for long enough to be seen.
        int need = -1; bool function = false;
        for (auto& h : held) {
            if (h.key < 0) continue;
            if (h.gone && h.fields >= 3) { const int was = h.key; h = {}; if (std::none_of(held, held + 64, [&](const Held& o) { return o.key == was; })) m->key(was, false); continue; }
            if (h.shift >= 0) need = h.shift;
            function |= h.function;
        }
        const bool arrowShift = std::any_of(held, held + 64, [](const Held& h) { return h.key == Machine::SHIFT; }), arrowCtrl = std::any_of(held, held + 64, [](const Held& h) { return h.key == Machine::CTRL; });
        paste();
        m->key(Machine::SHIFT, typeShift || arrowShift || (need < 0 ? shift : need > 0));
        m->key(Machine::CTRL, arrowCtrl || (ctrl && !function));
        for (auto& h : held) if (h.key >= 0) { m->key(h.key, true); h.fields++; }
        if (tapFor) { tapFor--; m->key(tapping, tapFor > 1); }
    }
    // Two fields down, and two up.
    void paste() {
        if (typing.empty()) return;
        int k; bool s;
        const uint32_t c = uint8_t(typing[typed_]);
        const bool there = c == '\n' ? (k = Machine::RETURN, s = false, true) : Machine::keyFor(c, k, s);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) s = m->lights(0) == (c >= 'a') ;
        if (there && m->lights(0) && c >= 'A' && c <= 'Z') s = false;
        if (typePause == 0 && there) { m->key(k, true); typeShift = s; }
        if (typePause == 2 && there) { m->key(k, false); typeShift = false; }
        if (!there || ++typePause == (c == '\n' ? 12 : 4)) { typePause = 0; if (++typed_ == typing.size()) { typing.clear(); typed_ = 0; typeShift = false; } }
    }

    void events() {
        ui::watch = [] { return true; };
        for (;;) {
            const Event e = ui::wait();
            if (e.kind == Event::DATA) break;
            if (e.kind != Event::KEY) continue;
            if (e.key == DO_MENU) { ui::watch = nullptr; menuHere(); return; }
            if (e.key == DO_CLIP) { if (typing.empty()) { typing = ui::clip.substr(0, 20000); typed_ = 0; typePause = 0; } continue; }
            if (isGo(e.key) && e.key != GO_MICRO) { go = e.key; break; }
        }
        ui::watch = nullptr;
    }

    // ------------------------------------------------ the menu

    enum { OPEN = 0x150000, BOOT, BREAK, KEYS, KEEP, BACK_TO, TURN, HUSH, SECOND, BLANK };
    void menuHere() {
        hw::beep(0);
        const Item I[] = {{"Open a disc\u2026", OPEN}, {"Start the disc (Shift and Break)", BOOT}, {"Break", BREAK}, {"What the arrows press\u2026", KEYS}, {"Keep this moment", KEEP}, {"Go back to the one kept", BACK_TO},
                          {picture->light ? "White on black" : "Black on white", TURN}, {quiet ? "Sound on" : "Sound off", HUSH}, {"A disc for drive 1\u2026", SECOND}, {"New empty disc\u2026", BLANK}, {"Home", GO_HOME}};
        const int k = ui::menu(I, 11).key;
        switch (k) {
            case OPEN: choose(0); break;
            case SECOND: choose(1); break;
            case BOOT: if (m->discs[0].data.empty()) ask("There's no disc in", "Open one first.", "OK"); else boot(); break;
            case BREAK: m->allUp(); m->breakKey(); break;
            case KEYS: chooseKeys(); break;
            case KEEP: if (!keep(kept())) ask("It couldn't be kept", "The card may be full, locked or out of its slot.", "OK"); break;
            case BACK_TO: if (!resume(kept())) ask("There isn't one", "Keep this moment makes one for each disc.", "OK"); break;
            case TURN: picture->light = !picture->light; keepSetUp(); break;
            case HUSH: quiet = !quiet; keepSetUp(); break;
            case BLANK: blank(); break;
            default: if (isGo(k) && k != GO_MICRO) go = k;
        }
        if (go && go != GO_HOME) {}
        begin();
    }

    void chooseKeys() {
        static const char* const SETS[][2] = {{"The BBC's own arrows", ""}, {"Z X : /   as most games have", "Z X : /"}, {"Z X : / and Space for Enter", "Z X : / SPACE"}, {", . X S   for Elite", ", . X S"}, {"A D W S", "A D W S"}};
        std::vector<std::string> names;
        int on = -1;
        for (auto& s : SETS) { if (arrowWords == s[1]) on = int(names.size()); names.push_back(s[0]); }
        names.push_back(on < 0 ? "Something else: " + arrowWords : "Something else\u2026");
        const int k = pick("What the arrows press", names, on < 0 ? int(names.size()) - 1 : on);
        if (k < 0) return;
        std::string w = k < 5 ? SETS[k][1] : arrowWords;
        if (k == 5) for (;;) {
            if (!askWords("What the arrows press", "Left, right, up, down and Enter", w, false, "Such as: Z X : / RETURN. Others are SPACE, SHIFT, CTRL, TAB, COPY and DELETE.")) return;
            if (useKeys(w)) break;
            ask("There's one of those that isn't a key", "Put a space between them, and four or five in all.", "OK");
        }
        useKeys(w);
        keepSetUp();
    }
    bool useKeys(const std::string& words) {
        int k[5] = {Machine::LEFT, Machine::RIGHT, Machine::UP, Machine::DOWN, Machine::RETURN}, n = 0;
        std::string w;
        for (size_t i = 0; i <= words.size(); i++) {
            if (i < words.size() && words[i] != ' ') { w += words[i]; continue; }
            if (w.empty()) continue;
            if (n == 5 || (k[n] = keyNamed(w)) < 0) return false;
            n++; w.clear();
        }
        if (n && n < 4) return false;
        std::copy(k, k + 5, arrows);
        arrowWords = n ? words : "";
        return true;
    }

    // ------------------------------------------------ what's been chosen, for each disc

    std::string discName() const { return places[0].name.empty() ? "-" : big(places[0].name); }
    void setUp() {
        std::string s;
        arrowWords.clear(); useKeys("");
        if (!card.read(FOLDER, SETUP, s, 65536)) return;
        for (size_t at = 0; at < s.size();) {
            const size_t e = std::min(s.find('\n', at), s.size()), t = s.find('\t', at);
            if (t < e) {
                const std::string name = s.substr(at, t - at), v = s.substr(t + 1, e - t - 1);
                if (name == "*LIGHT") picture->light = v == "1";
                else if (name == "*QUIET") quiet = v == "1";
                else if (name == discName()) useKeys(v);
            }
            at = e + 1;
        }
    }
    void keepSetUp() {
        std::string s, out = std::string("*LIGHT\t") + (picture->light ? "1" : "0") + "\n*QUIET\t" + (quiet ? "1" : "0") + "\n";
        card.read(FOLDER, SETUP, s, 65536);
        for (size_t at = 0; at < s.size();) {
            const size_t e = std::min(s.find('\n', at), s.size()), t = s.find('\t', at);
            if (t < e && s[at] != '*' && s.substr(at, t - at) != discName()) out += s.substr(at, e - at) + "\n";
            at = e + 1;
        }
        if (!arrowWords.empty()) out += discName() + "\t" + arrowWords + "\n";
        card.write(FOLDER, SETUP, out, now().dos);
    }

    // ------------------------------------------------ discs

    void say(const char* s) { fill(0, 0, W, H, 0); ui::text((W - width(s, BOLD)) / 2, 106, s, BOLD); }

    bool insert(int drive, const FilePlace& p) {
        Machine::Disc& d = m->discs[drive];
        writeBack(true);
        std::string s;
        say("Opening the disc\u2026");
        if (!card.read(p.folder, p.name, s, BIGGEST)) { ask("It couldn't be opened", p.name + " has gone, or it's bigger than a BBC disc can be.", "OK"); return false; }
        d = {};
        d.data.assign(s.begin(), s.end());
        d.both = big(p.name).ends_with(".DSD");
        // There's always the whole of a sector, whatever the file was like.
        if (const size_t n = (d.data.size() + 255) & ~size_t(255); n != d.data.size()) d.data.resize(n);
        places[drive] = p; sizes[drive] = uint32_t(s.size());
        trouble = false;
        if (!drive) setUp();
        return true;
    }
    void eject(int drive) { writeBack(true); m->discs[drive] = {}; places[drive] = {}; if (!drive) setUp(); }
    void boot() {                                    // as if from switching on, with Shift held
        m->powerOn();
        for (int i = 0; i < 40; i++) { m->key(Machine::SHIFT, true); m->field(); }
        m->key(Machine::SHIFT, false);
        typing.clear(); typed_ = 0; typeShift = false;
    }
    // False if there's nothing to go on with, and then go says where to.
    bool choose(int drive) {
        FilePlace p = places[drive];
        std::string note;
        for (;;) {
            int to = 0;
            switch (chooseFile(card, USE, p, to, note)) {
                case Chosen::LEAVE: if (to != GO_HOME) go = to; return false;
                case Chosen::FRESH: eject(drive); if (!drive) { m->powerOn(); guest = false; } return true;
                case Chosen::OPEN: if (insert(drive, p)) { if (!drive) { boot(); guest = false; } return true; }
            }
        }
    }
    void blank() {
        std::string w = "New disc";
        if (!askWords("New empty disc", "What to call it", w) || w.empty()) return;
        std::string s(204800, char(0));
        s[262] = 3; s[263] = 0x20;                   // eight hundred sectors, and nothing on it
        const std::string name = freshName(card, FOLDER, w, ".ssd");
        if (!card.write(FOLDER, name, s, now().dos)) { ask("It couldn't be made", "A disc takes 200 KB of the card, which may be full or locked.", "OK"); return; }
        if (insert(0, {FOLDER, name})) ask("It's in drive 0", "SAVE and *CAT use it. Break isn't needed.", "OK");
    }
    // Puts what's been written to a disc on the card, once the BBC's finished with it.
    void writeBack(bool now_) {
        for (int i = 0; i < 2; i++) {
            Machine::Disc& d = m->discs[i];
            if (!d.changed || (!now_ && m->discRunning())) continue;
            bool fine = true;
            Fat::Whole w;
            if (d.data.size() <= sizes[i] && card.open(places[i].folder, places[i].name, w) && w.size == sizes[i]) {
                for (uint32_t k = 0; k * 512 < d.data.size() && fine; k++) if (d.which[k >> 3] >> (k & 7) & 1) {
                    uint8_t b[512];
                    const uint32_t at = w.at(k);
                    fine = at && card.raw(at, b, false);
                    memcpy(b, d.data.data() + k * 512, std::min<size_t>(512, d.data.size() - k * 512));
                    fine = fine && card.raw(at, b, true);
                }
                if (fine) card.touch(places[i].folder, places[i].name, now().dos);
            } else {
                fine = card.write(places[i].folder, places[i].name, std::string(d.data.begin(), d.data.end()), now().dos);
                if (fine) sizes[i] = uint32_t(d.data.size());
            }
            if (fine) { d.changed = false; memset(d.which, 0, sizeof d.which); trouble = false; }
            else if (!trouble) { trouble = true; hw::beep(0); ask("The disc hasn't been saved", "What the BBC wrote to it couldn't be put on the card, which may be full, locked or out of its slot. It'll be tried again.", "OK"); begin(); }
        }
    }

    // ------------------------------------------------ carrying on from later

    std::string kept() const { return places[0].name.empty() ? "Kept.kep" : stem(places[0].name) + ".kep"; }
    bool keep(const std::string& as) {
        writeBack(true);
        std::string s;
        for (auto& p : places) s += p.folder + "\t" + p.name + "\n";
        return card.write(FOLDER, as, s + m->save(), now().dos);
    }
    bool resume(const std::string& as) {
        std::string s;
        if (!card.read(FOLDER, as, s, 65536)) return false;
        size_t at = 0;
        FilePlace p[2];
        for (auto& x : p) {
            const size_t e = s.find('\n', at), t = s.find('\t', at);
            if (e == s.npos || t > e) return false;
            x = {s.substr(at, t - at), s.substr(t + 1, e - t - 1)};
            at = e + 1;
        }
        for (int i = 0; i < 2; i++) {
            if (p[i].name == places[i].name && p[i].folder == places[i].folder) continue;
            if (p[i].name.empty()) { eject(i); continue; }
            Fat::Whole w;
            if (!card.open(p[i].folder, p[i].name, w) || !insert(i, p[i])) return false;
        }
        if (!m->load(s.substr(at))) return false;
        typing.clear(); typed_ = 0; typeShift = false;
        return true;
    }
};
}

int micro(Fat& card, const char* disc) {
    std::unique_ptr<Micro> x(new Micro(card));
    return x->run(disc);
}
