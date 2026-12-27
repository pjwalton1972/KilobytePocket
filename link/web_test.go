// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package main

import (
	"bytes"
	"compress/flate"
	"context"
	"io"
	"net"
	"net/http"
	"os"
	"runtime"
	"strings"
	"testing"
	"time"

	"kilobyte.uk/pocketlink/web"
)

// A page from this computer, by way of a real browser if there is one. POCKET_BROWSER=must fails if there isn't.
func TestOpensAPage(t *testing.T) {
	folder := t.TempDir()
	program, _ := browser(folder, "web")
	var at []string
	if l, err := net.InterfaceAddrs(); err == nil {
		for _, a := range l {
			if n, ok := a.(*net.IPNet); ok && n.IP.IsPrivate() && n.IP.To4() != nil {
				at = append(at, n.IP.String())
			}
		}
	}
	if program == "" || len(at) == 0 {
		if os.Getenv("POCKET_BROWSER") != "" {
			t.Fatal("there's no browser, or no network: ", program, at)
		}
		t.Skip("there's no browser, or no network")
	}
	l, err := net.Listen("tcp", net.JoinHostPort(at[0], "0"))
	if err != nil {
		t.Skip(err)
	}
	defer l.Close()
	go http.Serve(l, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		io.WriteString(w, "<title>Zoë's page</title><h1>Welcome</h1><p id=a></p><p><a href='/two'>Another</a></p><script>a.textContent='Made by '+'a script'</script>")
	}))
	set := web.Usual()
	set.Home = true
	var extra []string
	if runtime.GOOS == "linux" && os.Getuid() == 0 {
		extra = []string{"--no-sandbox"}
	}
	s, err := web.New(folder, func() web.Settings { return set }, func() (string, string) { return browser(folder, "web") }, extra, func() []int { return nil })
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	ctx, stop := context.WithTimeout(context.Background(), 90*time.Second)
	defer stop()
	var page []byte
	var said []string
	err = s.Answer(ctx, "0011223344556677", "pd", "O http://"+l.Addr().String()+"/", nil, func(kind byte, b []byte) {
		said = append(said, string(kind)+" "+string(b[:min(len(b), 80)]))
		if kind == 'P' {
			page = bytes.Clone(b)
		}
	})
	if err != nil || len(page) < 9 {
		t.Fatal(err, said)
	}
	for i := 0; i < len(page) && i < 40; i++ { // it's squeezed, after something short
		if b, _ := io.ReadAll(flate.NewReader(bytes.NewReader(page[i:]))); strings.Contains(string(b), "Made by a script") && strings.Contains(string(b), "Another") {
			return
		}
	}
	t.Error("that isn't the page: ", said)
}
