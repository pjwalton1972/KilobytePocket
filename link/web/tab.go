// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	_ "embed"
	"encoding/json"
	"fmt"
	"math/rand/v2"
	"net/url"
	"regexp"
	"strings"
	"sync"
	"time"
)

//go:embed page.js
var pageScript string

// Most websites are told it's Chromium, which it is, and what they send depends on that. These are for old machines alone,
// and are told what's really asking.
const oldName = "KilobytePocket/1.0 (Psion Series 5mx)"

func oldOnly(host string) bool {
	return host == "frogfind.com" || strings.HasSuffix(host, ".frogfind.com")
}

// Got is a page, boiled down. page.js says what the marks in its body are.
type Got struct {
	Title  string   `json:"title"`
	URL    string   `json:"url"`
	Links  []string `json:"links"`
	Fields []field  `json:"fields"`
	Pics   []Pic    `json:"pics"`
	Body   string   `json:"body"`
}
type field struct {
	Kind    string   `json:"kind"`
	Value   string   `json:"value"`
	Hint    string   `json:"hint"`
	Group   string   `json:"group"`
	Options []string `json:"options"`
}
type Pic struct {
	Alt string `json:"alt"`
	W   int    `json:"w"`
	H   int    `json:"h"`
}

type visit struct {
	url   string
	whole bool
	boxes string
}

// Tab is one Psion's page, left open so that its boxes can be filled in.
type Tab struct {
	surface
	fence *Fence
	home  func() bool
	mu    sync.Mutex // held for as long as something's being done with it
	used  time.Time
	found *Got // the last page of what was looked for
	got   *Got
	page  uint32
	file  *File
	seen  map[uint32]visit // the last few pages' numbers, to open them again for someone who's gone back
	old   []uint32
}

// surface is one page of a browser: a computer's own, or a phone's.
type surface interface {
	open() error                                             // gets it ready, if it isn't
	close()                                                  // and keeps its cookies
	navigate(to, agent string) (trouble string, err error)   // trouble: in Chromium's words, net::ERR_something. agent: "" for the usual
	script(s string, wait bool, to any) error                // wait: for its promise
	enter()                                                  // the key, in whichever box is being typed in
	shot(x, y, w, h, scrollX, scrollY, scale float64) []byte // a PNG of part of the page
	counts() (loads, moves int)                              // how many times it has finished loading, and gone somewhere
	arriving() *download                                     // a file that it's been given instead of a page
	clear()                                                  // that's been dealt with
	fetched(f *download) ([]byte, error)                     // all of it, or nothing if it's too big
}

var failures = map[string]string{
	"net::ERR_NAME_NOT_RESOLVED": "There's no website by that name", "net::ERR_ABORTED": "That's a file, not a page", "net::ERR_CONNECTION_REFUSED": "That website isn't answering",
	"net::ERR_INTERNET_DISCONNECTED": "The computer isn't online", "net::ERR_BLOCKED_BY_CLIENT": "That page can't be opened", "net::ERR_HTTP_RESPONSE_CODE_FAILURE": "That website only sent an error",
	"net::ERR_CONNECTION_TIMED_OUT": "That website isn't answering", "home": "That's on the home network. Kilobyte Pocket Link's settings can allow it", "no": "That address can't be opened",
}

func (t *Tab) visit(to string, guessed bool) error {
	loads, _ := t.counts()
	host := hostOf(to)
	t.clear()
	f := t.fence
	if t.home() && f.isHome(host) {
		f.allow(host)
	}
	f.forget(host)
	agent := ""
	if oldOnly(host) {
		agent = oldName
	}
	e, err := t.navigate(to, agent)
	if isRefused(err) {
		return Trouble("That isn't a web address")
	} else if err != nil {
		return err
	}
	if e == "net::ERR_ABORTED" { // it's a file
		for i := 0; i < 20; i++ {
			if t.arriving() != nil {
				return nil
			}
			time.Sleep(100 * time.Millisecond)
		}
	}
	if e == "net::ERR_TUNNEL_CONNECTION_FAILED" || e == "net::ERR_HTTP_RESPONSE_CODE_FAILURE" || e == "net::ERR_EMPTY_RESPONSE" { // it's the fence that knows
		if k, ok := map[string]string{"name": "net::ERR_NAME_NOT_RESOLVED", "refused": "net::ERR_CONNECTION_REFUSED", "late": "net::ERR_CONNECTION_TIMED_OUT", "home": "home", "no": "no"}[f.reason(host)]; ok {
			e = k
		}
	}
	if guessed && strings.HasPrefix(to, "https://") && (e == "net::ERR_SSL_PROTOCOL_ERROR" || e == "net::ERR_CONNECTION_REFUSED" || e == "net::ERR_CONNECTION_TIMED_OUT") {
		return t.visit("http://"+to[8:], false) // it only has the older kind
	}
	if e != "" {
		if s, ok := failures[e]; ok {
			return Trouble(s)
		}
		return Trouble("That page wouldn't open (" + strings.ToLower(strings.ReplaceAll(strings.TrimPrefix(e, "net::ERR_"), "_", " ")) + ")")
	}
	t.settle(loads)
	return nil
}

// settle waits until it has loaded, and its words have stopped changing; but not for ever.
func (t *Tab) settle(loads int) {
	was, same := "", 0
	for end := time.Now().Add(12 * time.Second); time.Now().Before(end); {
		time.Sleep(250 * time.Millisecond)
		now := ""
		if t.script("document.readyState + (document.body ? document.body.innerText.length : 0)", false, &now) != nil { // between pages
			was = ""
			continue
		}
		if now == was {
			same++
		} else {
			same = 0
		}
		was = now
		if strings.HasPrefix(now, "loading") {
			continue
		}
		enough := 6
		if l, _ := t.counts(); now == "complete0" || now == "interactive0" {
			enough = 8
		} else if l > loads || strings.HasPrefix(now, "complete") {
			enough = 2
		}
		if same >= enough {
			return
		}
	}
}

func number() uint32 { return rand.Uint32() | 1 }

func (t *Tab) read(whole bool) error {
	if f := t.arriving(); f != nil {
		t.clear()
		data, err := t.fetched(f)
		if err != nil {
			return err
		}
		t.file = newFile(f.name, f.url, data, f.size)
		t.got, t.page = t.file.page(), t.file.number
		return nil
	}
	if err := t.look(whole); err != nil {
		return err
	}
	// A question that has to be answered first, about cookies say, hides everything else: show that.
	if !whole && thin(t.got) {
		if err := t.look(true); err != nil {
			return err
		}
	}
	t.page = number()
	t.seen[t.page] = visit{t.got.URL, whole, boxes(t.got)}
	if t.old = append(t.old, t.page); len(t.old) > 30 {
		delete(t.seen, t.old[0])
		t.old = t.old[1:]
	}
	return nil
}

func boxes(g *Got) string {
	s := ""
	for _, f := range g.Fields {
		s += f.Kind + f.Hint + "\n"
	}
	return s
}

func (t *Tab) look(whole bool) error {
	s := fmt.Sprintf("(%s)(%t)", pageScript[strings.Index(pageScript, "(whole)"):], whole)
	for i := 0; ; i++ {
		var j string
		err := t.script(s, false, &j)
		if err == nil {
			t.got = &Got{}
			if err = json.Unmarshal([]byte(j), t.got); err == nil {
				break
			}
		}
		if i == 2 {
			return Trouble("That page can't be read")
		}
		time.Sleep(500 * time.Millisecond)
	}
	if strings.HasPrefix(t.got.URL, "chrome") || strings.HasPrefix(t.got.URL, "edge") {
		return Trouble("That page wouldn't open")
	}
	return nil
}

// fill puts what was typed into the page's own boxes, and presses one of its buttons, or Enter.
func (t *Tab) fill(values [][2]any, press int) error {
	loads, moves := t.counts()
	t.clear()
	v, _ := json.Marshal(values)
	var ok any
	err := t.script(fmt.Sprintf(`((values, press) => {
            const f = (window.__pocket || {}).fields;
            if (!f) return false;
            for (const [n, v] of values) {
                const el = f[n]; if (!el) continue;
                if (el.tagName === 'SELECT') el.selectedIndex = +v;
                else if (el.type === 'checkbox' || el.type === 'radio') { if (el.checked !== (v === '1')) el.click(); continue; }
                else { const p = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement : HTMLInputElement; Object.getOwnPropertyDescriptor(p.prototype, 'value').set.call(el, v); }
                el.dispatchEvent(new Event('input', {bubbles: true})); el.dispatchEvent(new Event('change', {bubbles: true}));
            }
            const el = f[press]; if (!el) return false;
            if (el.tagName === 'BUTTON' || /^(submit|button|reset|image)$/.test(el.type) || el.getAttribute('role') === 'button') { setTimeout(() => el.click(), 0); return true; }
            el.focus();
            return 'enter';
        })(%s, %d)`, v, press), false, &ok)
	if err != nil && !isRefused(err) {
		return err
	}
	if err != nil || ok == nil || ok == false {
		return Trouble("That page has changed. Open it again")
	}
	if ok == "enter" {
		t.enter()
	}
	m := moves
	for i := 0; i < 12 && m == moves; i++ { // it may go somewhere
		time.Sleep(100 * time.Millisecond)
		if t.arriving() != nil {
			return nil
		}
		_, m = t.counts()
	}
	if m == moves {
		loads--
	}
	t.settle(loads)
	return nil
}

const (
	picW, picH, picMost, picBytes = 420, 260, 12, 120000
)

// picture is as the browser draws it, whatever kind it is, in the screen's four greys. None if it's not worth having.
func (t *Tab) picture(n int) *Grey {
	var r []float64
	if t.script(fmt.Sprintf(`(async n => {
            const el = ((window.__pocket || {}).pics || [])[n]; if (!el || !el.isConnected) return null;
            el.scrollIntoView({block: 'center', behavior: 'instant'});
            for (let i = 0; i < 20 && !(el.complete && el.naturalWidth); i++) await new Promise(f => setTimeout(f, 100));
            if (!el.naturalWidth) return null;
            const over = [...document.querySelectorAll('body *')].filter(x => { const p = getComputedStyle(x).position; return (p === 'fixed' || p === 'sticky') && !x.contains(el) && x.style.visibility !== 'hidden'; });
            for (const x of over) x.style.setProperty('visibility', 'hidden', 'important');
            await new Promise(f => { requestAnimationFrame(() => setTimeout(f, 0)); setTimeout(f, 500); });
            const b = el.getBoundingClientRect();
            return [b.left + scrollX, b.top + scrollY, b.width, b.height, scrollX, scrollY];
        })(%d)`, n), true, &r) != nil || len(r) != 6 || r[2] < 30 || r[3] < 20 {
		return nil
	}
	png := t.shot(r[0], r[1], r[2], r[3], r[4], r[5], min(1, picW/r[2], picH/r[3]))
	if png == nil {
		return nil
	}
	g, _ := NewGrey(png)
	return g
}

func hostOf(s string) string {
	u, err := url.Parse(s)
	if err != nil {
		return ""
	}
	return strings.ToLower(u.Hostname())
}

var marks = regexp.MustCompile(`[\x00-\x20]`)

// thin: there's next to nothing on it.
func thin(g *Got) bool {
	return len(g.Pics) == 0 && len(g.Fields) == 0 && len(g.Links) < 2 && len([]rune(marks.ReplaceAllString(g.Body, ""))) < 25
}
