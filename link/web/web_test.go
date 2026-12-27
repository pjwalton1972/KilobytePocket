// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"archive/zip"
	"bytes"
	"net/netip"
	"strings"
	"testing"
)

func TestFence(t *testing.T) {
	for a, want := range map[string]string{"8.8.8.8": "web", "2606:4700::1": "web", "192.168.1.1": "home", "10.1.2.3": "home", "172.20.0.1": "home", "100.100.1.1": "home", "fd00::1": "home",
		"127.0.0.1": "no", "127.9.9.9": "no", "0.0.0.0": "no", "169.254.169.254": "no", "::1": "no", "::ffff:127.0.0.1": "no", "::ffff:192.168.1.1": "home", "fe80::1": "no",
		"64:ff9b::c0a8:101": "no", "2002:c0a8:101::1": "no", "224.0.0.1": "no", "255.255.255.255": "no"} {
		if got := kind(netip.MustParseAddr(a)); got != want {
			t.Errorf("%s is %s, not %s", a, got, want)
		}
	}
}

func TestAddresses(t *testing.T) {
	s := Usual()
	for in, want := range map[string]string{"example.com": "https://example.com", " HTTP://x.example/a ": "HTTP://x.example/a", "192.168.1.1": "http://192.168.1.1", "nas.local:80/x": "http://nas.local:80/x",
		"psion 5mx": "pocketfind::psion+5mx", "psion": "pocketfind::psion", "pocketfind:wiby:a+b": "pocketfind:wiby:a+b", "http://frogfind.com/read.php?a=https://a.example/b": "https://a.example/b", "x.example:8080": "https://x.example:8080"} {
		if got, _, err := s.address(in); got != want || err != nil {
			t.Errorf("%q is %q, not %q", in, got, want)
		}
	}
	for _, bad := range []string{"", "javascript:alert(1)", "file:///etc/passwd", "chrome://settings"} {
		if got, _, err := s.address(bad); err == nil {
			t.Errorf("%q was taken, as %q", bad, got)
		}
	}
	if _, n, _ := s.address("https://x.example/#pocketpart=3"); n != 3 {
		t.Error("a part")
	}
	s.Blocked = "mine.example A thing\n-vimeo.com"
	for u, want := range map[string]bool{"https://www.youtube.com/watch": true, "https://bbc.co.uk/iplayer/x": true, "https://bbc.co.uk/news": false, "https://vimeo.com/": false, "https://a.mine.example/": true,
		"https://notyoutube.com": false, "https://youtube.com/#pocketanyway": false} {
		if got := hopeless(u, s) != nil; got != want {
			t.Errorf("%s: %t", u, got)
		}
	}
}

func TestPack(t *testing.T) {
	if s := Letters("caf\u00e9 \u4f60 \u2192 \ufb01 \U0001f600"); s != "caf\u00e9 \u25a1 -> fi " {
		t.Errorf("%q", s)
	}
	g := &Got{Title: "T", URL: "https://x.example/", Body: strings.Repeat("\x01pSome words, and \x02001a link\x03.\n", 4000), Links: []string{"a", "b"}}
	b, _ := Pack(g, 7, 2)
	if !bytes.Contains(b, []byte("More of this page (2 of ")) || !bytes.Contains(b, []byte("The part before this")) || bytes.Contains(b, []byte("\x02001a link")) {
		t.Error("a part of a page")
	}
}

func TestFiles(t *testing.T) {
	used := map[string]bool{}
	for _, x := range [][2]string{{"a long name.text", "A_LONG_N.TEX"}, {"a long name.text", "A_LONG~1.TEX"}, {"con.txt", "_CON.TXT"}, {"caf\u00e9", "CAFE"}, {"../x/../y.z", "Y.Z"}, {"\u4f60", "FILE"}} {
		if got := DOSName(x[0], used, false); got != x[1] {
			t.Errorf("%s is %s, not %s", x[0], got, x[1])
		}
	}
	var z bytes.Buffer
	w := zip.NewWriter(&z)
	for _, n := range []string{"d/Read me.txt", "d/GAME.EXE"} {
		f, _ := w.Create(n)
		f.Write([]byte("words"))
	}
	w.Close()
	f := newFile("Things.zip", "https://x.example/Things.zip", z.Bytes(), int64(z.Len()))
	g := f.page()
	if len(g.Links) != 4 || !strings.Contains(g.Body, "READ_ME.TXT") || !strings.Contains(g.Body, "in a folder called THINGS") {
		t.Errorf("%q", g)
	}
	n := 0
	if err := f.send("all", func(k byte, b []byte) { n++ }); err != nil || n != 4 {
		t.Error(n, err)
	}
	if f.send("9", func(byte, []byte) {}) == nil || f.send("x", func(byte, []byte) {}) == nil {
		t.Error("a file that isn't there")
	}
}
