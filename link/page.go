// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package main

import (
	"context"
	"crypto/subtle"
	"embed"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/http"
	"os"
	"path"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"time"

	"kilobyte.uk/pocketlink/mail"
	"kilobyte.uk/pocketlink/organiser"
	"kilobyte.uk/pocketlink/psion"
	"kilobyte.uk/pocketlink/web"
)

//go:embed page
var pages embed.FS

// Page is the window: only this computer can open it, and only with the key that's in its address.
type Page struct {
	*Hub
	key     string
	host    string
	saves   string // where files from the Psion go
	lastOf  string // whose lastWas is
	lastWas *time.Time
	show    func() // brings up the window
	quit    func()
}

type problem struct {
	Error string `json:"error"`
}

func (p *Page) handler() http.Handler {
	m := http.NewServeMux()
	m.HandleFunc("GET /{$}", func(w http.ResponseWriter, r *http.Request) {
		http.SetCookie(w, &http.Cookie{Name: "key", Value: p.key, Path: "/", HttpOnly: true, SameSite: http.SameSiteStrictMode})
		p.file(w, "index.html")
	})
	for _, f := range []string{"style.css", "page.js", "icon.svg", "licences.txt"} {
		m.HandleFunc("GET /"+f, func(w http.ResponseWriter, r *http.Request) { p.file(w, f) })
	}
	m.HandleFunc("GET /api/state", p.state)
	m.HandleFunc("GET /api/list", func(w http.ResponseWriter, r *http.Request) {
		p.with(w, func(x *psion.Psion) (any, error) { return x.List(r.FormValue("path")) })
	})
	m.HandleFunc("GET /api/get", p.get)
	m.HandleFunc("PUT /api/put", p.put)
	for name, f := range map[string]func(x *psion.Psion, a ask) error{
		"folder": func(x *psion.Psion, a ask) error {
			return x.MakeFolder(path.Join(path.Dir(a.Path), psion.Name(path.Base(a.Path))))
		},
		"rename": func(x *psion.Psion, a ask) error {
			return x.Rename(a.Path, path.Join(path.Dir(a.Path), psion.Name(a.To)))
		},
		"clock":  func(x *psion.Psion, a ask) error { defer p.look(x); return x.SetClock() },
		"delete": func(x *psion.Psion, a ask) error { defer p.look(x); return x.Delete(a.Path, a.Folder) },
	} {
		m.HandleFunc("POST /api/"+name, func(w http.ResponseWriter, r *http.Request) {
			a, ok := asked(w, r)
			if ok {
				p.with(w, func(x *psion.Psion) (any, error) { return true, f(x, a) })
			}
		})
	}
	m.HandleFunc("POST /api/save", func(w http.ResponseWriter, r *http.Request) {
		if a, ok := asked(w, r); ok {
			p.with(w, func(x *psion.Psion) (any, error) { return p.save(r.Context(), x, a.Path, a.Folder) })
		}
	})
	// These can take a while, and are stopped by the page letting go.
	for name, f := range map[string]func(ctx context.Context, a ask) (any, error){
		"backup":  func(ctx context.Context, a ask) (any, error) { return p.backUp(ctx, a.Most) },
		"putback": func(ctx context.Context, a ask) (any, error) { return p.putBack(ctx, a.Sure) },
		"update":  func(ctx context.Context, a ask) (any, error) { return p.update(ctx) },
	} {
		m.HandleFunc("POST /api/"+name, func(w http.ResponseWriter, r *http.Request) {
			if a, ok := asked(w, r); ok {
				v, err := f(r.Context(), a)
				give(w, v, err)
			}
		})
	}
	for name, f := range map[string]func(a ask) (any, error){
		"serial": func(a ask) (any, error) { p.useSerial(a.Port); return true, nil },
		"wifi":   func(a ask) (any, error) { p.useWiFi(a.On); return true, nil },
		"code":   func(a ask) (any, error) { return p.newCode(), nil },
		"stay": func(a ask) (any, error) {
			p.mu.Lock()
			defer p.mu.Unlock()
			p.set.Stay = a.On
			p.Hub.save()
			return true, nil
		},
		"modem": func(a ask) (any, error) {
			p.mu.Lock()
			defer p.mu.Unlock()
			p.set.NoModem = !a.On
			p.Hub.save()
			return true, nil
		},
		"remove": func(a ask) (any, error) { p.remove(a.ID); return true, nil },
		"name":   func(a ask) (any, error) { return true, p.rename(a.ID, a.Name) },
		"internet": func(a ask) (any, error) {
			p.mu.Lock()
			defer p.mu.Unlock()
			p.set.Internet = a.On
			p.Hub.save()
			return true, nil
		},
		"looks": func(a ask) (any, error) {
			c, stop := context.WithTimeout(context.Background(), 50*time.Second)
			defer stop()
			l, in := p.web.Looks(c, a.On)
			return map[string]any{"places": l, "inside": in}, nil
		},
		"web":     func(a ask) (any, error) { return true, p.changeWeb(a.Web) },
		"mailadd": func(a ask) (any, error) { return p.addMail(a) },
		"mailset": func(a ask) (any, error) {
			return true, p.mail.Change(a.ID, func(x *mail.Account) bool {
				x.Name, x.Sign = oneLine(a.Name, 80), web.Short(strings.TrimSpace(strings.NewReplacer("\r", "", "\x00", "").Replace(a.Sign)), 1000)
				if a.Password != "" {
					x.Password = mail.Password(x.Address, a.Password)
				}
				return true
			})
		},
		"maildel": func(a ask) (any, error) {
			return true, p.mail.Change(a.ID, func(*mail.Account) bool { return false })
		},
		"datesadd": func(a ask) (any, error) {
			if !p.known(a.Psion) {
				return nil, errors.New("Connect a Psion first")
			}
			ctx, stop := context.WithTimeout(context.Background(), 2*time.Minute)
			defer stop()
			user, password := a.User, a.Password
			if a.ID != "" { // the same as for its email
				for _, x := range p.mail.Accounts("") {
					if x.ID == a.ID {
						a.Address, user, password = x.Address, x.User, x.Password
					}
				}
			}
			n, err := p.dates.Add(ctx, organiser.New{Psion: a.Psion, Address: a.Address, Password: password, User: user, Server: a.Server, Homemade: a.Homemade})
			if x, here := p.here(); err == nil && here == nil && x.S.Who == a.Psion {
				go p.organise(context.Background(), x, false)
			}
			return n, err
		},
		"dateson":   func(a ask) (any, error) { return true, p.dates.Choose(a.ID, a.URL, a.On) },
		"datesinto": func(a ask) (any, error) { return true, p.dates.Into(a.Psion, a.URL, a.Card) },
		"datesdel":  func(a ask) (any, error) { return true, p.dates.Remove(a.ID) },
		"datesauto": func(a ask) (any, error) { return true, p.dates.SetAuto(a.On) },
		"zone":      func(a ask) (any, error) { p.dates.SetZone(a.Zone); return true, nil },
		"datesnow": func(a ask) (any, error) {
			x, err := p.here()
			if err != nil {
				return nil, err
			}
			return p.organise(context.Background(), x, a.Sure)
		},
		"saves": func(a ask) (any, error) {
			at := p.saves
			if a.On { // the backups
				if at = filepath.Join(p.saves, "Backups"); p.phone != nil {
					at = p.saves
				}
			}
			os.MkdirAll(at, 0o755)
			if p.phone != nil {
				p.phone.Tell("reveal", true)
				return true, nil
			}
			return true, reveal(at)
		},
		"show": func(a ask) (any, error) { go p.show(); return true, nil },
		"quit": func(a ask) (any, error) {
			go func() { time.Sleep(200 * time.Millisecond); p.quit() }()
			return true, nil
		},
	} {
		m.HandleFunc("POST /api/"+name, func(w http.ResponseWriter, r *http.Request) {
			if a, ok := asked(w, r); ok {
				v, err := f(a)
				give(w, v, err)
			}
		})
	}
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		// Other websites can't get at it: they don't have the key, and a name of theirs that leads here isn't ours.
		k := r.URL.Query().Get("key")
		if c, err := r.Cookie("key"); err == nil && r.URL.Path != "/" {
			k = c.Value
		}
		if r.Host != p.host || subtle.ConstantTimeCompare([]byte(k), []byte(p.key)) != 1 {
			http.Error(w, "Start Kilobyte Pocket Link again to open its window.", http.StatusForbidden)
			return
		}
		w.Header().Set("Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'")
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Referrer-Policy", "no-referrer")
		w.Header().Set("Cache-Control", "no-store")
		m.ServeHTTP(w, r)
	})
}

func (p *Page) file(w http.ResponseWriter, name string) {
	b, _ := pages.ReadFile("page/" + name)
	w.Header().Set("Content-Type", map[string]string{".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "text/javascript", ".svg": "image/svg+xml", ".txt": "text/plain; charset=utf-8"}[path.Ext(name)])
	w.Write(b)
}

type ask struct {
	Path, To, Port string
	Folder, On     bool

	ID, Name, Sign, Psion               string
	Address, Password, User, IMAP, SMTP string
	Homemade                            bool
	Web                                 web.Settings
	Server, URL, Zone                   string
	Card, Sure                          bool
	Most                                int64
}

func asked(w http.ResponseWriter, r *http.Request) (a ask, ok bool) {
	if json.NewDecoder(http.MaxBytesReader(w, r.Body, 1<<16)).Decode(&a) != nil {
		http.Error(w, "What?", http.StatusBadRequest)
		return a, false
	}
	return a, true
}

func give(w http.ResponseWriter, v any, err error) {
	w.Header().Set("Content-Type", "application/json")
	if err != nil {
		s := err.Error()
		w.WriteHeader(http.StatusConflict)
		v = problem{strings.ToUpper(s[:1]) + s[1:]}
	}
	json.NewEncoder(w).Encode(v)
}

func (p *Page) with(w http.ResponseWriter, f func(*psion.Psion) (any, error)) {
	x, err := p.here()
	if err != nil {
		give(w, nil, err)
		return
	}
	v, err := f(x)
	give(w, v, err)
}

func oneLine(s string, most int) string {
	return web.Short(strings.TrimSpace(strings.Map(func(c rune) rune {
		if c < 32 {
			return ' '
		}
		return c
	}, s)), most)
}

func (h *Hub) rename(id, name string) error {
	h.mu.Lock()
	defer h.mu.Unlock()
	if name = oneLine(name, 40); name == "" {
		return errors.New("It needs a name")
	}
	for i := range h.set.Psions {
		if h.set.Psions[i].ID == id {
			h.set.Psions[i].Name = name
		}
	}
	h.save()
	return nil
}

func (h *Hub) changeWeb(s web.Settings) error {
	s.Brave, s.Marginalia = oneLine(strings.TrimSpace(s.Brave), 200), oneLine(strings.TrimSpace(s.Marginalia), 200)
	h.mu.Lock()
	was, had := h.set.Web.Brave, h.set.Web.Searxng
	h.mu.Unlock()
	if s.Brave != "" && s.Brave != was {
		if err := web.TryBrave(s.Brave); err != nil {
			return err
		}
	}
	if s.Search = strings.TrimSpace(s.Search); s.Search == web.Frog {
		s.Search = ""
	}
	if s.Searxng = strings.TrimSpace(s.Searxng); s.Searxng != "" && s.Searxng != had {
		at, err := web.TrySearxng(s.Searxng)
		if err != nil {
			return err
		}
		s.Searxng = at
	}
	if s.Search == "searxng" && s.Searxng == "" {
		return errors.New("Say where SearXNG is, under Your own, and keys")
	}
	if s.Search == "brave" && s.Brave == "" || s.Search == "marginalia" && s.Marginalia == "" {
		return errors.New("That one needs its key, under Your own, and keys")
	}
	if s.Search != "" && !web.Known(s.Search) && (!strings.HasPrefix(s.Search, "http") || !strings.Contains(s.Search, "%s") || strings.ContainsAny(s.Search, " <>\"")) {
		return errors.New("That search address needs to start with https:// and have %s in it, where the words go")
	}
	s.Blocked = web.Short(s.Blocked, 50000)
	s.Off = slices.DeleteFunc(s.Off, func(x string) bool { return !web.Known(x) })
	s.Engines = slices.DeleteFunc(s.Engines, func(x string) bool { return x == "" || len(x) > 60 || strings.Contains(x, ",") })
	h.mu.Lock()
	defer h.mu.Unlock()
	looks := h.set.Web
	h.set.Web = s
	if looks.Search != s.Search || looks.Brave != s.Brave || looks.Marginalia != s.Marginalia || looks.Searxng != s.Searxng || looks.Afresh != s.Afresh || !slices.Equal(looks.Off, s.Off) || !slices.Equal(looks.Engines, s.Engines) {
		defer h.web.Changed()
	}
	h.save()
	return nil
}

func (h *Hub) known(id string) bool {
	h.mu.Lock()
	defer h.mu.Unlock()
	for _, k := range h.set.Psions {
		if k.ID == id {
			return true
		}
	}
	return false
}

func (p *Page) addMail(a ask) (any, error) {
	p.mu.Lock()
	ok := false
	for _, k := range p.set.Psions {
		ok = ok || k.ID == a.Psion
	}
	p.mu.Unlock()
	if !ok {
		return nil, errors.New("Connect a Psion first, as each account belongs to one")
	}
	x, err := mail.Find(mail.New{Address: a.Address, Password: a.Password, Name: oneLine(a.Name, 80), User: a.User, IMAP: a.IMAP, SMTP: a.SMTP, Homemade: a.Homemade})
	if err != nil {
		return nil, err
	}
	x.Psion = a.Psion
	p.mail.Add(x)
	p.mu.Lock()
	p.changed()
	p.mu.Unlock()
	return x.Address, nil
}

// state answers when there's something that the page hasn't seen, or after a while.
func (p *Page) state(w http.ResponseWriter, r *http.Request) {
	seen, _ := strconv.Atoi(r.FormValue("seen"))
	for i := 0; i < 80; i++ {
		p.mu.Lock()
		v := p.version
		p.mu.Unlock()
		if v != seen {
			break
		}
		select {
		case <-time.After(100 * time.Millisecond):
		case <-r.Context().Done():
			return
		}
	}
	p.mu.Lock()
	defer p.mu.Unlock()
	code := p.code
	type account struct {
		ID, Address, Name, Sign, Psion, IMAP, SMTP string
		Homemade                                   bool
	}
	accounts := []account{}
	for _, a := range p.mail.Accounts("") {
		accounts = append(accounts, account{a.ID, a.Address, a.Name, a.Sign, a.Psion, a.IMAP.Host, a.SMTP.Host, a.IMAPPin+a.SMTPPin != ""})
	}
	type one struct {
		ID, Name, From string
		Seen           time.Time
		Busy           bool
	}
	psions := []one{}
	for _, k := range p.set.Psions {
		psions = append(psions, one{k.ID, k.Name, k.From, k.Seen, p.busy[k.ID] > 0})
	}
	here := ""
	if p.psion != nil {
		here = p.psion.S.Who
	}
	var last *time.Time
	if here != "" {
		last = p.last(here)
	}
	program, usb := "phone", ""
	if p.phone == nil {
		program, _ = browser("", "")
	} else {
		usb = p.phone.Now().USB
	}
	if time.Now().After(p.codeEnds) {
		code = ""
	}
	give(w, map[string]any{"seen": p.version, "connected": p.psion != nil, "way": p.way, "info": p.info, "job": p.job,
		"port": p.set.Serial, "ports": p.ports(), "cable": p.cable, "wifi": p.set.WiFi, "air": p.air, "address": p.address(), "code": code,
		"psions": psions, "here": here, "backedUp": last, "copying": p.copying, "turned": p.turned, "newer": p.newer(), "accounts": accounts, "dates": p.dates.State(), "tidying": p.tidying, "speaks": p.speaks, "web": p.set.Web, "internet": p.set.Internet, "modem": !p.set.NoModem, "online": p.online, "browser": program != "", "phone": p.phone != nil, "usb": usb, "stay": p.set.Stay, "saves": strings.TrimPrefix(p.saves, "/storage/emulated/0/"), "version": version}, nil)
}

func (p *Page) put(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query() // (looking for them in the body would use it up)
	p.with(w, func(x *psion.Psion) (any, error) {
		folder, name := path.Split(q.Get("path"))
		name = psion.Name(name)
		ms, _ := strconv.ParseInt(q.Get("when"), 10, 64)
		if r.ContentLength < 0 {
			return nil, fmt.Errorf("How big is it?")
		}
		progress, end := p.doing(name, true)
		defer end()
		err := x.Put(r.Context(), path.Join(folder, name), r.Body, r.ContentLength, time.UnixMilli(ms), progress)
		if q.Get("last") != "" {
			go p.look(x)
		}
		return name, err
	})
}

func (p *Page) get(w http.ResponseWriter, r *http.Request) {
	x, err := p.here()
	if err != nil {
		give(w, nil, err)
		return
	}
	f := r.FormValue("path")
	progress, end := p.doing(path.Base(f), false)
	defer end()
	w.Header().Set("Content-Disposition", "attachment")
	x.Get(r.Context(), f, w, progress)
}

// save copies a file, or a folder and what's in it, to this computer. It says what it was called there.
func (p *Page) save(ctx context.Context, x *psion.Psion, f string, folder bool) (string, error) {
	if err := os.MkdirAll(p.saves, 0o755); err != nil {
		return "", err
	}
	to := free(filepath.Join(p.saves, psion.Name(path.Base(f))))
	return filepath.Base(to), p.copyTo(ctx, x, f, to, folder)
}

// free is a name that nothing has.
func free(f string) string {
	e := filepath.Ext(f)
	for n, t := 2, f; ; n++ {
		if _, err := os.Lstat(t); err != nil {
			return t
		}
		t = fmt.Sprintf("%s %d%s", strings.TrimSuffix(f, e), n, e)
	}
}

func (p *Page) copyTo(ctx context.Context, x *psion.Psion, f, to string, folder bool) error {
	if folder {
		l, err := x.List(f)
		if err != nil {
			return err
		}
		if err := os.MkdirAll(to, 0o755); err != nil {
			return err
		}
		for _, e := range l {
			if err := p.copyTo(ctx, x, path.Join(f, e.Name), filepath.Join(to, psion.Name(e.Name)), e.Folder); err != nil {
				return err
			}
		}
		return nil
	}
	progress, end := p.doing(path.Base(f), false)
	defer end()
	o, err := os.Create(to + ".part")
	if err != nil {
		return err
	}
	err = x.Get(ctx, f, o, progress)
	if e := o.Close(); err == nil {
		err = e
	}
	if err == nil {
		err = os.Rename(to+".part", to)
	}
	if err != nil {
		os.Remove(to + ".part")
	}
	return err
}

func onlyHere() (net.Listener, error) { return net.Listen("tcp", "127.0.0.1:0") }
