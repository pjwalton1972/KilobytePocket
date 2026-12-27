// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"html"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"slices"
	"sort"
	"strings"
	"sync"
	"time"
)

// Looking for words. There are several places to look, tried one after another until one of them answers. Some are asked in
// the way that's meant for programs, which is quicker than opening a page; server/search.py does the same.

const (
	finding  = "pocketfind:" // an address of ours: pocketfind:WITH:WORDS, and WITH is empty for whichever answers
	rests    = 10 * time.Minute
	keeps    = 24 * time.Hour     // what's been found is given again for this long
	atAPush  = 7 * 24 * time.Hour // and this long if nothing's answering
	mostKept = 300
	asker    = "KilobytePocketLink/1.0 (https://github.com/pjwalton1972/KilobytePocket)"
)

var (
	engines  = map[string]string{"searxng": "SearXNG", "brave": "Brave Search", "frog": "FrogFind", "marginalia": "Marginalia", "wikipedia": "Wikipedia", "wiby": "Wiby"}
	inOrder  = []string{"searxng", "brave", "frog", "marginalia", "wikipedia", "wiby"}
	asksAt   = map[string]string{"brave": "https://api.search.brave.com/res/v1/web/search?count=15&q=", "marginalia": "https://api2.marginalia-search.com/search?count=15&query=", "wikipedia": "https://en.wikipedia.org/w/rest.php/v1/search/page?limit=10&q=", "wiby": "https://wiby.me/json/?q="}
	frogAt   = Frog
	tags     = regexp.MustCompile(`<[^>]*>`)
	spaces   = regexp.MustCompile(`[\s\x00-\x1f]+`)
	fetching = &http.Client{Timeout: 10 * time.Second}
)

type result struct{ title, to, about string }

// Known is whether that's one of the places to look.
func Known(with string) bool { return engines[with] != "" }

func forWords(with, words string) string { return finding + with + ":" + url.QueryEscape(words) }

// wordsIn is what one of those addresses is for.
func wordsIn(to string) (with, words string, ok bool) {
	rest, ok := strings.CutPrefix(to, finding)
	if !ok {
		return "", "", false
	}
	with, words, _ = strings.Cut(rest, ":")
	if w, err := url.QueryUnescape(words); err == nil {
		words = w
	}
	return with, words, true
}

func (s Settings) can(with string) bool {
	return !(with == "searxng" && s.Searxng == "") && !(with == "brave" && s.Brave == "") && !(with == "marginalia" && s.Marginalia == "")
}

func (s Settings) off(with string) bool { return slices.Contains(s.Off, with) }

// order is where to look, with the person's own choice first.
func (s Settings) order() (l []string) {
	if strings.Contains(s.Search, "%s") && s.Search != Frog {
		l = append(l, "own")
	} else if engines[s.Search] != "" && s.can(s.Search) {
		l = append(l, s.Search)
	}
	if len(l) == 1 && s.off(l[0]) {
		l = nil
	}
	for _, e := range inOrder {
		if s.can(e) && !s.off(e) && (len(l) == 0 || l[0] != e) {
			l = append(l, e)
		}
	}
	return l
}
func (s Settings) called(with string) string {
	if with == "own" {
		return hostOf(s.Search)
	}
	return engines[with]
}

func tidy(s string, most int) string {
	s = strings.TrimSpace(spaces.ReplaceAllString(html.UnescapeString(tags.ReplaceAllString(s, "")), " "))
	if r := []rune(s); len(r) > most {
		s = strings.TrimRight(string(r[:most]), " ,.") + "\u2026"
	}
	return s
}

// ask is for the ones with a way in for programs. What's wrong is said so that it goes after their name.
func (s Settings) ask(ctx context.Context, with, words string) (l []result, inside map[string]string, err error) {
	at := asksAt[with]
	if with == "searxng" {
		at = s.Searxng + "/search?format=json&safesearch=2&q="
		if len(s.Engines) > 0 {
			at = s.Searxng + "/search?format=json&safesearch=2&engines=" + url.QueryEscape(strings.Join(s.Engines, ",")) + "&q="
		}
	}
	r, err := http.NewRequestWithContext(ctx, "GET", at+url.QueryEscape(words), nil)
	if err != nil {
		return nil, nil, err
	}
	r.Header.Set("User-Agent", asker)
	r.Header.Set("Accept", "application/json")
	switch with {
	case "brave":
		r.Header.Set("X-Subscription-Token", s.Brave)
	case "marginalia":
		r.Header.Set("API-Key", s.Marginalia)
	}
	a, err := fetching.Do(r)
	if err != nil {
		return nil, nil, errors.New("isn't answering")
	}
	defer a.Body.Close()
	b, err := io.ReadAll(io.LimitReader(a.Body, 2<<20))
	switch {
	case with == "searxng" && a.StatusCode == 403:
		return nil, nil, errJSON
	case a.StatusCode == 401 || a.StatusCode == 403 || a.StatusCode == 422 && with == "brave":
		return nil, nil, errKey
	case a.StatusCode == 402 || a.StatusCode == 429:
		return nil, nil, errors.New("has had enough searches for now")
	case err != nil || a.StatusCode != 200:
		return nil, nil, errors.New("isn't answering")
	}
	l, inside, err = understood(with, words, b)
	return l, inside, err
}

var errJSON = errors.New("isn't set to answer programs: json has to be among the formats in its settings.yml")
var errKey = errors.New("won't have the key that it's been given")

func understood(with, words string, b []byte) (l []result, inside map[string]string, err error) {
	add := func(title, to, about string) {
		if title = tidy(title, 120); title != "" && http_.MatchString(to) {
			l = append(l, result{title, to, tidy(about, 200)})
		}
	}
	type one struct {
		Title, URL, Description, Snippet, Excerpt, Key, Content, Engine string
		Engines                                                         []string
	}
	switch with {
	case "brave":
		var a struct{ Web struct{ Results []one } }
		err = json.Unmarshal(b, &a)
		for _, r := range a.Web.Results {
			add(r.Title, r.URL, r.Description)
		}
	case "marginalia":
		var a struct{ Results []one }
		err = json.Unmarshal(b, &a)
		for _, r := range a.Results {
			add(r.Title, r.URL, r.Description)
		}
	case "searxng":
		var a struct {
			Results      []one
			Unresponsive [][]any `json:"unresponsive_engines"`
		}
		err = json.Unmarshal(b, &a)
		inside = map[string]string{}
		for _, u := range a.Unresponsive {
			if len(u) > 1 {
				inside[fmt.Sprint(u[0])] = tidy(fmt.Sprint(u[1]), 80)
			}
		}
		all := make([]from, len(a.Results))
		for i, r := range a.Results {
			if all[i] = (from{r.Engines, r.Title + " " + r.URL + " " + r.Content}); len(r.Engines) == 0 {
				all[i].engines = []string{r.Engine}
			}
		}
		beside, bad := nonsense(words, all)
		for e, n := range bad {
			if inside[e] = "sent something that had nothing to do with what was asked, and it was left out"; n > 1 {
				inside[e] = fmt.Sprintf("sent %d things that had nothing to do with what was asked, and they were left out", n)
			}
		}
		for i, r := range a.Results {
			if !beside[i] && len(l) < 20 {
				add(r.Title, r.URL, r.Content)
			}
		}
		if err == nil && len(l) == 0 && len(a.Unresponsive) > 0 {
			return nil, inside, errors.New("can't get an answer out of any search engine just now")
		}
	case "wikipedia":
		var a struct{ Pages []one }
		err = json.Unmarshal(b, &a)
		for _, r := range a.Pages {
			if r.Description != "" {
				r.Excerpt = r.Description + ". " + r.Excerpt
			}
			add(r.Title, "https://en.wikipedia.org/wiki/"+url.PathEscape(r.Key), r.Excerpt)
		}
	case "wiby":
		var a []one
		err = json.Unmarshal(b, &a)
		for _, r := range a {
			if r.Description == "" {
				r.Description = r.Snippet
			}
			add(r.Title, r.URL, r.Description)
		}
	}
	if err != nil {
		return nil, nil, errors.New("said something strange")
	}
	return l, inside, nil
}

type from struct {
	engines []string
	text    string
}

var (
	aWord  = regexp.MustCompile(`[\p{L}\p{N}]+`)
	little = regexp.MustCompile(`^(an?|and|are|as|at|be|by|can|do|does|for|from|how|in|is|it|my|not|of|on|or|the|to|was|what|when|where|which|who|why|will|with|you|your|.)$`)
)

// about is whether any of the words that matter are there.
func about(words []string, text string) bool {
	text = strings.ToLower(text)
	for _, w := range words {
		if len(w) >= 4 || strings.ContainsAny(w, "0123456789") {
			if strings.Contains(text, w) {
				return true
			}
		} else if slices.Contains(aWord.FindAllString(text, -1), w) {
			return true
		}
	}
	return false
}

// nonsense finds what search engines send to whoever they take for a robot, as Bing does now and then, or slip in: only one of them
// has found it, and it doesn't have any of the words. beside is which results to leave out, and bad is how many of them each sent.
func nonsense(words string, all []from) (beside []bool, bad map[string]int) {
	beside = make([]bool, len(all))
	var matter []string
	for _, w := range aWord.FindAllString(strings.ToLower(words), -1) {
		if !little.MatchString(w) {
			if len(w) > 4 {
				w = strings.TrimSuffix(w, "s")
			}
			matter = append(matter, w)
		}
	}
	good, alone, off := 0, map[string]int{}, map[string]int{}
	for i, r := range all {
		if beside[i] = !about(matter, r.text); !beside[i] {
			good++
		}
		if len(r.engines) == 1 {
			if alone[r.engines[0]]++; beside[i] {
				off[r.engines[0]]++
			}
		}
	}
	sure := good >= 3
	for e, n := range off {
		sure = sure || n >= 3 && n*2 > alone[e]
	}
	if good == 0 || !sure { // it may be spelt wrong, and they've seen what was meant
		return make([]bool, len(all)), nil
	}
	for i, r := range all {
		beside[i] = beside[i] && len(r.engines) == 1
	}
	return beside, off
}

// TryBrave says what's wrong with a key, if Brave won't have it. If Brave can't be reached, there's no telling.
func TryBrave(key string) error {
	if _, _, err := (Settings{Brave: key}).ask(context.Background(), "brave", "psion"); errors.Is(err, errKey) {
		return errors.New("Brave Search won't have that key")
	}
	return nil
}

// TrySearxng tidies up where one is, and says what's wrong with it.
func TrySearxng(at string) (string, error) {
	at = strings.TrimRight(strings.TrimSpace(at), "/")
	if !http_.MatchString(at) {
		at = "http://" + at
	}
	if u, err := url.Parse(at); err != nil || u.Host == "" || u.RawQuery != "" || strings.ContainsAny(at, " <>\"") {
		return "", errors.New("That isn't an address for SearXNG")
	}
	at = strings.TrimSuffix(at, "/search")
	_, _, err := (Settings{Searxng: at}).ask(context.Background(), "searxng", "psion")
	if err != nil && strings.HasPrefix(err.Error(), "can't get") { // it's there, at least
		err = nil
	}
	if err != nil {
		return "", errors.New("SearXNG " + err.Error())
	}
	return at, nil
}

type found struct {
	with string
	l    []result
}

// results is a page of ours with what's been found.
func (s Settings) results(with, words string, all []found, why []string) *Got {
	g := &Got{Title: words, URL: forWords(with, words)}
	b := "\x011" + tidy(words, 100)
	if len(why) > 0 {
		b += "\n\x01p" + strings.Join(why, ". ") + "."
	}
	n := 0
	for _, f := range all {
		if len(f.l) == 0 {
			continue
		}
		n += len(f.l)
		b += "\n\x013From " + engines[f.with]
		for _, r := range f.l {
			b += "\n\x01p\x02" + Mark(len(g.Links)) + r.title + "\x03"
			g.Links = append(g.Links, r.to)
			if r.about != "" {
				b += " \u2013 " + r.about
			}
		}
	}
	if n == 0 {
		b += "\n\x01pNothing was found."
	}
	g.Body = b
	return g
}

// elsewhere puts the other places to look at the end.
func (s Settings) elsewhere(g *Got, words string, not ...string) *Got {
	o := *g
	o.Links = append([]string{}, g.Links...)
	say := ""
next:
	for _, e := range s.order() {
		for _, x := range not {
			if x == e {
				continue next
			}
		}
		if say != "" {
			say += ", "
		}
		say += "\x02" + Mark(len(o.Links)) + s.called(e) + "\x03"
		o.Links = append(o.Links, forWords(e, words))
	}
	if say != "" {
		o.Body += "\n\x01pLook with " + say
	}
	return &o
}

// rest is for somewhere that didn't answer, so that it isn't waited for every time.
type rest struct {
	till time.Time
	why  string
}

func (s *Server) resting(l []string) map[string]string {
	s.mu.Lock()
	defer s.mu.Unlock()
	m := map[string]string{}
	for _, e := range l {
		if r := s.rests[e]; time.Now().Before(r.till) {
			m[e] = r.why
		}
	}
	if len(m) == len(l) { // all of them, so they're tried again after all
		return nil
	}
	return m
}

// find looks for words, in one place or in whichever answers.
func (s *Server) find(ctx context.Context, t *Tab, with, words string, whole bool, say func(string)) (*Got, error) {
	set := s.Settings()
	with, again := strings.CutSuffix(with, "!") // to ask afresh
	key := with + "\n" + strings.ToLower(strings.Join(strings.Fields(words), " "))
	s.mu.Lock()
	k, had := s.kept[key]
	s.mu.Unlock()
	if had && !again && !set.Afresh && time.Since(k.when) < keeps {
		return k.page(with, words, "Found "+when(k.when)), nil
	}
	g, good, err := s.findNow(ctx, t, set, with, words, whole, say)
	switch {
	case err != nil:
		return nil, err
	case good && !set.Afresh:
		o := *g
		o.Body = boxesIn.ReplaceAllString(o.Body, "") // those only work while a page is open
		o.Fields, o.Pics, o.URL = nil, nil, forWords(with, words)
		s.mu.Lock()
		s.kept[key] = kept{&o, time.Now()}
		if len(s.kept) > mostKept {
			old := key
			for x, y := range s.kept {
				if y.when.Before(s.kept[old].when) {
					old = x
				}
			}
			delete(s.kept, old)
		}
		s.mu.Unlock()
	case !good && had && !set.Afresh && time.Since(k.when) < atAPush && !strings.Contains(g.Body, "\x013From "):
		return k.page(with, words, "Nothing's answering, so this was found "+when(k.when)), nil
	}
	return g, nil
}

// kept is a page of what was found, for the next time that it's looked for.
type kept struct {
	g    *Got
	when time.Time
}

var boxesIn = regexp.MustCompile(`[\x06\x07][\x30-\x6f]{3}`)

func (k kept) page(with, words, say string) *Got {
	o := *k.g
	o.Links = append(append([]string{}, k.g.Links...), forWords(with+"!", words))
	o.Body += "\n\x01p" + say + ". \x02" + Mark(len(o.Links)-1) + "Look again\x03"
	return &o
}

func when(t time.Time) string {
	n := time.Now()
	if t.YearDay() == n.YearDay() {
		return "at " + t.Format("15:04")
	}
	return "on " + t.Format("Monday") + " at " + t.Format("15:04")
}

// Look is how a place to look is doing.
type Look struct {
	ID, Name string
	Can, On  bool
	When     time.Time
	N        int    // how many it found
	Wrong    string // or what was wrong
	Took     int    // milliseconds
}

func (s *Server) went(e string, n int, wrong string, began time.Time) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.looks[e] = Look{When: time.Now(), N: n, Wrong: wrong, Took: int(time.Since(began) / time.Millisecond)}
	if wrong == "" {
		delete(s.rests, e)
	} else {
		s.rests[e] = rest{time.Now().Add(rests), wrong}
	}
}
func (s *Server) insides(m map[string]string) {
	if m != nil {
		s.mu.Lock()
		s.inside = m
		s.mu.Unlock()
	}
}

// Inside is one of SearXNG's search engines.
type Inside struct {
	Name  string
	On    bool
	Wrong string
}

// Those of SearXNG's that are for looking all over the web. It has many more, for other things.
var worth = []string{"bing", "brave", "crowdview", "duckduckgo", "google", "google cse", "marginalia", "mojeek", "mwmbl", "qwant", "searchmysite", "startpage", "wiby", "wikipedia", "yahoo", "yandex", "yep"}

func (s Settings) insides(ctx context.Context) (l []Inside) {
	if s.Searxng == "" {
		return nil
	}
	r, err := http.NewRequestWithContext(ctx, "GET", s.Searxng+"/config", nil)
	if err != nil {
		return nil
	}
	r.Header.Set("User-Agent", asker)
	a, err := fetching.Do(r)
	if err != nil {
		return nil
	}
	defer a.Body.Close()
	var c struct {
		Engines []struct {
			Name    string
			Enabled bool
		}
	}
	if json.NewDecoder(io.LimitReader(a.Body, 8<<20)).Decode(&c) != nil {
		return nil
	}
	for _, e := range c.Engines {
		if on := slices.Contains(s.Engines, e.Name); on || slices.Contains(worth, e.Name) {
			l = append(l, Inside{Name: e.Name, On: on || len(s.Engines) == 0 && e.Enabled})
		}
	}
	sort.Slice(l, func(i, j int) bool { return l[i].Name < l[j].Name })
	return l
}

// Looks is how they're all doing. try asks each of them something, to find out.
func (s *Server) Looks(ctx context.Context, try bool) (places []Look, inside []Inside) {
	set := s.Settings()
	l := append([]string{}, inOrder...)
	if strings.Contains(set.Search, "%s") && set.Search != Frog {
		l = append([]string{"own"}, l...)
	}
	if try {
		var w sync.WaitGroup
		for _, e := range l {
			if !set.can(e) || set.off(e) {
				continue
			}
			w.Add(1)
			go func() {
				defer w.Done()
				began, n, wrong := time.Now(), 0, ""
				if e == "frog" || e == "own" {
					at := frogAt
					if e == "own" {
						at = set.Search
					}
					t, err := s.tab("trying")
					if err != nil {
						return
					}
					defer s.Forget("trying")
					t.mu.Lock()
					g, why, err := t.lookAt(strings.ReplaceAll(at, "%s", "psion"), e == "frog", false)
					if t.mu.Unlock(); err != nil {
						why = "can't be opened: " + err.Error()
					} else if g != nil {
						n = len(g.Links)
					}
					wrong = why
				} else {
					r, in, err := set.ask(ctx, e, "psion")
					if s.insides(in); err != nil {
						wrong = err.Error()
					}
					n = len(r)
				}
				if ctx.Err() == nil {
					s.went(e, n, wrong, began)
				}
			}()
		}
		w.Wait()
	}
	inside = set.insides(ctx)
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, e := range l {
		x := s.looks[e]
		x.ID, x.Name, x.Can, x.On = e, set.called(e), set.can(e), !set.off(e)
		places = append(places, x)
	}
	for i := range inside {
		inside[i].Wrong = s.inside[inside[i].Name]
	}
	return places, inside
}

// Changed is for when the person has chosen something else: everything's asked afresh.
func (s *Server) Changed() {
	s.mu.Lock()
	defer s.mu.Unlock()
	clear(s.rests)
	clear(s.kept)
}

// findNow asks. good is whether the first choice was the one that answered, so that it's worth remembering.
func (s *Server) findNow(ctx context.Context, t *Tab, set Settings, with, words string, whole bool, say func(string)) (g *Got, good bool, err error) {
	l, only := set.order(), with != ""
	if only {
		if set.called(with) == "" || !set.can(with) {
			return nil, false, Trouble("There's no such place to look")
		}
		l = []string{with}
	}
	var why []string
	if len(l) == 0 {
		return nil, false, Trouble("Every place to look has been turned off, in the computer's settings")
	}
	failed := func(e, w string, began time.Time) {
		why = append(why, set.called(e)+" "+w)
		s.went(e, 0, w, began)
	}
	var tired map[string]string
	if !only {
		tired = s.resting(l)
	}
	for i, e := range l {
		if ctx.Err() != nil {
			return nil, false, ctx.Err()
		}
		if w, ok := tired[e]; ok {
			why = append(why, set.called(e)+" "+w)
			continue
		}
		began := time.Now()
		if e == "frog" || e == "own" {
			at := frogAt
			if e == "own" {
				at = set.Search
			}
			say("Looking with " + set.called(e))
			g, w, err := t.lookAt(strings.ReplaceAll(at, "%s", url.QueryEscape(words)), e == "frog", whole)
			if err != nil { // it's us that something's wrong with
				if len(l) == 1 {
					return nil, false, err
				}
				why = append(why, "Pages can't be opened here")
				continue
			}
			if w == "" {
				s.went(e, len(g.Links), "", began)
				return set.elsewhere(g, words, e), len(why) == 0, nil
			}
			failed(e, w, began)
			continue
		}
		// The last two know only a little each, so they're asked together.
		at := []string{e}
		if _, too := tired["wiby"]; !only && !too && e == "wikipedia" && i > 0 && i+1 < len(l) && l[i+1] == "wiby" {
			at = []string{"wikipedia", "wiby"}
			say("Looking with Wikipedia and Wiby")
		} else {
			say("Looking with " + set.called(e))
		}
		all, wrong := make([]found, len(at)), make([]error, len(at))
		var w sync.WaitGroup
		for k, x := range at {
			w.Add(1)
			go func() {
				defer w.Done()
				all[k].with = x
				var in map[string]string
				all[k].l, in, wrong[k] = set.ask(ctx, x, words)
				s.insides(in)
			}()
		}
		w.Wait()
		if ctx.Err() != nil {
			return nil, false, ctx.Err()
		}
		n, answered := 0, false
		for k, x := range at {
			if n += len(all[k].l); wrong[k] != nil {
				failed(x, wrong[k].Error(), began)
			} else {
				answered = true
				s.went(x, len(all[k].l), "", began)
			}
		}
		if n == 0 && !only && i+len(at) < len(l) || !answered {
			if answered {
				why = append(why, set.called(e)+" found nothing")
			}
			if len(at) == 2 {
				break
			}
			continue
		}
		return set.elsewhere(set.results(with, words, all, why), words, at...), n > 0 && len(why) == 0, nil
	}
	return set.elsewhere(set.results(with, words, nil, why), words, l...), false, nil
}

// lookAt opens a website's own page of what it's found. why is what's wrong with that, if something is.
func (t *Tab) lookAt(to string, frog, whole bool) (g *Got, why string, err error) {
	if err := t.open(); err != nil {
		return nil, "", err
	}
	if t.visit(to, false) != nil {
		return nil, "isn't answering", nil
	}
	if t.read(whole) != nil {
		return nil, "isn't answering", nil
	}
	if robots(t.got) != nil {
		return nil, "takes this for a robot", nil
	}
	n := 0
	for _, l := range t.got.Links {
		if u, err := url.Parse(l); err == nil && u.Host != "" && (frog && u.Path == "/read.php" || !frog && u.Host != hostOf(to)) {
			n++
		}
	}
	if frog && n == 0 {
		return nil, "can't find anything just now", nil
	} else if thin(t.got) {
		return nil, "has nothing to say", nil
	}
	return t.got, "", nil
}
