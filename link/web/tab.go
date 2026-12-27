// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	_ "embed"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"math/rand/v2"
	"net/url"
	"os"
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
	c    *Chromium
	jar  string // the file with this Psion's cookies, which no other's pages see
	home func() bool
	mu   sync.Mutex // held for as long as something's being done with it
	used time.Time
	got  *Got
	page uint32
	file *File
	seen map[uint32]visit // the last few pages' numbers, to open them again for someone who's gone back
	old  []uint32

	run                      *run
	session, context, target string

	now          sync.Mutex // for these, which events change
	loads, moves int
	frames       map[string]bool
	coming       *download
}

func (t *Tab) counts() (int, int)  { t.now.Lock(); defer t.now.Unlock(); return t.loads, t.moves }
func (t *Tab) arriving() *download { t.now.Lock(); defer t.now.Unlock(); return t.coming }

func (t *Tab) downloading(f *download) {
	t.now.Lock()
	defer t.now.Unlock()
	if f.frame == t.target || t.frames[f.frame] {
		t.coming = f
	}
}

func (t *Tab) event(method string, params json.RawMessage) {
	var p struct {
		FrameID, Type string
		Frame         struct{ ParentID string }
	}
	json.Unmarshal(params, &p)
	t.now.Lock()
	defer t.now.Unlock()
	switch method {
	case "Page.frameAttached":
		t.frames[p.FrameID] = true
	case "Page.loadEventFired":
		t.loads++
	case "Page.frameNavigated":
		if p.Frame.ParentID == "" {
			t.moves++
		}
	case "Page.javascriptDialogOpening":
		go t.do("Page.handleJavaScriptDialog", obj{"accept": p.Type == "beforeunload" || p.Type == "alert"})
	}
}

func (t *Tab) do(method string, params obj) (json.RawMessage, error) {
	return t.run.say(method, t.session, 20, params)
}

func (t *Tab) script(s string, wait bool, to any) error {
	b, err := t.do("Runtime.evaluate", obj{"expression": s, "returnByValue": true, "awaitPromise": wait})
	if err != nil {
		return err
	}
	var r struct {
		Result           struct{ Value json.RawMessage }
		ExceptionDetails *struct{ Text string }
	}
	if json.Unmarshal(b, &r) != nil || r.ExceptionDetails != nil {
		return refused("the script went wrong")
	}
	if to == nil || r.Result.Value == nil {
		return nil
	}
	return json.Unmarshal(r.Result.Value, to)
}

func (t *Tab) open() error {
	if t.session != "" {
		select {
		case <-t.run.dead:
		default:
			return nil
		}
	}
	r, err := t.c.ready()
	if err != nil {
		return err
	}
	t.run, t.session = r, ""
	t.now.Lock()
	t.frames, t.coming = map[string]bool{}, nil
	t.now.Unlock()
	one := func(method string, p obj, key string) (string, error) {
		b, err := r.say(method, "", 20, p)
		var m map[string]string
		json.Unmarshal(b, &m)
		return m[key], err
	}
	if t.context, err = one("Target.createBrowserContext", nil, "browserContextId"); err != nil {
		return err
	}
	r.say("Browser.setDownloadBehavior", "", 20, obj{"behavior": "allowAndName", "browserContextId": t.context, "downloadPath": r.files, "eventsEnabled": true})
	if b, err := os.ReadFile(t.jar); err == nil {
		var k []obj
		if json.Unmarshal(b, &k) == nil {
			r.say("Storage.setCookies", "", 20, obj{"browserContextId": t.context, "cookies": k})
		}
	}
	target, err := one("Target.createTarget", obj{"url": "about:blank", "browserContextId": t.context}, "targetId")
	if err != nil {
		return err
	}
	t.now.Lock()
	t.target = target
	t.now.Unlock()
	session, err := one("Target.attachToTarget", obj{"targetId": target, "flatten": true}, "sessionId")
	if err != nil {
		return err
	}
	t.session = session
	r.mu.Lock()
	r.listen[session] = t
	r.mu.Unlock()
	for _, x := range []struct {
		method string
		p      obj
	}{
		{"Page.enable", nil}, {"Network.enable", nil},
		{"Network.setBlockedURLs", obj{"urls": []string{"*.mp4*", "*.webm*", "*.m3u8*", "*.woff", "*.woff2", "*.ttf"}}},
		{"Emulation.setDeviceMetricsOverride", obj{"width": 800, "height": 1200, "deviceScaleFactor": 1, "mobile": false}},
		// Everything stays in the one page.
		{"Page.addScriptToEvaluateOnNewDocument", obj{"source": "window.open = u => { if (u) location.href = u; return window; }; addEventListener('click', e => { const a = e.target.closest && e.target.closest('a[target],form[target]'); if (a) a.target = '_self'; }, true); addEventListener('submit', e => { e.target.target = '_self'; }, true);"}},
	} {
		if _, err := t.do(x.method, x.p); err != nil {
			var gone Trouble
			if t.session = ""; !isRefused(err) {
				return err
			}
			gone = "The browser on the computer is too old, or too new"
			return gone
		}
	}
	return nil
}

func (t *Tab) close() {
	if t.session == "" {
		return
	}
	t.run.mu.Lock()
	delete(t.run.listen, t.session)
	t.run.mu.Unlock()
	t.session = ""
	b, err := t.run.say("Storage.getCookies", "", 5, obj{"browserContextId": t.context})
	if err != nil {
		return
	}
	var v struct{ Cookies []obj }
	json.Unmarshal(b, &v)
	keep := []obj{}
	for _, c := range v.Cookies {
		if s, _ := c["session"].(bool); s {
			continue
		}
		k := obj{}
		for _, n := range []string{"name", "value", "domain", "path", "secure", "httpOnly", "sameSite", "expires"} {
			if x, ok := c[n]; ok {
				k[n] = x
			}
		}
		keep = append(keep, k)
	}
	j, _ := json.Marshal(keep)
	os.WriteFile(t.jar, j, 0o600)
	t.run.say("Target.disposeBrowserContext", "", 5, obj{"browserContextId": t.context})
}

var failures = map[string]string{
	"net::ERR_NAME_NOT_RESOLVED": "There's no website by that name", "net::ERR_ABORTED": "That's a file, not a page", "net::ERR_CONNECTION_REFUSED": "That website isn't answering",
	"net::ERR_INTERNET_DISCONNECTED": "The computer isn't online", "net::ERR_BLOCKED_BY_CLIENT": "That page can't be opened", "net::ERR_HTTP_RESPONSE_CODE_FAILURE": "That website only sent an error",
	"net::ERR_CONNECTION_TIMED_OUT": "That website isn't answering", "home": "That's on the home network. Kilobyte Pocket Link's settings can allow it", "no": "That address can't be opened",
}

func (t *Tab) visit(to string, guessed bool) error {
	loads, _ := t.counts()
	host := hostOf(to)
	t.now.Lock()
	t.coming = nil
	t.now.Unlock()
	f := t.c.fence
	if t.home() && f.isHome(host) {
		f.allow(host)
	}
	f.forget(host)
	agent := ""
	if oldOnly(host) {
		agent = oldName
	}
	t.do("Emulation.setUserAgentOverride", obj{"userAgent": agent})
	b, err := t.run.say("Page.navigate", t.session, 45, obj{"url": to})
	if isRefused(err) {
		return Trouble("That isn't a web address")
	} else if err != nil {
		return err
	}
	var r struct{ ErrorText string }
	json.Unmarshal(b, &r)
	e := r.ErrorText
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
		t.now.Lock()
		t.coming = nil
		t.now.Unlock()
		data, err := t.run.fetched(f)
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
	t.now.Lock()
	t.coming = nil
	t.now.Unlock()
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
		k := obj{"type": "keyDown", "key": "Enter", "code": "Enter", "windowsVirtualKeyCode": 13, "text": "\r"}
		t.do("Input.dispatchKeyEvent", k)
		delete(k, "text")
		k["type"] = "keyUp"
		t.do("Input.dispatchKeyEvent", k)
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
            await new Promise(f => requestAnimationFrame(() => setTimeout(f, 0)));
            const b = el.getBoundingClientRect();
            return [b.left + scrollX, b.top + scrollY, b.width, b.height];
        })(%d)`, n), true, &r) != nil || len(r) != 4 || r[2] < 30 || r[3] < 20 {
		return nil
	}
	b, err := t.do("Page.captureScreenshot", obj{"format": "png", "captureBeyondViewport": true, "clip": obj{"x": r[0], "y": r[1], "width": r[2], "height": r[3], "scale": min(1, picW/r[2], picH/r[3])}})
	if err != nil {
		return nil
	}
	var s struct{ Data string }
	json.Unmarshal(b, &s)
	png, _ := base64.StdEncoding.DecodeString(s.Data)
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
