// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"context"
	_ "embed"
	"fmt"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
)

//go:embed heavy.txt
var heavyList string

const (
	quiet = 10 * time.Minute // before a Psion's page is closed
	most  = 6                // how many have pages open at once
	// Frog is one of the places to look for words. It used to be the only one, so older settings have it.
	Frog = "https://frogfind.com/?q=%s"
)

// Settings are the person's own choices.
type Settings struct {
	Search     string   `json:"search"` // where to look first: one of engines, or an address with %s in it. Empty is for whichever's best
	Brave      string   `json:"brave"`  // the person's own keys
	Marginalia string   `json:"marginalia"`
	Searxng    string   `json:"searxng"` // where the person's own is
	Off        []string `json:"off"`     // places that aren't to be asked
	Engines    []string `json:"engines"` // which search engines SearXNG is to ask, or none for its own choice
	Afresh     bool     `json:"afresh"`  // don't remember what's been found
	Pictures   bool     `json:"pictures"`
	Files      bool     `json:"files"`
	Heavy      bool     `json:"heavy"` // use the list of websites that there's no point sending
	Blocked    string   `json:"blocked"`
	Home       bool     `json:"home"` // let Psions open pages on the home network
}

func Usual() Settings { return Settings{Pictures: true, Files: true, Heavy: true} }

// Server opens pages for Psions, each of which has its own cookies.
type Server struct {
	Settings func() Settings
	folder   string
	fence    *Fence
	browser  browser
	most     int // pages at once
	mu       sync.Mutex
	tabs     map[string]*Tab
	rests    map[string]rest   // places to look that aren't to be tried again until then
	looks    map[string]Look   // how it went, the last time
	inside   map[string]string // what was wrong with SearXNG's own, the last time
	kept     map[string]kept
	Opened   int
}

// New has folder to keep cookies in. program finds the browser, and somewhere that it can keep things.
func New(folder string, settings func() Settings, program func() (string, string), extra []string, ports func() []int) (*Server, error) {
	return newServer(folder, settings, ports, most, func(f *Fence) browser { return &Chromium{Program: program, Extra: extra, fence: f, folder: folder} })
}

// browser is where pages come from.
type browser interface {
	page(id string) surface // one for a Psion, which isn't opened yet
	forget(id string)       // its cookies
	Stop()                  // for when there's no one to open pages for
}

func newServer(folder string, settings func() Settings, ports func() []int, most int, find func(*Fence) browser) (*Server, error) {
	f := &Fence{Ports: ports}
	if err := f.start(); err != nil {
		return nil, err
	}
	s := &Server{Settings: settings, folder: folder, fence: f, browser: find(f), most: most, tabs: map[string]*Tab{}, rests: map[string]rest{}, looks: map[string]Look{}, inside: map[string]string{}, kept: map[string]kept{}}
	go func() {
		for range time.Tick(30 * time.Second) {
			s.mu.Lock()
			for id, t := range s.tabs {
				if t.mu.TryLock() {
					if time.Since(t.used) > quiet {
						delete(s.tabs, id)
						t.close()
					}
					t.mu.Unlock()
				}
			}
			none := len(s.tabs) == 0
			s.mu.Unlock()
			if none {
				s.browser.Stop() // it needn't sit there
			}
		}
	}()
	return s, nil
}

func (s *Server) tab(id string) (*Tab, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if t := s.tabs[id]; t != nil {
		return t, nil
	}
	if len(s.tabs) >= s.most { // whoever's been quiet for longest makes way
		old := ""
		for k, t := range s.tabs {
			if t.mu.TryLock() {
				if old == "" || t.used.Before(s.tabs[old].used) {
					old = k
				}
				t.mu.Unlock()
			}
		}
		if old == "" {
			return nil, Trouble("The computer has its hands full. Try again in a minute")
		}
		t := s.tabs[old]
		delete(s.tabs, old)
		t.mu.Lock()
		t.close()
		t.mu.Unlock()
	}
	t := &Tab{surface: s.browser.page(id), fence: s.fence, home: func() bool { return s.Settings().Home }, seen: map[uint32]visit{}, used: time.Now()}
	s.tabs[id] = t
	return t, nil
}

// Forget is for a Psion that's been removed: everything of its goes.
func (s *Server) Forget(id string) {
	s.mu.Lock()
	t := s.tabs[id]
	delete(s.tabs, id)
	s.mu.Unlock()
	if t != nil {
		t.mu.Lock()
		t.close()
		t.mu.Unlock()
	}
	s.browser.forget(id)
}

// Close keeps everyone's cookies.
func (s *Server) Close() {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, t := range s.tabs {
		if t.mu.TryLock() {
			t.close()
			t.mu.Unlock()
		}
	}
	s.tabs = map[string]*Tab{}
	s.browser.Stop()
}

var (
	start   = regexp.MustCompile(`^(https?://)?(www\.)?`)
	scheme  = regexp.MustCompile(`(?i)^[a-z][a-z0-9+.-]*:($|\D)`)
	http_   = regexp.MustCompile(`(?i)^https?://`)
	website = regexp.MustCompile(`^(([^\s.]+\.)+[^\s.:]{2,}(:\d+)?|\d+\.\d+\.\d+\.\d+(:\d+)?)$`)
	athome  = regexp.MustCompile(`^(10|192\.168|172\.(1[6-9]|2\d|3[01]))\.`)
	google  = regexp.MustCompile(`(^|\.)google\.[a-z.]+$`)
	duck    = regexp.MustCompile(`(^|\.)duckduckgo\.com$`)
	bots    = regexp.MustCompile(`(?i)bots use DuckDuckGo`)
	aFile   = regexp.MustCompile(`^O pocketfile:(\d+)/(\w+)$`)
)

func (s Settings) sites() map[string]string {
	sites := map[string]string{}
	lists := s.Blocked
	if s.Heavy {
		lists = heavyList + "\n" + lists
	}
	for _, l := range strings.Split(lists, "\n") {
		l, _, _ = strings.Cut(l, "#")
		site, what, _ := strings.Cut(strings.TrimSpace(strings.ReplaceAll(l, "\t", " ")), " ")
		site = strings.TrimRight(start.ReplaceAllString(strings.ToLower(site), ""), "/")
		if strings.HasPrefix(site, "-") {
			delete(sites, site[1:])
		} else if site != "" {
			if what = strings.TrimSpace(what); what == "" {
				what = "That"
			}
			sites[site] = what
		}
	}
	return sites
}

// wish is the page that says no.
func wish(to, what, why string) *Got {
	to, _, _ = strings.Cut(to, "#")
	return &Got{Title: "LOL, you wish", URL: to, Links: []string{to + "#pocketanyway"},
		Body: "\x011LOL, you wish!\n\x01p" + what + "? On a Psion? " + why + "\n\x01pIt does run on two AA batteries, though.\n\x01p\x02000Try it anyway\x03"}
}

func hopeless(to string, s Settings) *Got {
	u, err := url.Parse(to)
	if err != nil || u.Fragment == "pocketanyway" {
		return nil
	}
	host, path := strings.ToLower(u.Hostname()), strings.ToLower(u.Path)+"/"
	for site, what := range s.sites() {
		h, p, _ := strings.Cut(site, "/")
		if (host == h || strings.HasSuffix(host, "."+h)) && (p == "" || strings.HasPrefix(path, "/"+p+"/")) {
			return wish(to, what, "It has four greys, a speaker that beeps, and a line that carries 11 KB a second. That\u2019s about one second of YouTube every minute.")
		}
	}
	return nil
}

// robots: the page that a search site has for what it takes for robots becomes a way to look for the same words elsewhere.
func robots(g *Got) *Got {
	u, err := url.Parse(g.URL)
	if err != nil {
		return nil
	}
	host, asked, who := u.Hostname(), u.Query(), ""
	if google.MatchString(host) && strings.HasPrefix(u.Path, "/sorry") {
		who = "Google"
		if c, err := url.Parse(asked.Get("continue")); err == nil {
			asked = c.Query()
		}
	} else if duck.MatchString(host) && bots.MatchString(g.Body) {
		who = "DuckDuckGo"
	} else {
		return nil
	}
	words, to, say := asked.Get("q"), "", ""
	if words != "" {
		to = forWords("", words)
		w := []rune(control.ReplaceAllString(words, " "))
		say = "Look for \u201c" + string(w[:min(80, len(w))]) + "\u201d with something friendlier"
	}
	if to == "" {
		to, say = "https://en.wikipedia.org/", "Try Wikipedia"
	}
	return &Got{Title: who + " said no", URL: g.URL, Links: []string{to},
		Body: "\x011" + who + " said no\n\x01pIt has noticed that a program is opening its pages for you, and wants proof that you\u2019re a person. That can\u2019t be done from here.\n\x01p\x02000" + say + "\x03"}
}

// address is a page's address, or a search if it isn't one; and which part of it, or 0 for one that's to be opened afresh.
func (s Settings) address(a string) (string, int, error) {
	a, p, _ := strings.Cut(strings.TrimSpace(a), "#pocketpart=")
	n, _ := strconv.Atoi(p)
	if a == "" {
		return "", 0, Trouble("There's nothing to open")
	}
	if strings.HasPrefix(a, finding) {
		return a, n, nil
	}
	if !http_.MatchString(a) {
		if scheme.MatchString(a) {
			return "", 0, Trouble("Only web pages can be opened")
		}
		host := a
		if i := strings.IndexAny(a, "/?#"); i >= 0 {
			host = a[:i]
		}
		if strings.Contains(a, " ") || !website.MatchString(host) {
			return forWords("", a), n, nil
		}
		// Things at home seldom have the secure kind.
		name, _, _ := strings.Cut(host, ":")
		if athome.MatchString(host) || strings.HasSuffix(name, ".local") || strings.HasSuffix(name, ".lan") || strings.HasSuffix(name, ".home.arpa") {
			a = "http://" + a
		} else {
			a = "https://" + a
		}
	}
	// What FrogFind has found, itself: we can show more of it than FrogFind's own version would.
	if u, err := url.Parse(a); err == nil && oldOnly(u.Hostname()) && u.Path == "/read.php" {
		if f := u.Query().Get("a"); http_.MatchString(f) {
			a = f
		}
	}
	return a, n, nil
}

// Answer does what a Psion has asked for. wants has p for pictures, w for whole pages, and d if it can save files. more is what
// came after the first line, for a page's boxes.
func (s *Server) Answer(ctx context.Context, id, wants, what string, more []string, add func(kind byte, b []byte)) error {
	set := s.Settings()
	say := func(t string) { add('S', []byte(Short(Letters(t), 200))) }
	t, err := s.tab(id)
	if err != nil {
		return err
	}
	t.mu.Lock()
	defer t.mu.Unlock()
	if ctx.Err() != nil {
		return nil
	}
	t.used = time.Now()
	defer func() { t.used = time.Now() }()
	n := 1
	whole := strings.Contains(wants, "w")
	if m := aFile.FindStringSubmatch(what); m != nil {
		switch {
		case t.file == nil || strconv.FormatUint(uint64(t.file.number), 10) != m[1]:
			return gone
		case !set.Files:
			return Trouble("Kilobyte Pocket Link isn't set to send files")
		case !strings.Contains(wants, "d"):
			return Trouble("This version of Pocket can't save files: there's a newer one")
		}
		if err := t.file.send(m[2], add); err != nil {
			return err
		}
		add('D', nil)
		return nil
	}
	var ours *Got // what was found, if that's what it was
	switch {
	case strings.HasPrefix(what, "O "):
		to, p, err := set.address(what[2:])
		if err != nil {
			return err
		}
		n = p
		if with, words, ok := wordsIn(to); ok {
			if ours = t.found; p == 0 || ours == nil || ours.URL != to {
				if ours, err = s.find(ctx, t, with, words, whole, say); err != nil {
					return err
				}
			}
			if t.found = ours; !strings.HasPrefix(ours.URL, finding) {
				t.found = nil
			}
			break
		}
		if joke := hopeless(to, set); joke != nil {
			b, _ := Pack(joke, 0, 1)
			add('P', Deflate(b))
			add('D', nil)
			return nil
		}
		if err := t.open(); err != nil {
			return err
		}
		plain := func(u string) string { u, _, _ = strings.Cut(u, "#"); return u }
		if p == 0 || t.got == nil || plain(t.got.URL) != plain(to) {
			say("Opening " + hostOf(to))
			typed := strings.ToLower(strings.TrimSpace(what[2:]))
			if err := t.visit(to, !strings.HasPrefix(typed, "http") || oldOnly(hostOf(to))); err != nil {
				return err
			}
			if ctx.Err() != nil {
				return nil
			}
			say("Reading it")
			if err := t.read(whole); err != nil {
				return err
			}
		}
	case strings.HasPrefix(what, "F "):
		var page uint32
		var press int
		if k, _ := fmt.Sscanf(what, "F %d %d", &page, &press); k != 2 {
			return Trouble("The computer doesn't understand that")
		}
		if err := t.open(); err != nil {
			return err
		}
		if page != t.page {
			v, ok := t.seen[page]
			if !ok {
				return Trouble("That page has gone. Open it again")
			}
			say("Opening it again")
			if err := t.visit(v.url, false); err != nil {
				return err
			}
			if err := t.read(v.whole); err != nil {
				return err
			}
			if t.seen[t.page].boxes != v.boxes {
				return Trouble("That page has changed. Open it again")
			}
		}
		say("Sending it")
		values := [][2]any{}
		for _, l := range more {
			k, v, _ := strings.Cut(l, "=")
			if i, err := strconv.Atoi(k); err == nil {
				values = append(values, [2]any{i, v})
			}
		}
		if err := t.fill(values, press); err != nil {
			return err
		}
		say("Reading it")
		if err := t.read(whole); err != nil {
			return err
		}
	default:
		return Trouble("The computer doesn't understand that")
	}
	// Nothing but a program that draws for itself, with not a word to send.
	g := t.got
	if ours != nil {
		g = ours
	} else if r := robots(g); r != nil {
		g = r
	} else if thin(g) && !strings.HasSuffix(g.URL, "#pocketanyway") {
		title := g.Title
		if title == "" {
			title = "That"
		}
		g = wish(g.URL, title, "There\u2019s nothing on that page but moving parts: no words that I could find to send you.")
	}
	b, pics := Pack(g, t.page, max(n, 1))
	add('P', Deflate(b))
	s.mu.Lock()
	s.Opened++
	s.mu.Unlock()
	total := 0
	if strings.Contains(wants, "p") && set.Pictures {
		for i, n := range pics[:min(len(pics), picMost)] {
			if ctx.Err() != nil {
				return nil
			}
			if p := t.picture(n); p != nil {
				m := p.Message(i)
				if total += len(m); total > picBytes {
					break
				}
				add('I', m)
			}
		}
	}
	add('D', nil)
	return nil
}
