// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"encoding/base64"
	"encoding/json"
	"os"
	"sync"
)

// chromiumPage is a surface of Chrome, Edge or Chromium's.
type chromiumPage struct {
	c   *Chromium
	jar string // the file with this Psion's cookies, which no other's pages see

	run                      *run
	session, context, target string

	now          sync.Mutex // for these, which events change
	loads, moves int
	frames       map[string]bool
	coming       *download
}

func (t *chromiumPage) clear()                              { t.now.Lock(); t.coming = nil; t.now.Unlock() }
func (t *chromiumPage) fetched(f *download) ([]byte, error) { return t.run.fetched(f) }

func (t *chromiumPage) navigate(to, agent string) (string, error) {
	t.do("Emulation.setUserAgentOverride", obj{"userAgent": agent})
	b, err := t.run.say("Page.navigate", t.session, 45, obj{"url": to})
	var r struct{ ErrorText string }
	json.Unmarshal(b, &r)
	return r.ErrorText, err
}

func (t *chromiumPage) enter() {
	k := obj{"type": "keyDown", "key": "Enter", "code": "Enter", "windowsVirtualKeyCode": 13, "text": "\r"}
	t.do("Input.dispatchKeyEvent", k)
	delete(k, "text")
	k["type"] = "keyUp"
	t.do("Input.dispatchKeyEvent", k)
}

func (t *chromiumPage) shot(x, y, w, h, _, _, scale float64) []byte {
	b, err := t.do("Page.captureScreenshot", obj{"format": "png", "captureBeyondViewport": true, "clip": obj{"x": x, "y": y, "width": w, "height": h, "scale": scale}})
	if err != nil {
		return nil
	}
	var s struct{ Data string }
	json.Unmarshal(b, &s)
	png, _ := base64.StdEncoding.DecodeString(s.Data)
	return png
}

func (t *chromiumPage) counts() (int, int) {
	t.now.Lock()
	defer t.now.Unlock()
	return t.loads, t.moves
}
func (t *chromiumPage) arriving() *download { t.now.Lock(); defer t.now.Unlock(); return t.coming }

func (t *chromiumPage) downloading(f *download) {
	t.now.Lock()
	defer t.now.Unlock()
	if f.frame == t.target || t.frames[f.frame] {
		t.coming = f
	}
}

func (t *chromiumPage) event(method string, params json.RawMessage) {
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

func (t *chromiumPage) do(method string, params obj) (json.RawMessage, error) {
	return t.run.say(method, t.session, 20, params)
}

func (t *chromiumPage) script(s string, wait bool, to any) error {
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

func (t *chromiumPage) open() error {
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

func (t *chromiumPage) close() {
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
