// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"context"
	"encoding/json"
	"errors"
	"net"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"kilobyte.uk/pocketlink/mail"
)

// Account is somewhere that has calendars or address books, for one Psion.
type Account struct {
	ID          string       `json:"id"`
	Psion       string       `json:"psion"`
	Name        string       `json:"name"` // what to call it
	User        string       `json:"user"`
	Password    string       `json:"password"`
	Pin         string       `json:"pin,omitempty"` // of a home-made certificate that the person's said is all right
	Collections []Collection `json:"collections"`
}

// Psion is what's been chosen for one.
type Psion struct {
	Entries  string    `json:"entries"` // the calendar that new ones go in
	Contacts string    `json:"contacts"`
	Last     time.Time `json:"last"`
	Said     []string  `json:"said"` // what came of it
	Trouble  string    `json:"trouble"`
	Ask      string    `json:"ask"`
	Mine     bool      `json:"-"`
}

type kept struct {
	Zone     string            `json:"zone"`
	Auto     bool              `json:"auto"` // whenever a Psion connects
	Accounts []Account         `json:"accounts"`
	Psions   map[string]*Psion `json:"psions"`
}

// Organiser is all of it.
type Organiser struct {
	folder  string
	Changed func()
	mu      sync.Mutex
	set     kept
	busy    sync.Mutex
}

func Open(folder string) *Organiser {
	o := &Organiser{folder: folder, Changed: func() {}, set: kept{Auto: true}}
	b, _ := os.ReadFile(o.path("organiser"))
	json.Unmarshal(b, &o.set)
	if o.set.Psions == nil {
		o.set.Psions = map[string]*Psion{}
	}
	return o
}

func (o *Organiser) path(name string) string { return filepath.Join(o.folder, name+".json") }
func (o *Organiser) save() error {
	b, _ := json.MarshalIndent(o.set, "", "  ")
	return write(o.path("organiser"), b)
}

func (o *Organiser) psion(id string) *Psion {
	if o.set.Psions[id] == nil {
		o.set.Psions[id] = &Psion{}
	}
	return o.set.Psions[id]
}

// State is for the page, and has no passwords.
func (o *Organiser) State() map[string]any {
	o.mu.Lock()
	defer o.mu.Unlock()
	l := []Account{}
	for _, a := range o.set.Accounts {
		a.Password, a.Pin = "", ""
		a.Collections = append([]Collection{}, a.Collections...)
		l = append(l, a)
	}
	m := map[string]Psion{}
	for k, p := range o.set.Psions {
		m[k] = *p
	}
	return map[string]any{"accounts": l, "psions": m, "auto": o.set.Auto}
}

func (o *Organiser) SetZone(z string) {
	o.mu.Lock()
	defer o.mu.Unlock()
	if _, err := time.LoadLocation(z); err == nil && z != "" && z != "Local" && z != o.set.Zone {
		o.set.Zone = z
		o.save()
	}
}

func (o *Organiser) SetAuto(on bool) error {
	o.mu.Lock()
	defer o.mu.Unlock()
	o.set.Auto = on
	return o.save()
}

func (o *Organiser) home() home {
	if z, err := time.LoadLocation(o.set.Zone); err == nil && o.set.Zone != "" {
		return home{z}
	}
	if s := time.Local.String(); s != "Local" && s != "" {
		return home{time.Local}
	}
	z, _ := time.LoadLocation("Europe/London")
	return home{z}
}

// Wanted says whether a Psion has anything to be kept the same as.
func (o *Organiser) Wanted(psion string) (auto, any bool) {
	o.mu.Lock()
	defer o.mu.Unlock()
	for _, a := range o.set.Accounts {
		for _, c := range a.Collections {
			any = any || a.Psion == psion && c.On
		}
	}
	return o.set.Auto && any, any
}

// where are the places to look, for calendars or for address books.
func where(address, server string, card bool) (l []string) {
	kind := map[bool]string{false: "caldav", true: "carddav"}[card]
	add := func(s string) { l = append(l, s) }
	if server = strings.TrimSpace(server); server != "" {
		if !strings.Contains(server, "://") {
			server = "https://" + server
		}
		u, err := url.Parse(server)
		if err != nil || u.Host == "" {
			return nil
		}
		if strings.Trim(u.Path, "/") != "" {
			add(u.String())
		}
		u.Path, u.RawQuery = "/.well-known/"+kind, ""
		add(u.String())
		u.Path = "/"
		add(u.String())
		u.Path = "/remote.php/dav/" // Nextcloud's, if no one's told it what .well-known is
		add(u.String())
		return l
	}
	_, d, _ := strings.Cut(strings.ToLower(address), "@")
	switch {
	case d == "gmail.com" || d == "googlemail.com":
		if card {
			add("https://www.googleapis.com/carddav/v1/principals/" + address + "/lists/default/")
			add("https://www.googleapis.com/.well-known/carddav")
		} else {
			add("https://www.google.com/calendar/dav/" + address + "/user")
			add("https://www.google.com/calendar/dav/" + address + "/events/")
		}
		return l
	case strings.HasPrefix(d, "yahoo.") || d == "ymail.com" || d == "rocketmail.com":
		if !card {
			add("https://caldav.calendar.yahoo.com/")
			add("https://caldav.calendar.yahoo.com/.well-known/caldav")
		}
		return l
	case d == "icloud.com" || d == "me.com" || d == "mac.com":
		add("https://" + map[bool]string{false: "caldav", true: "contacts"}[card] + ".icloud.com/")
		return l
	case d == "":
		return nil
	}
	if _, s, err := net.LookupSRV(kind+"s", "tcp", d); err == nil && len(s) > 0 && strings.Trim(s[0].Target, ".") != "" {
		h := strings.TrimSuffix(s[0].Target, ".")
		if s[0].Port != 443 {
			h = net.JoinHostPort(h, itoa(int(s[0].Port)))
		}
		add("https://" + h + "/.well-known/" + kind)
		add("https://" + h + "/")
	}
	add("https://" + d + "/.well-known/" + kind)
	return l
}

func itoa(n int) string { b, _ := json.Marshal(n); return string(b) }

// New is what a person has said about an account.
type New struct {
	Psion, Address, Password, User, Server string
	Homemade                               bool
}

// Add finds what an account has, and keeps it: with the main calendar and address book on, and the others for someone to choose.
func (o *Organiser) Add(ctx context.Context, n New) (string, error) {
	n.Address = strings.TrimSpace(n.Address)
	user := strings.TrimSpace(n.User)
	if user == "" {
		user = n.Address
	}
	if user == "" || n.Password == "" {
		return "", Trouble("It needs an address or a user name, and a password")
	}
	pin := ""
	if n.Homemade {
		pin = "any"
	}
	d := newDav(user, mail.Password(n.Address, n.Password), pin)
	defer d.close()
	a := Account{ID: hash(n.Psion + n.Address + user + n.Server + time.Now().String())[:12], Psion: n.Psion, Name: n.Address, User: user, Password: d.password}
	if a.Name == "" {
		a.Name = user
	}
	var worst error
	asked := false
	for _, card := range []bool{false, true} {
		for _, at := range where(n.Address, n.Server, card) {
			asked = true
			l, err := d.find(ctx, at, card)
			if ctx.Err() != nil {
				return "", ctx.Err()
			}
			if err != nil {
				u, _ := url.Parse(at)
				if e := plainly(err, u.Hostname()); worst == nil || errors.Is(err, errPassword) || errors.Is(worst, errGone) {
					worst = e
				}
				if errors.Is(err, errPassword) {
					break
				}
				continue
			}
			if len(l) > 0 {
				a.Collections = append(a.Collections, l...)
				break
			}
		}
	}
	if !asked {
		return "", Trouble("That isn't an address that it can look for. Put the server's in")
	}
	if len(a.Collections) == 0 {
		if worst == nil || errors.Is(worst, errGone) {
			worst = Trouble("There were no calendars or address books there. If it has an address for CalDAV or CardDAV, put that in")
		}
		return "", worst
	}
	if n.Homemade {
		a.Pin = d.seen
	}
	o.mu.Lock()
	defer o.mu.Unlock()
	p := o.psion(n.Psion)
	for _, x := range o.set.Accounts {
		if x.Psion == n.Psion {
			for _, c := range x.Collections {
				for _, y := range a.Collections {
					if c.URL == y.URL {
						return "", Trouble("The Psion has that already")
					}
				}
			}
		}
	}
	for _, card := range []bool{false, true} { // the first that can be changed
		to := &p.Entries
		if card {
			to = &p.Contacts
		}
		for i := range a.Collections {
			if c := &a.Collections[i]; c.Card == card && !c.ReadOnly {
				if c.On = true; *to == "" {
					*to = c.URL
				}
				break
			}
		}
	}
	o.set.Accounts = append(o.set.Accounts, a)
	return a.Name, o.save()
}

// Choose has which of an account's are kept the same.
func (o *Organiser) Choose(id, address string, on bool) error {
	o.mu.Lock()
	defer o.mu.Unlock()
	for i := range o.set.Accounts {
		if a := &o.set.Accounts[i]; a.ID == id {
			for k := range a.Collections {
				if c := &a.Collections[k]; c.URL == address {
					c.On = on
					o.settle(a.Psion)
					return o.save()
				}
			}
		}
	}
	return Trouble("That isn't there any more")
}

// settle makes sure that new things have somewhere to go.
func (o *Organiser) settle(psion string) {
	p := o.psion(psion)
	for _, card := range []bool{false, true} {
		to := &p.Entries
		if card {
			to = &p.Contacts
		}
		first, fine := "", false
		for _, a := range o.set.Accounts {
			for _, c := range a.Collections {
				if a.Psion == psion && c.Card == card && c.On && !c.ReadOnly {
					if first == "" {
						first = c.URL
					}
					fine = fine || c.URL == *to
				}
			}
		}
		if !fine {
			*to = first
		}
	}
}

// Into chooses where new things go.
func (o *Organiser) Into(psion, address string, card bool) error {
	o.mu.Lock()
	defer o.mu.Unlock()
	if card {
		o.psion(psion).Contacts = address
	} else {
		o.psion(psion).Entries = address
	}
	o.settle(psion)
	return o.save()
}

func (o *Organiser) Remove(id string) error {
	o.mu.Lock()
	defer o.mu.Unlock()
	l := o.set.Accounts[:0]
	for _, a := range o.set.Accounts {
		if a.ID != id {
			l = append(l, a)
			continue
		}
		defer o.settle(a.Psion)
	}
	o.set.Accounts = l
	return o.save()
}

// Forget is for a Psion that's been removed.
func (o *Organiser) Forget(psion string) {
	o.mu.Lock()
	defer o.mu.Unlock()
	l := o.set.Accounts[:0]
	for _, a := range o.set.Accounts {
		if a.Psion != psion {
			l = append(l, a)
		}
	}
	o.set.Accounts = l
	delete(o.set.Psions, psion)
	o.save()
	os.Remove(o.path("diary-" + psion))
	os.Remove(o.path("contacts-" + psion))
}

// Run makes a Psion's the same as its calendars and address books. sure: a person's said that a lot of deleting is all right.
func (o *Organiser) Run(ctx context.Context, psion string, d Device, sure bool) (r *Report, err error) {
	o.busy.Lock()
	defer o.busy.Unlock()
	o.mu.Lock()
	h, accounts, p := o.home(), []Account{}, *o.psion(psion)
	for _, a := range o.set.Accounts {
		if a.Psion == psion {
			a.Collections = append([]Collection{}, a.Collections...)
			accounts = append(accounts, a)
		}
	}
	o.mu.Unlock()
	r = &Report{}
	defer func() {
		o.mu.Lock()
		q := o.psion(psion)
		q.Last, q.Said, q.Ask, q.Trouble = time.Now(), r.Notes, r.Ask, ""
		if err != nil {
			q.Trouble = err.Error()
		}
		o.save()
		o.mu.Unlock()
		o.Changed()
	}()
	any := false
	for _, s := range []side{diarySide, cardSide} {
		var places []*place
		var fresh *place
		var davs []*dav
		for _, a := range accounts {
			var v *dav
			for _, c := range a.Collections {
				if c.Card != s.card || !c.On {
					continue
				}
				if v == nil {
					v = newDav(a.User, a.Password, a.Pin)
					davs = append(davs, v)
				}
				u, _ := url.Parse(c.URL)
				x := &place{Collection: c, d: v, host: u.Hostname()}
				places = append(places, x)
				if c.URL == p.Entries && !s.card || c.URL == p.Contacts && s.card {
					fresh = x
				}
			}
		}
		m := &memory{}
		file := o.path(map[bool]string{false: "diary-", true: "contacts-"}[s.card] + psion)
		b, _ := os.ReadFile(file)
		json.Unmarshal(b, m)
		if m.Items == nil {
			m.Items = map[string]*item{}
		}
		if len(places) == 0 { // what came from anywhere that was here before isn't looked after now
			for _, i := range m.Items {
				i.Off = true
			}
			if len(m.Items) > 0 {
				b, _ := json.Marshal(m)
				write(file, b)
			}
			continue
		}
		any = true
		x := &run{h: h, s: s, m: m, r: r, sure: sure, fresh: fresh, save: func() {
			b, _ := json.Marshal(m)
			write(file, b)
		}}
		e := x.both(ctx, d, places)
		for _, v := range davs {
			v.close()
		}
		if e != nil && err == nil {
			err = e
		}
		if ctx.Err() != nil {
			break
		}
	}
	if !any && err == nil {
		err = Trouble("There are no calendars or address books to keep the same yet")
	}
	return r, err
}
