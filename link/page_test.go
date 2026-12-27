// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package main

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"kilobyte.uk/pocketlink/psion"
)

func TestPageNeedsItsKey(t *testing.T) {
	h := newHub(t.TempDir(), 0)
	p := &Page{Hub: h, key: "right", host: "127.0.0.1:1", saves: t.TempDir()}
	try := func(host, path, key string) int {
		r := httptest.NewRequest("GET", "http://"+host+path, nil)
		if key != "" {
			r.AddCookie(&http.Cookie{Name: "key", Value: key})
		}
		w := httptest.NewRecorder()
		p.handler().ServeHTTP(w, r)
		return w.Code
	}
	for _, c := range []struct {
		host, path, key string
		want            int
	}{
		{p.host, "/?key=right", "", 200}, {p.host, "/", "right", 403}, {p.host, "/?key=wrong", "", 403}, {p.host, "/api/state?seen=-1", "", 403},
		{p.host, "/api/state?seen=-1", "right", 200}, {"elsewhere.example", "/api/state?seen=-1", "right", 403}, {p.host, "/licences.txt", "right", 200},
	} {
		if got := try(c.host, c.path, c.key); got != c.want {
			t.Errorf("%s%s with %q is %d, not %d", c.host, c.path, c.key, got, c.want)
		}
	}
}

func TestNames(t *testing.T) {
	for in, want := range map[string]string{"What? (1).txt": "What_ (1).txt", " x. ": "x", "..": "File", "a/b": "a_b", "Zoë 😀.odt": "Zoë 😀.odt"} {
		if got := psion.Name(in); got != want {
			t.Errorf("%q is %q, not %q", in, got, want)
		}
	}
	if n := psion.Name(strings.Repeat("long", 60) + ".docx"); len(n) > 110 || !strings.HasSuffix(n, ".docx") {
		t.Error(n)
	}
}

func TestListens(t *testing.T) {
	h := newHub(t.TempDir(), 0)
	h.listen()
	if h.net == nil {
		t.Fatal(h.air)
	}
	h.useWiFi(false)
	if h.net != nil {
		t.Error("it's still listening")
	}
	time.Sleep(10 * time.Millisecond)
	h.ports()
}

func TestAtHome(t *testing.T) {
	for a, want := range map[string]bool{"192.168.1.9": true, "::ffff:10.0.0.4": true, "127.0.0.1": true, "fe80::1%eth0": true, "100.70.1.1": true, "8.8.8.8": false, "2001:4860:4860::8888": false, "": false} {
		if atHome(a) != want {
			t.Errorf("%q at home isn't %v", a, want)
		}
	}
}
