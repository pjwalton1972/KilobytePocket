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
	"time"
)

// noBrowser is for when there isn't one, or a page that's always the same.
type noBrowser struct{ surface }

func (noBrowser) open() error { return Trouble("there's no browser") }

func TestNonsense(t *testing.T) {
	l := []from{{[]string{"ddg"}, "Psion 5mx models"}, {[]string{"bing"}, "Cheap Flights to Islamabad"}, {[]string{"ddg", "bing"}, "Psion Series 5"}, {[]string{"bing"}, "Flights from Liverpool"}, {[]string{"bing"}, "Last-minute flights"},
		{[]string{"ddg"}, "A British palmtop"}, {[]string{"bing"}, "series5mx.example"}}
	beside, bad := nonsense("the Psion 5mx", l)
	if len(bad) != 2 || bad["bing"] != 3 || bad["ddg"] != 1 || !beside[1] || !beside[3] || !beside[4] || beside[0] || beside[2] || !beside[5] || beside[6] {
		t.Error(beside, bad)
	}
	if beside, _ = nonsense("psion", l[:3]); beside[1] {
		t.Error("there were too few to tell")
	}
	if beside, bad = nonsense("psoin", l); bad != nil || beside[1] {
		t.Error("it was only spelt wrong")
	}
	if _, bad = nonsense("how to", l); bad != nil {
		t.Error("there was nothing to go by")
	}
}

func TestFinding(t *testing.T) {
	wrong, asked := map[string]int{}, ""
	h := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		with := strings.Trim(r.URL.Path, "/")
		if with == "config" {
			io.WriteString(w, `{"engines":[{"name":"bing","enabled":true},{"name":"piratebay","enabled":true},{"name":"yep","enabled":false}]}`)
			return
		}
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
	set.Afresh = true
	s := &Server{Settings: func() Settings { return set }, rests: map[string]rest{}, looks: map[string]Look{}, inside: map[string]string{}, kept: map[string]kept{}}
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
	s.Changed()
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
	places, inside := s.Looks(context.Background(), true)
	if len(places) != 6 || len(inside) != 2 || !inside[0].On || inside[1].On || places[0].Name != "SearXNG" || places[0].N != 1 || places[1].Wrong != "" {
		t.Errorf("%+v", places)
	}
	// What's been found is kept, and what's been turned off isn't asked.
	set.Afresh, set.Off = false, []string{"searxng"}
	s.rests = map[string]rest{}
	has(look(""), "From Brave")
	if has(look(""), "From Brave", "Found at ", "pocketfind:!:"); asked != "" {
		t.Error("it asked again: ", asked)
	}
	if look("!"); asked != "brave " {
		t.Error("it didn't ask again: ", asked)
	}
	k := s.kept["\ncaf\u00e9 & tea"]
	k.when = time.Now().Add(-48 * time.Hour)
	s.kept["\ncaf\u00e9 & tea"] = k
	for _, e := range inOrder {
		wrong[e] = 500
	}
	has(look(""), "Nothing's answering, so this was found on ", "From Brave")
	set.Off = inOrder
	if _, err := s.find(context.Background(), nil, "", "x", false, nil); err == nil {
		t.Error("they were all off")
	}
	wrong["brave"] = 401
	if _, _, err := set.ask(context.Background(), "brave", "caf\u00e9 & tea"); !errors.Is(err, errKey) {
		t.Error(err)
	}
	if _, err := s.find(context.Background(), nil, "nothing", "x", false, nil); err == nil {
		t.Error("a place that there isn't")
	}
}
