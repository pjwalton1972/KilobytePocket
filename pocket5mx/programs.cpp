// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "programs.h"
#include "forms.h"
#include <algorithm>
using namespace ui;

namespace {
constexpr int TOP = 24, FOOT = 220, COLUMNS = 2, ROWS = 7, ROW = 28, ACROSS = (W - 12) / COLUMNS, PAGE = COLUMNS * ROWS;
constexpr const char* LISTED = "POCKET.RUN";
constexpr size_t MOST = 200;
int chosen = 0;

std::string big(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }
bool ends(const std::string& s, const char* e) { const std::string b = big(s), x = e; return b.size() > x.size() && !b.compare(b.size() - x.size(), x.size(), x); }

bool keep(Fat& own, const std::vector<Shortcut>& l) {
    std::string s;
    for (const Shortcut& x : l) s += (x.kind == Shortcut::BASIC ? "BASIC\t" : x.kind == Shortcut::PASCAL ? "PASCAL\t" : x.kind == Shortcut::MICRO ? "MICRO\t" : x.kind == Shortcut::STORY ? "STORY\t" : "DOS\t") + x.name + "\t" + x.path + "\n";
    if (own.write("", LISTED, s, now().dos)) return true;
    ask("That didn't work", "The card may be full, or have come out.", "OK");
    return false;
}

// Looks through the card for one. DOS is told the short names, as it doesn't know any others.
bool look(Fat& files, Shortcut::Kind kind, Shortcut& s) {
    const bool dos = kind == Shortcut::DOS, basic = kind == Shortcut::BASIC, micro = kind == Shortcut::MICRO, story = kind == Shortcut::STORY;
    std::string folder = dos ? "" : basic ? "BASIC" : micro ? "BEEB" : story ? "STORIES" : "PASCAL", shorter = folder;
    std::vector<std::pair<std::string, std::string>> up;
    for (;;) {
        std::vector<Fat::Entry> l;
        if (!files.list(folder, l) && !folder.empty()) { folder = shorter = ""; up.clear(); continue; }
        std::erase_if(l, [&](const Fat::Entry& e) {
            if (e.folder) return folder.empty() && dos && e.name == "DISKS";
            if (story) return !(ends(e.name, ".DAT") || ends(e.name, ".MAG") || ends(e.name, ".ZBLORB") || ends(e.name, ".ZLB") || (e.name.size() > 3 && big(e.name.substr(e.name.size() - 3, 2)) == ".Z" && e.name.back() >= '1' && e.name.back() <= '8'));
            if (micro) return !(ends(e.name, ".SSD") || ends(e.name, ".DSD"));
            if (kind == Shortcut::PASCAL) return !(ends(e.name, ".PAS") || ends(e.name, ".KPP"));
            return basic ? !(ends(e.name, ".BAS") || ends(e.name, ".TXT") || e.name.find('.') == std::string::npos) || e.name[0] == '_' : !(ends(e.name, ".EXE") || ends(e.name, ".COM") || ends(e.name, ".BAT")) || (folder.empty() && (big(e.name) == "COMMAND.COM" || big(e.name) == "AUTOEXEC.BAT"));
        });
        std::sort(l.begin(), l.end(), [](const Fat::Entry& a, const Fat::Entry& b) { return a.folder != b.folder ? a.folder : big(a.name) < big(b.name); });
        std::vector<std::string> names;
        if (!folder.empty()) names.push_back("Up, out of " + folder);
        for (const Fat::Entry& e : l) names.push_back(e.folder ? e.name + "\u2026" : e.name);
        if (names.empty()) { ask("There's nothing here", basic ? "Save a program in BASIC first." : story ? "Put some story files in STORIES on the card first." : micro ? "Put some BBC discs (.ssd or .dsd files) in BEEB on the card first." : !dos ? "Save a program in Pascal first." : "Put some DOS programs on the card first.", "OK"); return false; }
        const int n = pick(basic ? "Which BASIC program?" : story ? "Which story?" : micro ? "Which BBC disc?" : !dos ? "Which Pascal program?" : "Which DOS program?", names, !folder.empty() && names.size() > 1);
        if (n < 0) return false;
        if (!folder.empty() && !n) {
            const size_t a = folder.rfind('/'), b = shorter.rfind('/');
            folder = a == std::string::npos ? "" : folder.substr(0, a); shorter = b == std::string::npos ? "" : shorter.substr(0, b);
            continue;
        }
        const Fat::Entry& e = l[size_t(n) - !folder.empty()];
        auto in = [](const std::string& f, const std::string& x) { return f.empty() ? x : f + "/" + x; };
        if (e.folder) { folder = in(folder, e.name); shorter = in(shorter, e.dos); continue; }
        s.kind = kind;
        s.path = !dos ? in(folder, e.name) : in(shorter, e.dos);
        s.name = e.name.substr(0, e.name.rfind('.'));
        return askWords("My programs", "What to call it", s.name);
    }
}
}

std::vector<Shortcut> shortcuts(Fat& own) {
    std::string s;
    std::vector<Shortcut> l;
    own.read("", LISTED, s);
    for (size_t at = 0; at < s.size() && l.size() < MOST;) {
        const size_t e = std::min(s.find('\n', at), s.size()), a = s.find('\t', at), b = a == std::string::npos ? a : s.find('\t', a + 1);
        if (b < e) l.push_back({s.substr(a + 1, b - a - 1), s.substr(b + 1, e - b - 1), s[at] == 'B' ? Shortcut::BASIC : s[at] == 'P' ? Shortcut::PASCAL : s[at] == 'M' ? Shortcut::MICRO : s[at] == 'S' ? Shortcut::STORY : Shortcut::DOS});
        at = e + 1;
    }
    return l;
}

bool chooseProgram(Fat& own, Fat& files, Shortcut& s, int& go) {
    enum { RUN = 1, DOS, BASIC, PASCAL, MICRO, STORY, NAME, EARLIER, LATER, GONE };
    std::vector<Shortcut> l = shortcuts(own);
    int top = 0;
    auto cell = [&](int k) {
        const int i = k - top, x = 6 + i / ROWS * ACROSS, y = TOP + i % ROWS * ROW;
        fill(x, y, ACROSS, ROW, 0);
        if (k >= int(l.size())) return;
        const Shortcut& c = l[size_t(k)];
        const char* kind = c.kind == Shortcut::BASIC ? "BASIC" : c.kind == Shortcut::PASCAL ? "Pascal" : c.kind == Shortcut::MICRO ? "BBC" : c.kind == Shortcut::STORY ? "Story" : "DOS";
        ui::text(x + 8, y + 2, fitted(c.name, ACROSS - 76, k == chosen ? BOLD : TEXT), k == chosen ? BOLD : TEXT);
        ui::text(x + ACROSS - 16 - width(kind, SMALL), y + 4, kind, SMALL, k == chosen ? 3 : 2);
        if (k == chosen) invert(x, y, ACROSS - 6, ROW - 2);
    };
    auto draw = [&] {
        chosen = std::clamp<int>(chosen, 0, std::max<int>(0, int(l.size()) - 1));
        top = chosen / PAGE * PAGE;
        fill(0, 0, W, H, 0);
        ui::text(10, 0, "My programs", BOLD);
        invert(0, 0, W, TOP - 1);
        fill(0, FOOT, W, 1, 2);
        ui::text(10, FOOT + 1, l.empty() ? "Menu adds one    Esc goes back" : "Enter runs it    Menu adds and changes them    Esc goes back", SMALL, 2);
        if (l.empty()) {
            const char* const T[] = {"Nothing here yet", "Add a DOS program, or one that you've written yourself,", "and it'll start from here with one tap."};
            for (int i = 0; i < 3; i++) ui::text((W - width(T[i], i ? TEXT : BOLD)) / 2, 76 + i * 26, T[i], i ? TEXT : BOLD);
        }
        if (l.size() > PAGE) { const std::string s = std::to_string(top / PAGE + 1) + " of " + std::to_string((l.size() + PAGE - 1) / PAGE); ui::text(W - 14 - width(s, SMALL), FOOT + 1, s, SMALL); }
        if (!l.empty()) for (int k = top; k < top + PAGE; k++) cell(k);
    };
    auto run = [&] {
        Fat::Whole w;
        s = l[size_t(chosen)];
        const size_t cut = s.path.rfind('/');
        if (files.open(cut == std::string::npos ? "" : s.path.substr(0, cut), s.path.substr(cut + 1), w)) return true;
        ask("It isn't there now", s.path + " has been moved, or deleted.", "OK");
        draw();
        return false;
    };
    draw();
    for (;;) {
        const Event e = wait();
        const int was = chosen, n = int(l.size());
        if (e.kind == Event::PEN) {
            const int k = top + (e.x - 6) / ACROSS * ROWS + (e.y - TOP) / ROW;
            if (e.y < TOP || e.y >= TOP + ROWS * ROW || k >= n || k < top) continue;
            chosen = k; cell(was); cell(chosen);
            if (run()) return true;
            continue;
        }
        if (e.kind != Event::KEY || !e.key) continue;
        int k = e.key;
        if (k == DO_MENU || (k == ENTER && l.empty())) {
            static const Item I[] = {{"Add a DOS program\u2026", DOS}, {"Add a BASIC program\u2026", BASIC}, {"Add a Pascal program\u2026", PASCAL}, {"Add a BBC disc\u2026", MICRO}, {"Add an adventure\u2026", STORY}, {"Run it", RUN}, {"Change its name\u2026", NAME}, {"Move it up", EARLIER}, {"Move it down", LATER}, {"Take it off the list", GONE}};
            k = menu(I, l.empty() ? 5 : 10).key;
            bool changed = false;
            switch (k) {
                case RUN: if (run()) return true; continue;
                case DOS: case BASIC: case PASCAL: case MICRO: case STORY: { Shortcut x; if (l.size() < MOST && look(files, Shortcut::Kind(k - DOS), x)) { l.push_back(x); chosen = int(l.size()) - 1; changed = true; } break; }
                case NAME: changed = askWords("My programs", "What to call it", l[size_t(chosen)].name); break;
                case EARLIER: case LATER: { const int to = chosen + (k == LATER ? 1 : -1); if (to >= 0 && to < n) { std::swap(l[size_t(chosen)], l[size_t(to)]); chosen = to; changed = true; } break; }
                case GONE: l.erase(l.begin() + chosen); changed = true; break;
                default: if (isGo(k)) { go = k; return false; } continue;
            }
            if (changed && !keep(own, l)) l = shortcuts(own);
            draw();
            continue;
        }
        switch (k) {
            case ESC: go = 0; return false;
            case ENTER: case ' ': if (n && run()) return true; continue;
            case UP: if (chosen) chosen--; break;
            case DOWN: case TAB: if (chosen + 1 < n) chosen++; break;
            case LEFT: if (chosen >= ROWS) chosen -= ROWS; break;
            case RIGHT: chosen = std::min(chosen + ROWS, std::max(0, n - 1)); break;
            case PAGEUP: chosen = std::max(0, chosen - PAGE); break;
            case PAGEDOWN: chosen = std::min(chosen + PAGE, std::max(0, n - 1)); break;
            case HOME: chosen = 0; break;
            case END: chosen = std::max(0, n - 1); break;
            default:
                if (isGo(k)) { go = k; return false; }
                for (int i = 1; i <= n; i++) if (const std::string& x = l[size_t((chosen + i) % n)].name; !x.empty() && (x[0] | 32) == (k | 32)) { chosen = (chosen + i) % n; break; }
        }
        if (chosen == was) continue;
        if (chosen / PAGE * PAGE != top) draw(); else { cell(was); cell(chosen); }
    }
}
