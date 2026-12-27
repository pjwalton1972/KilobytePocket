// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"mime"
	"net/http"
	"net/url"
	"path"
	"strings"
	"sync"
	"time"

	"kilobyte.uk/pocketlink/phone"
)

// NewOnPhone is New for a phone, with its own browser. That has one page, and one lot of cookies, so there's one Psion at a time: another
// one's cookies go before it has a turn.
func NewOnPhone(folder string, settings func() Settings, p *phone.Phone, ports func() []int) (*Server, error) {
	return newServer(folder, settings, ports, 1, func(f *Fence) browser { return &phoneBrowser{p: p, fence: f} })
}

type phoneBrowser struct {
	p     *phone.Phone
	fence *Fence
}

func (b *phoneBrowser) page(id string) surface { return &phonePage{b: b, id: id} }
func (b *phoneBrowser) Stop()                  { b.p.NoWeb() }
func (b *phoneBrowser) forget(id string) {
	if w, err := b.p.Web(); err == nil {
		w.Ask("forget", 10, obj{"who": id})
	}
}

type phonePage struct {
	b  *phoneBrowser
	id string
	w  *phone.Browser

	now          sync.Mutex
	loads, moves int
	coming       *download
	agent        string
}

func (t *phonePage) counts() (int, int)  { t.now.Lock(); defer t.now.Unlock(); return t.loads, t.moves }
func (t *phonePage) arriving() *download { t.now.Lock(); defer t.now.Unlock(); return t.coming }
func (t *phonePage) clear()              { t.now.Lock(); t.coming = nil; t.now.Unlock() }
func (t *phonePage) close() {
	if t.w != nil && t.w.Alive() {
		t.w.Ask("close", 5, nil)
	}
	t.w = nil
}

func (t *phonePage) event(b json.RawMessage) {
	var e struct {
		Event, URL, Name, Agent, Cookie string
		Size                            int64
	}
	json.Unmarshal(b, &e)
	t.now.Lock()
	defer t.now.Unlock()
	switch e.Event {
	case "load":
		t.loads++
	case "move":
		t.moves++
	case "download":
		t.coming = &download{url: e.URL, name: named(e.Name, e.URL), size: max(e.Size, 0), guid: e.Cookie}
		t.agent = e.Agent
	}
}

func (t *phonePage) ask(do string, wait int, with obj) (json.RawMessage, error) {
	if t.w == nil {
		return nil, Trouble("The phone's browser isn't answering")
	}
	v, err := t.w.Ask(do, wait, with)
	var no phone.Refused
	if errors.As(err, &no) {
		return nil, refused(no)
	} else if err != nil {
		return nil, Trouble("The phone's browser isn't answering")
	}
	return v, nil
}

func (t *phonePage) open() error {
	if t.w != nil && t.w.Alive() {
		return nil
	}
	w, err := t.b.p.Web()
	if err != nil {
		return Trouble("The phone's browser won't start. Open Link on the phone, and try again")
	}
	t.w = w
	w.Listen(t.event)
	if _, err := t.ask("open", 20, obj{"who": t.id, "proxy": t.b.fence.address()}); err != nil {
		t.w = nil
		if isRefused(err) {
			return Trouble("The phone's browser is too old: Android System WebView needs updating")
		}
		return err
	}
	return nil
}

func (t *phonePage) navigate(to, agent string) (string, error) {
	b, err := t.ask("go", 45, obj{"url": to, "agent": agent})
	if err != nil {
		return "", err
	}
	var trouble string
	json.Unmarshal(b, &trouble)
	return trouble, nil
}

// There's no waiting for a promise there, so what comes of one is put where it can be looked for.
func (t *phonePage) script(s string, wait bool, to any) error {
	if wait {
		var ok bool
		if err := t.script("(p => { window.__pocketGot = null; p.then(v => window.__pocketGot = [v], () => window.__pocketGot = [null]); return true; })("+s+")", false, &ok); err != nil {
			return err
		}
		for i := 0; i < 100; i++ {
			time.Sleep(50 * time.Millisecond)
			var got []json.RawMessage
			if err := t.script("window.__pocketGot", false, &got); err != nil {
				return err
			}
			if len(got) == 1 {
				if to == nil || string(got[0]) == "null" {
					return nil
				}
				return json.Unmarshal(got[0], to)
			}
		}
		return refused("the script took too long")
	}
	b, err := t.ask("script", 20, obj{"script": "(() => { try { return [" + strings.TrimSpace(s) + "]; } catch (e) { return 0; } })()"})
	if err != nil {
		return err
	}
	var got []json.RawMessage
	if json.Unmarshal(b, &got) != nil || len(got) != 1 {
		return refused("the script went wrong")
	}
	if to == nil || string(got[0]) == "null" {
		return nil
	}
	return json.Unmarshal(got[0], to)
}

// enter does what the key would, for whatever box is being typed in.
func (t *phonePage) enter() {
	t.script(`(() => {
            const el = document.activeElement, k = {key: 'Enter', code: 'Enter', keyCode: 13, which: 13, bubbles: true, cancelable: true};
            if (!el) return;
            const go = el.dispatchEvent(new KeyboardEvent('keydown', k)) && el.dispatchEvent(new KeyboardEvent('keypress', k));
            el.dispatchEvent(new KeyboardEvent('keyup', k));
            if (!go || !el.form || el.tagName === 'TEXTAREA') return;
            const b = [...el.form.elements].find(x => /^(submit|image)$/.test(x.type) && !x.disabled);
            setTimeout(() => b ? b.click() : el.form.requestSubmit(), 0);
        })()`, false, nil)
}

func (t *phonePage) shot(x, y, w, h, scrollX, scrollY, scale float64) []byte {
	b, err := t.ask("shot", 15, obj{"x": x - scrollX, "y": y - scrollY, "w": w, "h": h, "scale": scale})
	if err != nil {
		return nil
	}
	var s string
	json.Unmarshal(b, &s)
	png, _ := base64.StdEncoding.DecodeString(s)
	return png
}

// named is what a file's called: the website may say, or it's the end of its address.
func named(disposition, address string) string {
	if _, m, err := mime.ParseMediaType(disposition); err == nil && m["filename"] != "" {
		return path.Base(strings.ReplaceAll(m["filename"], "\\", "/"))
	}
	if u, err := url.Parse(address); err == nil && path.Base(u.Path) != "/" && path.Base(u.Path) != "." {
		return path.Base(u.Path)
	}
	return "download"
}

// fetched gets a file that the browser was offered, through the same fence.
func (t *phonePage) fetched(f *download) ([]byte, error) {
	wrong := Trouble("That file wouldn't download")
	if f.size > fetchMost {
		return nil, nil
	}
	through, _ := url.Parse("http://" + t.b.fence.address())
	c := &http.Client{Timeout: 2 * time.Minute, Transport: &http.Transport{Proxy: http.ProxyURL(through), DisableKeepAlives: true}}
	q, err := http.NewRequest("GET", f.url, nil)
	if err != nil {
		return nil, wrong
	}
	if t.agent != "" {
		q.Header.Set("User-Agent", t.agent)
	}
	if f.guid != "" {
		q.Header.Set("Cookie", f.guid)
	}
	a, err := c.Do(q)
	if err != nil {
		return nil, wrong
	}
	defer a.Body.Close()
	if a.StatusCode != http.StatusOK {
		return nil, wrong
	}
	b, err := io.ReadAll(io.LimitReader(a.Body, fetchMost+1))
	if err != nil {
		return nil, wrong
	}
	f.size = int64(max(len(b), int(a.ContentLength)))
	if len(b) > fetchMost {
		return nil, nil
	}
	return b, nil
}
