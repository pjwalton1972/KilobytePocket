// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Kilobyte Pocket Link looks after a Psion Series 5mx that's running Kilobyte Pocket, by its cable or by WiFi.
package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
	"time"

	"kilobyte.uk/pocketlink/phone"
	"kilobyte.uk/pocketlink/web"
)

var version = "0"

type running struct{ Host, Key string }

func main() {
	home, _ := os.UserHomeDir()
	base, err := os.UserConfigDir()
	if err != nil {
		base = home
	}
	data := flag.String("data", filepath.Join(base, "Kilobyte Pocket Link"), "where its settings are kept")
	flag.StringVar(&newestAt, "newest", newestAt, "where the newest Pocket is")
	saves := flag.String("saves", filepath.Join(home, "Downloads", "Kilobyte Pocket"), "where files from the Psion go")
	port := flag.Int("port", usualPort, "for Psions on WiFi")
	noWindow := flag.Bool("no-window", false, "only says where the window is, instead of opening it")
	noSandbox := flag.Bool("no-sandbox", false, "for the browser, if this is run as root to try it out")
	inside := flag.String("phone", "", "the socket to talk to an Android app by, when this is inside one")
	name := flag.String("name", "", "what this is called, if it isn't what the network calls it")
	flag.Parse()
	if err := os.MkdirAll(*data, 0o700); err != nil {
		fmt.Fprintln(os.Stderr, "Its settings can't be kept:", err)
		os.Exit(1)
	}
	// If it's running already, that one's window will do.
	mark := filepath.Join(*data, "running.json")
	if b, err := os.ReadFile(mark); err == nil {
		var r running
		if json.Unmarshal(b, &r) == nil && strings.HasPrefix(r.Host, "127.0.0.1:") {
			q, _ := http.NewRequest("POST", "http://"+r.Host+"/api/show", strings.NewReader("{}"))
			q.AddCookie(&http.Cookie{Name: "key", Value: r.Key})
			if a, err := (&http.Client{Timeout: 3 * time.Second}).Do(q); err == nil && a.StatusCode == 200 {
				return
			}
		}
	}
	h := newHub(*data, *port)
	if h.name = *name; h.name == "" {
		h.name, _ = os.Hostname()
	}
	if *inside != "" {
		if h.phone, err = phone.Open(*inside); err != nil {
			fmt.Fprintln(os.Stderr, "It can't talk to the phone:", err)
			os.Exit(1)
		}
		h.phone.Changed = func() { h.mu.Lock(); h.changed(); h.mu.Unlock() }
		*noWindow = true
	}
	var extra []string
	if *noSandbox {
		extra = []string{"--no-sandbox"}
	}
	ours := func() []int { return []int{h.port} }
	if h.phone != nil {
		h.web, err = web.NewOnPhone(*data, h.webSettings, h.phone, ours)
	} else {
		h.web, err = web.New(*data, h.webSettings, func() (string, string) { return browser(*data, "web") }, extra, ours)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "It can't get at the network:", err)
		os.Exit(1)
	}
	l, err := onlyHere()
	if err != nil {
		fmt.Fprintln(os.Stderr, "Its window can't be opened:", err)
		os.Exit(1)
	}
	k := make([]byte, 16)
	rand.Read(k)
	p := &Page{Hub: h, key: hex.EncodeToString(k), host: l.Addr().String(), saves: *saves}
	url := "http://" + p.host + "/?key=" + p.key
	done := make(chan struct{}, 1)
	p.quit = func() {
		select {
		case done <- struct{}{}:
		default:
		}
	}
	p.show = func() {
		if *noWindow {
			return
		}
		if window(url, *data) { // it's been closed
			h.mu.Lock()
			stay := h.set.Stay
			h.mu.Unlock()
			if !stay {
				p.quit()
			}
		}
	}
	b, _ := json.Marshal(running{p.host, p.key})
	os.WriteFile(mark, b, 0o600)
	h.mu.Lock()
	h.listen()
	h.mu.Unlock()
	go h.watchSerial()
	go http.Serve(l, p.handler())
	if *noWindow {
		fmt.Println(url)
	}
	go p.show()
	if h.phone != nil { // it goes when the app does
		go func() { io.Copy(io.Discard, os.Stdin); p.quit() }()
	}
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	select {
	case <-stop:
	case <-done:
	}
	h.mu.Lock()
	if h.psion != nil {
		h.psion.S.Close()
	}
	h.mu.Unlock()
	time.Sleep(300 * time.Millisecond) // for its goodbye
	h.web.Close()
	os.Remove(mark)
}

// window opens the page in one of its own, with Chrome, Edge or Chromium, and returns once it's closed: true. With none of those it's
// a page in whatever browser there is, and there's no telling when that's closed.
func window(url, data string) bool {
	if b, folder := browser(data, "window"); b != "" {
		start := time.Now()
		c := exec.Command(b, "--app="+url, "--user-data-dir="+folder, "--window-size=960,700", "--no-first-run", "--no-default-browser-check", "--disable-sync", "--disable-extensions", "--password-store=basic", "--use-mock-keychain")
		if c.Start() == nil {
			err := c.Wait()
			if time.Since(start) > 3*time.Second {
				return true
			}
			if err == nil { // it's been handed to a window that was open
				return false
			}
		}
	}
	openWith(url)
	return false
}

func found(b string) string {
	if !filepath.IsAbs(b) {
		b, _ = exec.LookPath(b)
	}
	if b == "" {
		return ""
	}
	if _, err := os.Stat(b); err != nil {
		return ""
	}
	return b
}

// browser is the first of those that's here, and a folder that it can keep things in, for what.
func browser(data, what string) (program, folder string) {
	for _, b := range browsers() {
		if b = found(b); b == "" {
			continue
		}
		// Ubuntu's Chromium can only see its own part of the disk.
		r, err := filepath.EvalSymlinks(b)
		home, _ := os.UserHomeDir()
		if s, _ := os.ReadFile("/usr/bin/chromium-browser"); err == nil && (strings.Contains(r, "/snap") || filepath.Base(b) == "chromium-browser" && len(s) < 9999 && strings.Contains(string(s), "/snap/")) {
			return b, filepath.Join(home, "snap", "chromium", "common", "pocketlink-"+what)
		}
		return b, filepath.Join(data, what)
	}
	return "", ""
}

func browsers() []string {
	switch runtime.GOOS {
	case "windows":
		l := []string{}
		for _, e := range []string{"ProgramFiles(x86)", "ProgramFiles", "LocalAppData"} {
			if d := os.Getenv(e); d != "" {
				l = append(l, filepath.Join(d, `Microsoft\Edge\Application\msedge.exe`), filepath.Join(d, `Google\Chrome\Application\chrome.exe`))
			}
		}
		return l
	case "darwin":
		l := []string{}
		for _, n := range []string{"Google Chrome", "Microsoft Edge", "Chromium", "Brave Browser"} {
			l = append(l, "/Applications/"+n+".app/Contents/MacOS/"+n)
		}
		return l
	}
	return []string{"google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "microsoft-edge", "brave-browser"}
}

func opener(what string) *exec.Cmd {
	switch runtime.GOOS {
	case "windows":
		return exec.Command("rundll32", "url.dll,FileProtocolHandler", what)
	case "darwin":
		return exec.Command("open", what)
	}
	return exec.Command("xdg-open", what)
}
func openWith(url string) { opener(url).Start() }
func reveal(folder string) error {
	if runtime.GOOS == "windows" {
		return exec.Command("explorer", folder).Start()
	}
	return opener(folder).Start()
}
