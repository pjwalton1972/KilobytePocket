// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"context"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

// noBrowser is for when there isn't one, or a page that's always the same.
type noBrowser struct{ surface }

func (noBrowser) open() error { return Trouble("there's no browser") }

func TestFinding(t *testing.T) {
	wrong, asked := map[string]int{}, ""
	h := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		with := strings.Trim(r.URL.Path, "/")
		asked += with + " "
		if q := r.URL.Query().Get("q"); q != "caf\u00e9 & tea" && q != "psion" || !strings.HasPrefix(r.UserAgent(), "KilobytePocketLink") {
			t.Error("it was asked ", r.URL, r.UserAgent())
		}
		if c := wrong[with]; c != 0 {
			w.WriteHeader(c)
			return
		}
		io.WriteString(w, map[string]string{
			"brave":      `{"web":{"results":[{"title":"One <strong>two</strong>","url":"https://one.example/","description":"Tom &amp; <b>Jerry</b>"},{"title":"bad","url":"javascript:1"}]}}`,
			"marginalia": `{"query":"x","results":[{"url":"https://m.example/","title":"M","description":"small"}]}`,
			"wikipedia":  `{"pages":[{"key":"Psion_Series_5","title":"Psion Series 5","excerpt":"the <span class=\"searchmatch\">Psion</span>","description":"A computer"}]}`,
			"search":     `{"results":[{"url":"https://s.example/","title":"S","content":"many"}],"unresponsive_engines":[["x","timeout"]]}`,
			"wiby":       `[{"URL":"http://w.example/","Title":"Techno&#39;s Page","Snippet":" old  words ","Description":""}]`,
		}[with])
	}))
	defer h.Close()
	was := asksAt
	defer func() { asksAt = was }()
	asksAt = map[string]string{}
	for e := range was {
		asksAt[e] = h.URL + "/" + e + "?q="
	}
	set := Usual()
	s := &Server{Settings: func() Settings { return set }, rests: map[string]rest{}}
	look := func(with string) string {
		asked = ""
		g, err := s.find(context.Background(), &Tab{surface: noBrowser{}}, with, "caf\u00e9 & tea", false, func(string) {})
		if err != nil {
			t.Fatal(err)
		}
		if b, _ := Pack(g, 0, 1); len(b) == 0 {
			t.Error("it won't pack")
		}
		return g.Body + "\n" + strings.Join(g.Links, "\n")
	}
	has := func(got string, l ...string) {
		t.Helper()
		for _, x := range l {
			if !strings.Contains(got, x) {
				t.Errorf("there's no %q in %q", x, got)
			}
		}
	}
	has(look(""), "From Wikipedia", "/wiki/Psion_Series_5", "A computer. the Psion", "From Wiby", "Techno's Page", "old words", "pocketfind:frog:caf%C3%A9+%26+tea")
	set.Brave, set.Marginalia = "k", "k"
	if has(look(""), "From Brave", "One two", "Tom & Jerry", "pocketfind:wiby:"); asked != "brave " {
		t.Error(asked)
	}
	wrong["brave"] = 429
	has(look(""), "Brave Search has had enough searches", "From Marginalia")
	if look(""); asked != "marginalia " { // Brave's left alone for a while
		t.Error(asked)
	}
	wrong["marginalia"], wrong["wiby"] = 500, 500
	has(look(""), "Marginalia isn't answering", "Wiby isn't answering", "From Wikipedia")
	wrong["wikipedia"] = 500
	has(look(""), "Wikipedia isn't answering", "Nothing was found")
	wrong = map[string]int{}
	s.rests = map[string]rest{"brave": s.rests["marginalia"], "frog": s.rests["marginalia"], "marginalia": s.rests["marginalia"], "wikipedia": s.rests["marginalia"], "wiby": s.rests["marginalia"]}
	has(look(""), "From Brave") // they were all resting, so they're tried again
	set.Search = "wiby"
	if look(""); asked != "wiby " {
		t.Error(asked)
	}
	has(look("wikipedia"), "From Wikipedia")
	set.Search, set.Searxng = "", h.URL
	s.rests = map[string]rest{}
	if has(look(""), "From SearXNG", "many", "pocketfind:brave:"); asked != "search " {
		t.Error(asked)
	}
	wrong["search"] = 403
	has(look(""), "json has to be", "From Brave")
	if at, err := TrySearxng(h.URL[7:] + "/"); err == nil {
		t.Error(at)
	}
	delete(wrong, "search")
	if at, err := TrySearxng(h.URL[7:] + "/search/"); at != h.URL || err != nil {
		t.Error(at, err)
	}
	wrong["brave"] = 401
	if _, err := set.ask(context.Background(), "brave", "caf\u00e9 & tea"); !errors.Is(err, errKey) {
		t.Error(err)
	}
	if _, err := s.find(context.Background(), nil, "nothing", "x", false, nil); err == nil {
		t.Error("a place that there isn't")
	}
}
