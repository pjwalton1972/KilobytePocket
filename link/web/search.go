// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"context"
	"encoding/json"
	"errors"
	"html"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"sync"
	"time"
)

// Looking for words. There are several places to look, tried one after another until one of them answers. Some are asked in
// the way that's meant for programs, which is quicker than opening a page; server/search.py does the same.

const (
	finding = "pocketfind:" // an address of ours: pocketfind:WITH:WORDS, and WITH is empty for whichever answers
	rests   = 10 * time.Minute
	asker   = "KilobytePocketLink/1.0 (https://github.com/pjwalton1972/KilobytePocket)"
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

// order is where to look, with the person's own choice first.
func (s Settings) order() (l []string) {
	if strings.Contains(s.Search, "%s") && s.Search != Frog {
		l = append(l, "own")
	} else if engines[s.Search] != "" && s.can(s.Search) {
		l = append(l, s.Search)
	}
	for _, e := range inOrder {
		if s.can(e) && (len(l) == 0 || l[0] != e) {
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
func (s Settings) ask(ctx context.Context, with, words string) ([]result, error) {
	at := asksAt[with]
	if with == "searxng" {
		at = s.Searxng + "/search?format=json&q="
	}
	r, err := http.NewRequestWithContext(ctx, "GET", at+url.QueryEscape(words), nil)
	if err != nil {
		return nil, err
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
		return nil, errors.New("isn't answering")
	}
	defer a.Body.Close()
	b, err := io.ReadAll(io.LimitReader(a.Body, 2<<20))
	switch {
	case with == "searxng" && a.StatusCode == 403:
		return nil, errJSON
	case a.StatusCode == 401 || a.StatusCode == 403 || a.StatusCode == 422 && with == "brave":
		return nil, errKey
	case a.StatusCode == 402 || a.StatusCode == 429:
		return nil, errors.New("has had enough searches for now")
	case err != nil || a.StatusCode != 200:
		return nil, errors.New("isn't answering")
	}
	return understood(with, b)
}

var errJSON = errors.New("isn't set to answer programs: json has to be among the formats in its settings.yml")
var errKey = errors.New("won't have the key that it's been given")

func understood(with string, b []byte) (l []result, err error) {
	add := func(title, to, about string) {
		if title = tidy(title, 120); title != "" && http_.MatchString(to) {
			l = append(l, result{title, to, tidy(about, 200)})
		}
	}
	type one struct{ Title, URL, Description, Snippet, Excerpt, Key, Content string }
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
		for _, r := range a.Results[:min(20, len(a.Results))] {
			add(r.Title, r.URL, r.Content)
		}
		if err == nil && len(l) == 0 && len(a.Unresponsive) > 0 {
			return nil, errors.New("can't get an answer out of any search engine just now")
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
		return nil, errors.New("said something strange")
	}
	return l, nil
}

// TryBrave says what's wrong with a key, if Brave won't have it. If Brave can't be reached, there's no telling.
func TryBrave(key string) error {
	if _, err := (Settings{Brave: key}).ask(context.Background(), "brave", "psion"); errors.Is(err, errKey) {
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
	_, err := (Settings{Searxng: at}).ask(context.Background(), "searxng", "psion")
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
	l, only := set.order(), with != ""
	if only {
		if set.called(with) == "" || !set.can(with) {
			return nil, Trouble("There's no such place to look")
		}
		l = []string{with}
	}
	var why []string
	failed := func(e, w string) {
		why = append(why, set.called(e)+" "+w)
		s.mu.Lock()
		s.rests[e] = rest{time.Now().Add(rests), w}
		s.mu.Unlock()
	}
	var tired map[string]string
	if !only {
		tired = s.resting(l)
	}
	for i, e := range l {
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		if w, ok := tired[e]; ok {
			why = append(why, set.called(e)+" "+w)
			continue
		}
		if e == "frog" || e == "own" {
			at := frogAt
			if e == "own" {
				at = set.Search
			}
			say("Looking with " + set.called(e))
			g, w, err := t.lookAt(strings.ReplaceAll(at, "%s", url.QueryEscape(words)), e == "frog", whole)
			if err != nil { // it's us that something's wrong with
				if len(l) == 1 {
					return nil, err
				}
				why = append(why, "Pages can't be opened here")
				continue
			}
			if w == "" {
				return set.elsewhere(g, words, e), nil
			}
			failed(e, w)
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
				all[k].l, wrong[k] = set.ask(ctx, x, words)
			}()
		}
		w.Wait()
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		n, answered := 0, false
		for k, x := range at {
			if n += len(all[k].l); wrong[k] != nil {
				failed(x, wrong[k].Error())
			} else {
				answered = true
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
		return set.elsewhere(set.results(with, words, all, why), words, at...), nil
	}
	return set.elsewhere(set.results(with, words, nil, why), words, l...), nil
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
