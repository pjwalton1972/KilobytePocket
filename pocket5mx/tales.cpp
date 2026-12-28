// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tales.h"
#include "alarms.h"
#include "fat.h"
#include "files.h"
#include "forms.h"
#include "hardware.h"
#include "screen.h"
#include "story/story.h"
#include "ui.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using namespace ui;
constexpr const char* FOLDER = "STORIES";
constexpr int BAR = 23, GRID = 80, CELL = 8, TALL = 12, MOST_ROWS = 19, LEFT_EDGE = 10, ROOM = 14;
constexpr size_t MOST = 24000;                       // letters that can be looked back at
// What a short name's short for.
std::string titleOf(const std::string& stem) {
    static const char* const T[][2] = {
        {"ZORK1", "Zork I"}, {"ZORK2", "Zork II"}, {"ZORK3", "Zork III"},
        {"JEWELS1", "Colossal Adventure"}, {"JEWELS2", "Adventure Quest"}, {"JEWELS3", "Dungeon Adventure"}, {"SILICON1", "Snowball"}, {"SILICON2", "Return to Eden"}, {"SILICON3", "The Worm in Paradise"},
        {"TIMEMAG1", "Lords of Time"}, {"TIMEMAG2", "Red Moon"}, {"TIMEMAG3", "The Price of Magik"},
        {"KNIGHT1", "Knight Orc"}, {"KNIGHT2", "Knight Orc, part 2"}, {"KNIGHT3", "Knight Orc, part 3"}, {"GNOME1", "Gnome Ranger"}, {"GNOME2", "Gnome Ranger, part 2"}, {"GNOME3", "Gnome Ranger, part 3"},
        {"INGRID1", "Ingrid's Back"}, {"INGRID2", "Ingrid's Back, part 2"}, {"INGRID3", "Ingrid's Back, part 3"}, {"LANCELT1", "Lancelot"}, {"LANCELT2", "Lancelot, part 2"}, {"LANCELT3", "Lancelot, part 3"},
        {"SCAPEGH1", "Scapeghost"}, {"SCAPEGH2", "Scapeghost, part 2"}, {"SCAPEGH3", "Scapeghost, part 3"},
        {"ADV01", "Adventureland"}, {"ADV02", "Pirate Adventure"}, {"ADV03", "Secret Mission"}, {"ADV04", "Voodoo Castle"}, {"ADV05", "The Count"}, {"ADV06", "Strange Odyssey"}, {"ADV07", "Mystery Fun House"}, {"ADV08", "Pyramid of Doom"},
        {"ADV09", "Ghost Town"}, {"ADV10", "Savage Island, part 1"}, {"ADV11", "Savage Island, part 2"}, {"ADV12", "The Golden Voyage"}, {"ADV13", "Sorcerer of Claymorgue Castle"}, {"ADV14A", "Return to Pirate's Isle"}, {"ADV14B", "Buckaroo Banzai"},
        {"QUEST1", "Questprobe: The Hulk"}, {"QUEST2", "Questprobe: Spider-Man"}, {"SAMPLER1", "Adventureland sampler"},
        {"PAWN", "The Pawn"}, {"GUILD", "The Guild of Thieves"}, {"JINXTER", "Jinxter"}, {"CORRUPT", "Corruption"}, {"FISH", "Fish!"}, {"MYTH", "Myth"}, {"WONDER", "Wonderland"}};
    std::string s;
    for (char c : stem) s += c >= 'a' && c <= 'z' ? char(c - 32) : c;
    for (auto& t : T) if (s == t[0]) return t[1];
    return stem;
}
const FileUse USE = {"Adventures", FOLDER, "Where to find some", {{".z3", "Story"}, {".z5", "Story"}, {".z8", "Story"}, {".z4", "Story"}, {".z1", "Story"}, {".z2", "Story"}, {".z7", "Story"}, {".dat", "Story"}, {".mag", "Story"}, {".zblorb", "Story"}, {".zlb", "Story"}}, GO_STORY, titleOf, ".now"};

struct Size { const Font* font; const Font* bold; int line, up, even; };       // up: how far above its line a letter's box starts. even: which of the letters that are all as wide
const Size SIZES[4] = {{&SMALL, nullptr, 16, -1, 0}, {&TEXT, &BOLD, 20, -2, 1}, {&BIG, nullptr, 26, -1, 2}, {&HUGE_, nullptr, 32, -3, 3}};

std::string stemOf(const std::string& s) { return s.substr(0, s.rfind('.')); }

class Tale : public story::Stage {
public:
    Tale(Fat& c, FilePlace p) : card(c), place(std::move(p)) {}
    int go = 0;                                      // where to next. 0: the list of stories

    void play() {
        std::string file, why;
        fill(0, 0, W, H, 0);
        ui::text((W - width("Opening it\u2026", BOLD)) / 2, 106, "Opening it\u2026", BOLD);
        if (!card.read(place.folder, place.name, file)) { ask("It couldn't be opened", place.name + " has gone, or it's too big.", "OK"); return; }
        teller = story::open(std::move(file), *this, why);
        if (!teller) { ask("That can't be played", why, "OK"); return; }
        self = this;
        ui::leaving = [] { self->keepPlace(); };
        settle();
        if (!goOn()) forget();
        for (;;) {
            teller->tell();
            if (!teller->over()) break;
            card.remove(FOLDER, nowFile());
            if (teller->wrong()) { endLine(); say(std::string("[It can't go on. ") + teller->wrong() + "]\n"); }
            if (!again()) { ended = true; break; }
            forget();
            teller->afresh();
        }
        if (!ended) keepPlace();
        ui::leaving = nullptr;
        self = nullptr;
    }

    // ------------------------------------------------ what the story says

    void print(uint32_t c) override {
        if (inTop) {
            if (c == '\n') { cx = 0; cy++; return; }
            if (cy < MOST_ROWS && cx < GRID) { cells[cy * GRID + cx] = {uint16_t(c), uint8_t(now_)}; topChanged = true; }
            cx++;
            return;
        }
        put(c, uint8_t(now_));
    }
    void style(int s) override { now_ = s; }
    void status(const std::string& a, const std::string& b) override { bar = true; if (where_ != a || rest != b) { where_ = a; rest = b; topChanged = true; } }
    void split(int n) override { rows_ = std::clamp(n, 0, MOST_ROWS); if (rows_ > tallest) { tallest = rows_; topChanged = true; } if (cy >= rows_) cx = cy = 0; }
    void window(int n) override { inTop = n; if (n) cx = cy = 0; }
    void cursor(int r, int c) override { cy = std::clamp(r - 1, 0, 255); cx = std::clamp(c - 1, 0, 255); }
    void where(int& r, int& c) override { r = cy + 1; c = cx + 1; }
    void clear(int n) override {
        if (n < 0 || n == 1) { std::fill(cells, cells + MOST_ROWS * GRID, Cell()); topChanged = true; cx = cy = 0; }
        if (n == -1) { rows_ = tallest = 0; inTop = false; }
        if (n <= 0) { endLine(); begins = all.size(); lay(all.size()); seen = lines.size() - 1; everything = true; }
    }
    void clearLine() override { if (inTop && cy < MOST_ROWS) for (int i = cx; i < GRID; i++) cells[cy * GRID + i] = Cell(); topChanged = true; }
    int columns() const override { return GRID; }
    int rows() const override { return 24; }
    uint32_t chance() override { return hw::ticks() ^ hw::clock(); }
    void beep(int n) override { hw::beep(n == 2 ? 400 : 1000); for (const uint32_t t = hw::ticks(); hw::ticks() - t < hw::TIMER / 8;) hw::rest(); hw::beep(0); }
    int whichPart() override { const size_t k = digit(); return k == std::string::npos ? 1 : place.name[k] - '0'; }
    bool part(int n, std::string& f) override {
        const size_t k = digit();
        if (k == std::string::npos || n < 0 || n > 9) return false;
        std::string s = place.name;
        s[k] = char('0' + (n ? n : (s[k] - '0' + 1) % 10));
        return card.read(place.folder, s, f);
    }
    // The one with the same name but for its ending, or the same but for its number too.
    bool beside(const char* end, uint32_t from, uint32_t n, std::string& to, int part) override {
        if (besideEnd != end || besidePart != part) {
            besideEnd = end; besidePart = part;
            const size_t k = digit();
            std::string s = place.name;
            if (part && k != std::string::npos) s[k] = char('0' + part);
            if (!card.open(place.folder, stemOf(s) + end, besideFile) && (k == std::string::npos || !card.open(place.folder, stemOf(s.erase(k, 1)) + end, besideFile))) besideFile = {};
        }
        to.clear();
        if (from >= besideFile.size) return false;
        n = std::min(n, besideFile.size - from);
        uint8_t b[512];
        while (n) {
            const uint32_t at = besideFile.at(from / 512), a = from % 512, k = std::min(n, 512 - a);
            if (!at || !card.raw(at, b, false)) return false;
            to.append(reinterpret_cast<const char*>(b) + a, k);
            from += k; n -= k;
        }
        return true;
    }
    // It goes down the right, in the screen's four greys, with what's lost in each dot made up for in those round it.
    void picture(int w, int h, std::vector<uint8_t> d) override {
        const int was = wide();
        if (!w || !h) { shot = {}; pictureChanged(was); return; }
        const int most = H - BAR - 14;
        int tw = w, th = h;
        if (tw > WIDEST) { th = th * WIDEST / tw; tw = WIDEST; }
        if (th > most) { tw = tw * most / th; th = most; }
        shot.w = tw = std::max(4, tw & ~3); shot.h = th = std::max(1, th);
        shot.dots.assign(size_t(tw / 4 * th), 0);
        std::vector<int16_t> over(size_t(tw + 2) * 2);
        int16_t *now = over.data() + 1, *then = now + tw + 2;
        for (int y = 0; y < th; y++) {
            const uint8_t* p = &d[size_t(y * h / th * w)];
            for (int i = -1; i <= tw; i++) then[i] = 0;
            for (int x = 0; x < tw; x++) {
                const int dark = 255 - p[tw == w ? x : x * w / tw] + now[x] / 16, v = std::clamp((dark + 42) / 85, 0, 3), e = dark - v * 85;
                shot.dots[size_t(y * (tw / 4) + x / 4)] |= uint8_t(v << (x & 3) * 2);
                now[x + 1] = int16_t(now[x + 1] + e * 7); then[x - 1] = int16_t(then[x - 1] + e * 3); then[x] = int16_t(then[x] + e * 5); then[x + 1] = int16_t(then[x + 1] + e);
            }
            std::swap(now, then);
        }
        pictures = true;
        pictureChanged(was);
    }
    int pressed() override {
        ui::poll();
        ui::watch = [] { return true; };
        int k = 0;
        for (;;) {
            const Event e = ui::wait();
            if (e.kind == Event::DATA) break;
            if (e.kind != Event::KEY || !e.key) continue;
            if (isGo(e.key) && e.key != GO_STORY) go = e.key; else if (e.key == ENTER) k = story::K_ENTER; else if (e.key == ESC) k = story::K_ESCAPE; else if (e.key >= 32 && e.key < 127) k = e.key;
            break;
        }
        ui::watch = nullptr;
        return k;
    }
    void transcript(uint32_t c) override { written += utf8(c); }
    bool leaving() override {                        // it's been thinking for a while
        ui::poll();
        ui::watch = [] { return true; };
        while (!go) { const Event e = ui::wait(); if (e.kind == Event::DATA) break; if (e.kind == Event::KEY && isGo(e.key) && e.key != GO_STORY) go = e.key; if (e.kind == Event::KEY && e.key == ESC && ++escapes > 2) go = GO_HOME; }
        ui::watch = nullptr;
        return go;
    }

    // ------------------------------------------------ what's said to it

    int line(std::string& s, size_t most, int tenths, const std::string& ends) override {
        escapes = 0;
        flush();
        if (!page()) return story::LEFT;
        // Whatever's there already is the story's own, and now it's ours to change.
        if (!s.empty()) { size_t n = 0; for (size_t i = 0; i < s.size(); next(s, i)) n++; if (all.size() >= n) all.resize(all.size() - n); }
        Field f;
        f.most = most;
        f.set(!half.empty() && s.empty() ? half : s); half.clear();
        const size_t from = all.size();
        int back = 0;
        auto show = [&] { all.resize(from); for (size_t i = 0; i < f.text.size();) all.push_back({uint16_t(next(f.text, i)), story::STRONG}); lay(from); size_t n = 0; for (size_t i = 0; i < f.at; next(f.text, i)) n++; at = from + n; draw(); };
        auto done = [&](int k) { at = NONE; s = f.text; all.resize(from); for (size_t i = 0; i < s.size();) all.push_back({uint16_t(next(s, i)), story::STRONG}); if (k == story::K_ENTER) all.push_back({'\n', 0}); lay(from); settleTop(); return k; };
        show();
        teller->paint();
        if (everything || picturesOwn) show();
        uint32_t due = hw::ticks() + uint32_t(tenths) * (hw::TIMER / 10);
        for (;;) {
            const Event e = next_(tenths ? &due : nullptr);
            if (e.kind == Event::DATA) { s = f.text; at = NONE; all.resize(from); half.clear(); show(); at = NONE; seen = lines.size() - 1; const size_t n = all.size(); (void)n; return story::TIME_UP; }
            if (e.kind == Event::PEN) {
                std::string w = wordAt(e.x, e.y);
                if (w.empty()) continue;
                if (f.at && f.text[f.at - 1] != ' ') w = " " + w;
                f.put(w + " ");
                show();
                continue;
            }
            if (e.kind != Event::KEY || !e.key) continue;
            int k = e.key;
            if (k == DO_MENU) {
                k = menuHere();
                if (k == BACK_ONE) { all.resize(from); lay(from); at = NONE; endLine(); say(turns ? "[Taken back]\n\n>" : "[There's nothing to take back]\n\n>"); turns = std::max(0, turns - 1); settleTop(); return story::TOOK_BACK; }
                if (k == PICTURES) { const int was = wide(); hidden = !hidden; at = NONE; if (was != wide()) wrapAgain(); show(); continue; }
                if ((k == SAVE_IT || k == RESTORE_IT || k == START_IT) && !teller->typed()) {
                    std::string s2;
                    if (k == SAVE_IT) save(teller->keep());
                    else if (k == RESTORE_IT ? restore(s2) : ask("Start again?", "Where you are now is lost, unless you've saved it.", "Start again", "Don't") == 0) {
                        if (k == START_IT) { forget(); shot = {}; teller->afresh(); return story::ELSEWHERE; }
                        if (teller->resume(s2)) { all.resize(from); lay(from); at = NONE; endLine(); say("[Restored]\n\n>"); settleTop(); return story::ELSEWHERE; }
                        ask("That can't be gone back to", "It's from another game, or it's damaged.", "OK");
                    }
                    everything = topChanged = true; show();
                    continue;
                }
                if (k == SAVE_IT || k == RESTORE_IT || k == START_IT) { f.set(k == SAVE_IT ? "save" : k == RESTORE_IT ? "restore" : "restart"); show(); return done(story::K_ENTER); }
            }
            if (look(k)) continue;
            if (isGo(k)) { if (k == GO_STORY) continue; go = k; half = f.text; all.resize(from); lay(from); at = NONE; return story::LEFT; }
            if (k == LIST) { half = f.text; all.resize(from); lay(from); at = NONE; return story::LEFT; }
            const char theirs = k == UP ? char(story::K_UP) : k == DOWN ? char(story::K_DOWN) : k == LEFT ? char(story::K_LEFT) : k == RIGHT ? char(story::K_RIGHT) : 0;
            if (theirs && ends.find(theirs) != std::string::npos) return done(uint8_t(theirs));
            if (e.ctrl && k >= '0' && k <= '9' && ends.find(char(story::K_F1 + (k - '0' + 9) % 10)) != std::string::npos) return done(story::K_F1 + (k - '0' + 9) % 10);
            if (k == ENTER) {
                if (f.text.find_first_not_of(' ') != std::string::npos && (said.empty() || said[0] != f.text)) { said.insert(said.begin(), f.text); if (said.size() > 20) said.pop_back(); }
                turns = std::min(turns + 1, 20);     // that's as many as they all remember
                return done(story::K_ENTER);
            }
            if (k == UP) { if (back < int(said.size())) f.set(said[size_t(back++)]); }
            else if (k == DOWN) { if (back > 1) f.set(said[size_t(--back - 1)]); else { back = 0; f.set(""); } }
            else if (k == ESC) f.set("");
            else if (k == DO_CLIP) f.put(ui::clip);
            else if (k == TAB || !f.key(e)) continue;
            show();
        }
    }

    int key(int tenths) override {
        escapes = 0;
        flush();
        if (!page()) return story::LEFT;
        at = NONE;
        draw();
        teller->paint();
        if (everything || picturesOwn) draw();
        uint32_t due = hw::ticks() + uint32_t(tenths) * (hw::TIMER / 10);
        for (;;) {
            const Event e = next_(tenths ? &due : nullptr);
            if (e.kind == Event::DATA) return story::TIME_UP;
            if (e.kind == Event::PEN) { settleTop(); return ' '; }
            if (e.kind != Event::KEY || !e.key) continue;
            int k = e.key;
            if (k == DO_MENU) k = menuHere(false);
            if (look(k)) continue;
            if (isGo(k)) { if (k == GO_STORY) continue; go = k; return story::LEFT; }
            if (k == LIST) return story::LEFT;
            settleTop();
            switch (k) {
                case ENTER: return story::K_ENTER;
                case BACK: case FORWARD: return story::K_DELETE;
                case ESC: return story::K_ESCAPE;
                case UP: return story::K_UP;
                case DOWN: return story::K_DOWN;
                case LEFT: return story::K_LEFT;
                case RIGHT: return story::K_RIGHT;
            }
            if (e.ctrl && k >= '0' && k <= '9') return story::K_F1 + (k - '0' + 9) % 10;
            if (k >= 32 && k < 256 && k != 127) return k;
        }
    }

    // ------------------------------------------------ saved games

    bool save(const std::string& s) override {
        flush(); page();
        std::string name = "Saved " + std::to_string(savedNames().size() + 1);
        bool good = false;
        while (askWords("Save the game", "What to call it", name) && !name.empty()) {
            std::string f;
            for (char c : name) f += strchr("\"*/:<>?\\|", c) ? '-' : c;
            f = stemOf(place.name) + " - " + f + ".qzl";
            const std::vector<std::string> l = savedNames();
            if (std::find(l.begin(), l.end(), f) != l.end() && ask("There's one called that", "Write over it?", "Write over it", "Another name") != 0) continue;
            good = card.write(FOLDER, f, s, now().dos);
            if (!good) ask("It couldn't be saved", "The card may be full, locked or out of its slot.", "OK");
            break;
        }
        everything = topChanged = true;
        return good;
    }
    bool restore(std::string& s) override {
        flush(); page();
        const std::vector<std::string> l = savedNames();
        std::vector<std::string> names;
        const size_t skip = stemOf(place.name).size() + 3;
        for (auto& f : l) names.push_back(stemOf(f).substr(skip));
        bool good = false;
        if (names.empty()) ask("Nothing's been saved", "SAVE, or Save in the menu, keeps where you are.", "OK");
        else if (const int n = pick("Which saved game?", names); n >= 0) { good = card.read(FOLDER, l[size_t(n)], s, 300000); turns = 0; }
        everything = topChanged = true;
        return good;
    }

private:
    static Tale* self;
    static constexpr size_t NONE = size_t(-1);
    Fat& card;
    FilePlace place;
    std::unique_ptr<story::Teller> teller;
    bool ended = false;
    int escapes = 0, turns = 0;

    struct { int w = 0, h = 0; std::vector<uint8_t> dots; } shot;                 // the picture, if there's one: four dots to a byte
    bool pictures = false, hidden = false;           // whether it's got any, and whether they're not wanted
    static constexpr int WIDEST = 304;
    std::string besideEnd; int besidePart = 0; Fat::Whole besideFile;
    size_t digit() const { return place.name.find_last_of("0123456789"); }
    // How much of the screen the words have.
    int wide() const { return shot.w && !hidden ? W - std::max(shot.w, 256) - 10 : W; }
    void pictureChanged(int was) { if (was != wide()) wrapAgain(); else picturesOwn = true; }
    bool picturesOwn = false;                        // it's only that that needs drawing
    void wrapAgain() {
        const size_t first = seen < lines.size() ? lines[seen] : all.size();
        back = 0; lay(0); laid = all.size();
        seen = size_t(std::upper_bound(lines.begin(), lines.end(), first) - lines.begin()) - 1;
        everything = topChanged = true;
    }
    void drawPicture() {
        picturesOwn = false;
        if (wide() == W) return;
        const int x = (wide() + (W - wide() - shot.w) / 2) & ~3, y = head() + 6;
        fill(wide(), head(), W - wide(), H - head(), 0);
        frame(x - 1, y - 1, shot.w + 2, shot.h + 2, 3);
        for (int j = 0; j < shot.h && y + j < H; j++) memcpy(hw::screen + (y + j) * hw::LINE + x / 4, &shot.dots[size_t(j * (shot.w / 4))], size_t(shot.w / 4));
    }

    struct Cell { uint16_t c = ' '; uint8_t a = 0; };
    Cell cells[MOST_ROWS * GRID];
    int cx = 0, cy = 0, rows_ = 0, tallest = 0, now_ = 0;
    bool inTop = false, bar = false, topChanged = true, everything = true;
    std::string where_, rest;

    struct Letter { uint16_t c; uint8_t a; };
    std::vector<Letter> all;                         // everything that's been said
    std::vector<uint32_t> lines{0};                  // where each line of it begins
    size_t begins = 0, seen = 0, at = NONE;          // where the screen was last cleared; the first line that hasn't been on it; and the cursor
    size_t dirty = 0;                                // the first line that's changed since it was drawn
    int back = 0, drawnTop = -1, drawnHead = -1;                 // how many lines up it's being looked at
    std::vector<std::string> said;
    std::string half, written;                       // a line that was being typed; and a transcript

    const Size& size() const { return SIZES[std::min<int>(settings.size, 3)]; }
    // One line all in reverse is the same sort of thing as the oldest games have, so it's shown like that.
    bool oneBar() const { if (bar) return true; if (tallest != 1 || rows_ > 1) return false; int n = 0; for (int i = 0; i < GRID; i++) n += cells[i].a & story::REVERSED; return n > GRID * 3 / 4; }
    int head() const { return oneBar() ? BAR + 1 : tallest ? tallest * TALL + 3 : 0; }
    int fits() const { return (H - head() - 4) / size().line; }

    static int advance(const Letter& l, const Size& z) {
        if (l.c == '\n') return 0;
        if (l.a & story::EVEN) { int w, h; Screen::letterSize(z.even, w, h); return w; }
        return glyph(l.c, l.a & story::STRONG && z.bold ? *z.bold : *z.font).advance;
    }
    void put(uint32_t c, uint8_t a) {
        if (c > 0xFFFF) c = '?';
        all.push_back({uint16_t(c), a});
    }
    void say(const std::string& s) { for (size_t i = 0; i < s.size();) put(next(s, i), 0); }
    void endLine() { if (!all.empty() && all.back().c != '\n') put('\n', 0); }
    // Puts what's from there on in lines again.
    void lay(size_t from) {
        const Size& z = size();
        while (lines.size() > 1 && lines.back() > from) lines.pop_back();
        if (lines.size() > 1 && lines.back() == from && from && all[from - 1].c != '\n') lines.pop_back();
        dirty = std::min(dirty, lines.size() - 1);
        size_t i = lines.back(), space = NONE;
        int x = LEFT_EDGE;
        for (; i < all.size(); i++) {
            if (all[i].c == '\n') { lines.push_back(uint32_t(i + 1)); x = LEFT_EDGE; space = NONE; continue; }
            const int w = advance(all[i], z);
            if (all[i].c == ' ') space = i;
            else if (x + w > wide() - ROOM) { const size_t cut = space != NONE ? space + 1 : i; lines.push_back(uint32_t(cut)); i = cut; space = NONE; x = LEFT_EDGE; if (i < all.size()) i--; continue; }
            x += w;
        }
    }
    size_t laid = 0;                                 // how much of it has been
    void flush() {
        lay(std::min(laid, all.size()));
        laid = all.size();
        keepTranscript();
        if (all.size() <= MOST) return;
        // The oldest goes, a paragraph at a time.
        size_t cut = all.size() - MOST * 3 / 4;
        while (cut < all.size() && all[cut - 1].c != '\n') cut++;
        size_t k = 0;
        while (k < lines.size() && lines[k] < cut) k++;
        all.erase(all.begin(), all.begin() + long(cut));
        lines.erase(lines.begin(), lines.begin() + long(k));
        for (auto& l : lines) l -= uint32_t(cut);
        if (lines.empty() || lines[0]) lines.insert(lines.begin(), 0);
        begins = begins > cut ? begins - cut : 0; seen = seen > k ? seen - k : 0; laid -= cut;
        everything = true;
    }
    size_t firstShown() const {                      // the line at the top, when it isn't being looked back at
        size_t b = 0;
        if (begins) b = size_t(std::lower_bound(lines.begin(), lines.end(), begins) - lines.begin());
        return std::max(b, lines.size() > size_t(fits()) ? lines.size() - size_t(fits()) : 0);
    }

    // Shows what hasn't been seen, a screen at a time. False if it's being left.
    bool page() {
        at = NONE;
        for (;;) {
            const size_t f = size_t(fits());
            if (lines.size() <= seen + f) break;
            // As much as there's room for, less one that was at the bottom before, so that the eye can find its place.
            limit = seen + f;
            draw();
            const char* t = "More";
            const int w = width(t, SMALL) + 16;
            fill(W - w - 8, H - 19, w, 17, 0); ui::text(W - w, H - 20, t, SMALL); invert(W - w - 8, H - 19, w, 17);
            const Event e = next_(nullptr);
            everything = true;
            limit = NONE;
            if (e.kind == Event::KEY) {
                if (isGo(e.key) && e.key != GO_STORY) { go = e.key; seen = lines.size(); return false; }
                if (e.key == DO_BIGGER || e.key == DO_SMALLER) { look(e.key); continue; }
                if (e.key == ESC) { seen = lines.size(); break; }
                if (e.key >= DO_MENU && e.key < DO_END) continue;
            } else if (e.kind != Event::PEN) continue;
            seen += f - 1;
        }
        seen = lines.size() - 1;
        return true;
    }
    size_t limit = NONE;                             // the line after the last that's to be shown

    // Once something's been typed, a window along the top that's been made smaller is.
    void settleTop() { if (tallest != rows_) { tallest = rows_; topChanged = everything = true; } laid = std::min(laid, all.size()); seen = lines.size() - 1; }

    // ------------------------------------------------ drawing it

    void drawTop() {
        topChanged = false;
        const int h = head();
        if (!h) return;
        fill(0, 0, W, h, 0);
        if (oneBar()) {
            std::string a = where_, b = rest;
            if (!bar) {                              // what's before a wide space, and what's after it
                a.clear(); b.clear();
                bool after = false;
                for (int i = 0, gap = 1; i < GRID; i++) {
                    if (cells[i].c == ' ') { gap++; continue; }
                    std::string& to = !a.empty() && (after || gap > 2) ? (after = true, b) : a;
                    if (gap && !to.empty()) to += gap > 2 ? "   " : " ";
                    to += utf8(cells[i].c); gap = 0;
                }
            }
            const int r = std::max(W / 3, W - 12 - width(b));
            ui::text(10, 0, fitted(a, b.empty() ? W - 24 : r - 24, BOLD), BOLD);
            ui::text(r, 0, b, TEXT, 3, W);
            invert(0, 0, W, BAR);
            return;
        }
        int lows = 0;
        for (int j = 0; j < tallest; j++) {
            for (int i = 0; i < GRID; i++) { const Cell& c = cells[j * GRID + i]; if (c.c == ' ' && !(c.a & story::REVERSED)) continue; Screen::drawLetter(0, i * CELL, 1 + j * TALL + 1, c.c, uint8_t((c.a & story::STRONG ? Screen::BOLD : 0) | (c.a & story::SLOPING ? Screen::UNDER : 0))); }
            // What's reversed is, with the space round it too.
            for (int i = 0; i < GRID; i++) if (cells[j * GRID + i].a & story::REVERSED) { int k = i; while (k < GRID && cells[j * GRID + k].a & story::REVERSED) k++; invert(i * CELL, 1 + j * TALL, (k - i) * CELL, TALL); lows |= j == tallest - 1; i = k; }
        }
        if (!lows) fill(0, h - 1, W, 1, 2);
    }
    void drawLine(size_t n, int y) {
        const Size& z = size();
        const size_t a = lines[n];
        size_t b = n + 1 < lines.size() ? lines[n + 1] : all.size();
        while (b > a && all[b - 1].c == '\n') b--;
        fill(0, y, wide(), z.line, 0);
        int x = LEFT_EDGE;
        above = y; below = y + z.line;
        for (size_t i = a; i < b;) {
            size_t k = i;
            while (k < b && all[k].a == all[i].a) k++;
            const uint8_t s = all[i].a;
            const int from = x;
            for (; i < k; i++) {
                if (at == i) fill(x - 1, y + 1, 2, z.line - 2, 3);
                const int w = advance(all[i], z);
                if (s & story::EVEN) { int lw, lh; Screen::letterSize(z.even, lw, lh); if (all[i].c != ' ') Screen::drawLetter(z.even, x, y + (z.line - lh) / 2 + 1, all[i].c, s & story::STRONG ? Screen::BOLD : 0); }
                else if (all[i].c != ' ') {
                    char u[4]; const std::string t = utf8(all[i].c); memcpy(u, t.data(), t.size());
                    const Font& f = s & story::STRONG && z.bold ? *z.bold : *z.font;
                    ui::text(x, y + z.up, std::string_view(u, t.size()), f);
                    if (s & story::STRONG && !z.bold) ui::text(x + 1, y + z.up, std::string_view(u, t.size()), f);
                }
                x += w;
            }
            if (s & story::SLOPING) fill(from, y + z.line - 2, x - from, 1, 2);
            if (s & story::REVERSED) invert(from, y, x - from, z.line);
        }
        above = 0; below = H;
        if (at == b && n + 1 == lines.size()) fill(x, y + 1, 2, z.line - 2, 3);
    }
    void draw() {
        const int h = head(), f = fits();
        const Size& z = size();
        if (drawnHead != h) { drawnHead = h; everything = topChanged = true; }
        if (everything) topChanged = true;
        if (topChanged) drawTop();
        size_t end = std::min(limit, lines.size()), first = limit != NONE ? (end > size_t(f) ? end - size_t(f) : 0) : firstShown();
        if (limit != NONE && begins) first = std::max(first, size_t(std::lower_bound(lines.begin(), lines.end(), begins) - lines.begin()));
        if (back) { back = std::min(back, int(first)); first -= size_t(back); }
        if (int(first) != drawnTop) { drawnTop = int(first); everything = true; }
        if (everything) { fill(0, h, wide(), H - h, 0); drawPicture(); } else if (picturesOwn) drawPicture();
        for (int i = 0; i < f; i++) {
            const size_t n = first + size_t(i);
            if (n >= end) { if (!everything && n <= end + 1) fill(0, h + 2 + i * z.line, wide(), z.line, 0); continue; }
            if (everything || n >= dirty || n + 1 == lines.size()) drawLine(n, h + 2 + i * z.line);
        }
        if (back) { const int tall = H - h - 4, b = std::max(12, tall * f / int(lines.size())); fill(wide() - 5, h + 2 + (tall - b) * int(first) / std::max(1, int(lines.size()) - f), 3, b, 2); }
        everything = false;
        dirty = lines.size() ? lines.size() - 1 : 0;
    }

    // Keys that only change how it's seen.
    bool look(int k) {
        const int f = fits();
        switch (k) {
            case PAGEUP: back += f - 1; draw(); return true;
            case PAGEDOWN: if (!back) return true; back = std::max(0, back - (f - 1)); draw(); if (!back) { everything = true; draw(); } return true;
            case DO_BIGGER: case DO_SMALLER: {
                const int n = std::clamp(settings.size + (k == DO_BIGGER ? 1 : -1), 0, 3);
                if (n == settings.size) return true;
                // Where it had got to is the same letters, on another line.
                const size_t was = seen < lines.size() ? lines[seen] : all.size();
                settings.size = uint8_t(n); settingsChanged = true;
                back = 0; lay(0); seen = size_t(std::upper_bound(lines.begin(), lines.end(), was) - lines.begin()) - 1;
                everything = true; draw();
                return true;
            }
        }
        if (back && k != DO_MENU) { back = 0; everything = true; draw(); }
        return false;
    }
    // The word that's been tapped.
    std::string wordAt(int px, int py) {
        const Size& z = size();
        const int row = (py - head() - 2) / z.line;
        if (py < head() + 2 || row >= fits() || px >= wide()) return "";
        const size_t n = size_t(drawnTop + row);
        if (n >= lines.size()) return "";
        const size_t b = n + 1 < lines.size() ? lines[n + 1] : all.size();
        int x = LEFT_EDGE;
        auto part = [&](size_t i) { const uint32_t c = all[i].c; return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c >= 0xC0 || c == '-' || c == '\'' || c == 0x2019; };
        for (size_t i = lines[n]; i < b; i++) {
            const int w = advance(all[i], z);
            if (px < x + w && all[i].c != '\n') {
                if (!part(i)) return "";
                size_t a = i, e = i;
                while (a > 0 && part(a - 1)) a--;
                while (e < all.size() && part(e)) e++;
                std::string s;
                for (; a < e; a++) { uint32_t c = all[a].c; if (c >= 'A' && c <= 'Z') c += 32; if (c == 0x2019) c = '\''; s += utf8(c); }
                while (!s.empty() && (s.back() == '-' || s.back() == '\'')) s.pop_back();
                return s;
            }
            x += w;
        }
        return "";
    }

    Event next_(const uint32_t* due) {
        static uint32_t when;
        if (due) { when = *due; ui::watch = [] { return int32_t(hw::ticks() - when) >= 0; }; }
        for (;;) {
            const Event e = ui::wait();
            if (e.kind == Event::TICK || e.kind == Event::MOVE || e.kind == Event::UP) continue;
            ui::watch = nullptr;
            return e;
        }
    }

    // ------------------------------------------------ the menu

    enum { BACK_ONE = 0x160000, SAVE_IT, RESTORE_IT, START_IT, LIST, PICTURES };
    int menuHere(bool typing = true) {
        static const Item I[] = {{"Take back the last move", BACK_ONE}, {"Save\u2026", SAVE_IT}, {"Restore\u2026", RESTORE_IT}, {"Start again", START_IT}, {"Bigger text", DO_BIGGER}, {"Smaller text", DO_SMALLER}, {"Paste", DO_CLIP}, {"Another story", LIST}, {"Home", GO_HOME}};
        Item mine[10];
        std::copy(I, I + 9, mine); std::copy_backward(mine + 7, mine + 9, mine + 10);
        mine[7] = {hidden ? "Show the pictures" : "Hide the pictures", PICTURES};
        const int k = !typing ? menu(I + 7, 2).key : pictures ? menu(mine, 10).key : menu(I, 9).key;
        return k == GO_HOME ? GO_HOME : k;
    }
    bool again() {
        flush();
        page();
        at = NONE; everything = true;
        const std::string was = half;
        endLine(); say("\n[That's the end. Enter plays it again, and Esc goes back.]");
        flush(); page(); draw();
        for (;;) {
            const Event e = next_(nullptr);
            if (e.kind == Event::PEN) return false;
            if (e.kind != Event::KEY || look(e.key)) continue;
            if (e.key == ENTER) return true;
            if (e.key == ESC || e.key == DO_MENU) return false;
            if (isGo(e.key)) { go = e.key == GO_STORY ? 0 : e.key; return false; }
        }
    }

    // ------------------------------------------------ the card

    std::string nowFile() const { return stemOf(place.name) + ".now"; }
    std::vector<std::string> savedNames() {
        std::vector<Fat::Entry> l;
        card.list(FOLDER, l);
        const std::string s = stemOf(place.name) + " - ";
        std::erase_if(l, [&](const Fat::Entry& e) { return e.folder || e.name.compare(0, s.size(), s) || e.name.size() < s.size() + 5 || e.name.substr(e.name.size() - 4) != ".qzl"; });
        std::stable_sort(l.begin(), l.end(), [](const Fat::Entry& a, const Fat::Entry& b) { return a.when > b.when; });
        std::vector<std::string> n;
        for (auto& e : l) n.push_back(e.name);
        return n;
    }
    void forget() {
        all.clear(); lines.assign(1, 0); begins = seen = dirty = laid = 0; at = NONE; back = 0; turns = 0;
        std::fill(cells, cells + MOST_ROWS * GRID, Cell()); rows_ = tallest = cx = cy = now_ = 0; inTop = bar = false; everything = topChanged = true; where_.clear(); rest.clear();
    }

    // Everything as it is: where the story's got to, and what's on the screen.
    static void put2(std::string& s, uint32_t v) { s += char(v); s += char(v >> 8); }
    static constexpr char MARK[8] = {'K', 'P', 'T', 'A', 'L', 'E', '0', '1'};
    void keepPlace() {
        if (!teller || teller->over()) return;
        const std::string k = teller->keep();
        std::string s(MARK, 8);
        put2(s, uint32_t(k.size())); put2(s, uint32_t(k.size() >> 16)); s += k;
        s += char(rows_); s += char(inTop); s += char(now_); s += char(bar); s += char(cx); s += char(cy); s += char(std::min(turns, 250));
        auto words = [&](const std::string& w) { put2(s, uint32_t(w.size())); s += w; };
        words(where_); words(rest); words(half.substr(0, 1000));
        for (int i = 0; i < rows_ * GRID; i++) { put2(s, cells[i].c); s += char(cells[i].a); }
        const size_t n = std::min<size_t>(all.size(), 6000);
        put2(s, uint32_t(n));
        for (size_t i = all.size() - n; i < all.size(); i++) { put2(s, all[i].c); s += char(all[i].a); }
        put2(s, begins ? uint32_t(std::min(n, all.size() - begins)) : 0xFFFF);
        s += char(hidden);
        card.write(FOLDER, nowFile(), s, now().dos);
        keepTranscript();
    }
    bool goOn() {
        std::string s;
        if (!card.read(FOLDER, nowFile(), s, 400000) || s.size() < 32 || memcmp(s.data(), MARK, 8)) return false;
        size_t a = 8;
        bool good = true;
        auto one = [&]() -> uint32_t { if (a >= s.size()) { good = false; return 0; } return uint8_t(s[a++]); };
        auto two = [&] { const uint32_t v = one(); return v | one() << 8; };
        uint32_t n = two(); n |= two() << 16;
        if (n > s.size() - a) return false;
        const std::string k = s.substr(a, n);
        a += n;
        forget();
        rows_ = tallest = std::min<int>(int(one()), MOST_ROWS); inTop = one(); now_ = int(one() & 15); bar = one(); cx = int(one()); cy = int(one()); turns = int(one());
        auto words = [&] { const uint32_t l = two(); std::string w; if (l > s.size() - a) good = false; else { w = s.substr(a, l); a += l; } return w; };
        where_ = words(); rest = words(); half = words();
        for (int i = 0; i < rows_ * GRID; i++) { cells[i].c = uint16_t(two()); cells[i].a = uint8_t(one()); }
        n = two();
        for (uint32_t i = 0; i < n && good; i++) { const uint32_t c = two(); all.push_back({uint16_t(c), uint8_t(one())}); }
        const uint32_t b = two();
        hidden = a < s.size() && s[a];
        if (!good || !teller->resume(k)) { forget(); half.clear(); return false; }
        begins = b == 0xFFFF || b > all.size() ? 0 : all.size() - b;
        turns = 0;
        flush();
        seen = lines.size() - 1;
        return true;
    }
    void keepTranscript() {
        if (written.empty()) return;
        std::string s, f = stemOf(place.name) + " transcript.txt";
        card.read(FOLDER, f, s);
        if (s.size() + written.size() < Fat::BIGGEST) { for (char c : written) { if (c == '\n') s += '\r'; s += c; } card.write(FOLDER, f, s, now().dos); }
        written.clear();
    }
};
Tale* Tale::self = nullptr;
}

int tales(Fat& card, const char* story) {
    card.makeFolder(FOLDER, now().dos);
    FilePlace p;
    std::string note;
    if (story) {
        const std::string s = story; const size_t cut = s.rfind('/');
        p = {cut == s.npos ? "" : s.substr(0, cut), s.substr(cut + 1)};
        std::unique_ptr<Tale> t(new Tale(card, p));
        t->play();
        return t->go ? t->go : GO_HOME;
    }
    for (;;) {
        int go = 0;
        switch (chooseFile(card, USE, p, go, note)) {
            case Chosen::LEAVE: return go ? go : GO_HOME;
            case Chosen::FRESH:
                ask("Stories go in STORIES on the card", "Infocom's, as .z3, .z5 or .dat files. Level 9's and Scott Adams's, as .dat. Magnetic Scrolls's, as .mag, with its .gfx if you want the pictures. The Interactive Fiction Archive, ifarchive.org, has hundreds that are free.", "OK");
                break;
            case Chosen::OPEN: { std::unique_ptr<Tale> t(new Tale(card, p)); t->play(); if (t->go) return t->go; }
        }
    }
}
