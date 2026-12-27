// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"net/url"
	"os"
	"reflect"
	"sort"
	"strings"
	"time"
)

// Device is the Psion's card.
type Device interface {
	Read(ctx context.Context, folder, name string) (text string, there bool, err error)
	Write(ctx context.Context, folder, name, text string) error
}

// Report is what came of it.
type Report struct {
	Here, There int      // changes made on the Psion, and in the calendars and address books
	Notes       []string // what a person should know about
	Ask         string   // it's stopped to ask whether this is all right
}

func (r *Report) note(f string, a ...any) {
	s := fmt.Sprintf(f, a...)
	for _, n := range r.Notes {
		if n == s {
			return
		}
	}
	r.Notes = append(r.Notes, s)
}

// item is something that's in both places, as it was when they last agreed.
type item struct {
	In    string   `json:"in"`   // the collection's address
	At    string   `json:"at"`   // its own
	Etag  string   `json:"etag"` // of raw
	Raw   string   `json:"raw"`
	Look  *Look    `json:"look,omitempty"`  // an entry, as the Psion has it
	Lines []string `json:"lines,omitempty"` // or a card
	Off   bool     `json:"off,omitempty"`   // it's from somewhere that hasn't been kept the same lately
}

// memory is what's remembered between times, for one Psion's diary or its contacts.
type memory struct {
	Items   map[string]*item  `json:"items"`   // by ID
	Skipped map[string]string `json:"skipped"` // what's not worth having: its etag, by its address
}

const (
	since     = 60 // days: older than that isn't put on a Psion
	mostDiary = 900 << 10
	mostCards = 480 << 10 // Pocket won't change a bigger one
)

// side is what's different about a diary and an address book.
type side struct {
	card         bool
	folder, file string
	most         int
	what         string // "entries"
}

var diarySide = side{false, "DIARY", "DIARY.ICS", mostDiary, "diary"}
var cardSide = side{true, "CONTACTS", "CONTACTS.VCF", mostCards, "contacts"}

// psions is what's in the Psion's file.
type psions struct {
	all   *part    // the diary, all of it
	ids   []string // in order
	set   map[string][]*part
	look  map[string]Look
	lines map[string][]string
	fresh map[string]bool // cards that had no ID, and now have
}

func (h home) readPsion(s side, text string) (*psions, error) {
	p := &psions{set: map[string][]*part{}, look: map[string]Look{}, lines: map[string][]string{}, fresh: map[string]bool{}}
	if s.card {
		if strings.Contains(strings.ToUpper(text), "VERSION:2.1") {
			text = modern(text)
		}
		l := cards(parse(text))
		if len(l) == 0 && strings.TrimSpace(text) != "" {
			return nil, Trouble("CONTACTS.VCF on the Psion isn't an address book")
		}
		seen := map[string]int{}
		for i, c := range l {
			id := strings.TrimSpace(c.get("UID"))
			if id == "" || p.set[id] != nil {
				c.drop("UID")
				k := called(c)
				seen[k]++
				id = fmt.Sprintf("%s-%d", hash(fmt.Sprint(k, "\n", seen[k], strings.Join(raws(c), "\n")))[:24], i) + "@kilobyte-pocket"
				c.lines = append(c.lines, newLine("UID", "", id))
				p.fresh[id] = true
			}
			p.ids = append(p.ids, id)
			p.set[id], p.lines[id] = []*part{c}, raws(c)
		}
		return p, nil
	}
	for _, x := range parse(text) {
		if x.name == "VCALENDAR" {
			if p.all == nil {
				p.all = x
			} else { // someone's put two together
				p.all.parts = append(p.all.parts, x.parts...)
			}
		}
	}
	if p.all == nil {
		if strings.TrimSpace(text) != "" {
			return nil, Trouble("DIARY.ICS on the Psion isn't a calendar")
		}
		p.all = &part{name: "VCALENDAR", lines: []line{newLine("VERSION", "", "2.0"), newLine("PRODID", "", "-//Kilobyte Pocket//Diary//EN")}}
	}
	for i, e := range p.all.parts {
		if e.name == "VEVENT" && strings.TrimSpace(e.get("UID")) == "" {
			e.drop("UID")
			e.lines = append(e.lines, newLine("UID", "", fmt.Sprintf("%s-%d@kilobyte-pocket", hash(e.String())[:24], i)))
		}
	}
	ids, m := sets(p.all)
	for _, id := range ids {
		if k, ok := h.look(m[id], p.all); ok { // (what makes no sense is left as it is)
			p.ids, p.set[id], p.look[id] = append(p.ids, id), m[id], k
		}
	}
	return p, nil
}

func hash(s string) string { b := sha256.Sum256([]byte(s)); return hex.EncodeToString(b[:]) }

// write is the file again. new replaces what there is with the same ID, or takes it away if it's nil.
func (p *psions) write(s side, changed map[string][]*part) string {
	var b strings.Builder
	done := map[string]bool{}
	if s.card {
		for _, id := range p.ids {
			set, new := changed[id]
			if !new {
				set = p.set[id]
			}
			done[id] = true
			for _, c := range set {
				c.write(&b)
			}
		}
	} else {
		out := &part{name: p.all.name, lines: p.all.lines}
		for _, e := range p.all.parts {
			if e.name != "VEVENT" {
				out.parts = append(out.parts, e)
				continue
			}
			id := e.get("UID")
			set, new := changed[id]
			if !new {
				out.parts = append(out.parts, e)
			} else if !done[id] {
				out.parts = append(out.parts, set...)
			}
			done[id] = true
		}
		p.all = out
	}
	var more []string
	for id := range changed {
		if !done[id] {
			more = append(more, id)
		}
	}
	sort.Strings(more)
	for _, id := range more {
		if s.card {
			for _, c := range changed[id] {
				c.write(&b)
			}
		} else {
			p.all.parts = append(p.all.parts, changed[id]...)
		}
	}
	if !s.card {
		return p.all.String()
	}
	return b.String()
}

// there is one thing in a calendar or an address book, ready to look at.
type there struct {
	c    *place
	at   string
	t    thing
	all  *part // the calendar, or the card
	set  []*part
	id   string
	give []*part // what the Psion would have
}

// place is a collection that's being kept the same.
type place struct {
	Collection
	d     *dav
	host  string
	etags map[string]string
}

// understand has nil if it isn't anything that a Psion could use.
func (h home) understand(s side, c *place, at string, t thing, old time.Time) *there {
	x := &there{c: c, at: at, t: t}
	if s.card {
		l := cards(parse(t.text))
		if len(l) == 0 || group(l[0]) {
			return nil
		}
		x.all, x.set = l[0], l[:1]
		if x.id = strings.TrimSpace(x.all.get("UID")); x.id == "" {
			x.id = hash(at)[:32] + "@pocket-link"
		}
		x.give = []*part{cardForPsion(x.all, x.id)}
		return x
	}
	for _, p := range parse(t.text) {
		if p.name == "VCALENDAR" {
			x.all = p
			break
		}
	}
	if x.all == nil {
		return nil
	}
	ids, m := sets(x.all)
	if len(ids) == 0 || ids[0] == "" {
		return nil
	}
	x.id, x.set = ids[0], m[ids[0]]
	if x.give = h.forPsion(x.set, x.all); x.give == nil || !old.IsZero() && !h.lately(x.set, x.all, old) {
		return nil
	}
	return x
}

// agree is what to remember of something that the Psion's been given.
func (h home) agree(s side, x *there) *item {
	i := &item{In: x.c.URL, At: x.at, Etag: x.t.etag, Raw: x.t.text}
	if s.card {
		i.Lines = raws(x.give[0])
	} else if k, ok := h.look(x.give, nil); ok {
		i.Look = &k
	}
	return i
}

func name(s side, set []*part) string {
	if len(set) == 0 {
		return "something"
	}
	t := called(set[0])
	if !s.card {
		t = unescape(set[0].get("SUMMARY"))
	}
	if t = short(t); t == "" {
		t = "something without a name"
	}
	return "\u201c" + t + "\u201d"
}

type run struct {
	h     home
	s     side
	m     *memory
	save  func()
	r     *Report
	p     *psions
	to    map[string][]*part // for the Psion: nil takes it away
	then  []func()           // what's to be remembered once the Psion has them
	sure  bool
	fresh *place // where new ones go
}

// both makes a diary and calendars the same, or contacts and address books.
func (r *run) both(ctx context.Context, d Device, places []*place) error {
	s, h := r.s, r.h
	text, _, err := d.Read(ctx, s.folder, s.file)
	if err != nil {
		return err
	}
	if r.p, err = h.readPsion(s, text); err != nil {
		return err
	}
	r.to = map[string][]*part{}

	// What's changed there. Nothing's changed anywhere until all of this is known.
	at := map[string]*place{}  // whose each address is
	new := map[string]*there{} // by ID
	known := map[string]bool{} // the addresses of what we have
	urls := map[string]*place{}
	for _, c := range places {
		urls[c.URL] = c
	}
	for id, i := range r.m.Items {
		if urls[i.In] == nil {
			i.Off = true
		} else if i.Off { // it's back: what was deleted in the meantime wasn't meant for there
			delete(r.m.Items, id)
		} else {
			known[i.At] = true
		}
	}
	old := time.Now().AddDate(0, 0, -since)
	skipped := map[string]string{}
	for _, c := range places {
		if c.etags, err = c.d.etags(ctx, c.Collection); err != nil {
			return plainly(err, c.host)
		}
		var want []string
		have := map[string]string{}
		for _, i := range r.m.Items {
			if i.In == c.URL {
				have[i.At] = i.Etag
			}
		}
		for u, e := range c.etags {
			at[u] = c
			if r.m.Skipped[u] == e {
				skipped[u] = e
			} else if have[u] != e {
				want = append(want, u)
			}
		}
		sort.Strings(want)
		got := map[string]thing{}
		if err = c.d.get(ctx, c.Collection, want, got); err != nil {
			return plainly(err, c.host)
		}
		for u, t := range got {
			if t.etag == "" {
				t.etag = c.etags[u]
			}
			limit := old
			if known[u] {
				limit = time.Time{}
			}
			x := h.understand(s, c, u, t, limit)
			if x == nil {
				skipped[u] = t.etag
				if !known[u] {
					continue
				}
				delete(c.etags, u) // as good as gone: it's been cancelled, say
				continue
			}
			if o := new[x.id]; o != nil && o.at != u { // the same thing in two calendars
				if i := r.m.Items[x.id]; i == nil || i.At != u {
					skipped[u] = t.etag
					continue
				}
				skipped[o.at] = o.t.etag
			} else if i := r.m.Items[x.id]; i != nil && i.At != u && c.etags[i.At] != "" {
				skipped[u] = t.etag
				continue
			}
			new[x.id] = x
		}
	}

	// A lot of deleting may be a card that's been swapped, or a calendar that's been taken away.
	if !r.sure {
		here, away, all := 0, 0, 0
		for id, i := range r.m.Items {
			c := urls[i.In]
			if c == nil {
				continue
			}
			all++
			if r.p.set[id] == nil {
				here++
			}
			if c.etags[i.At] == "" && new[id] == nil {
				away++
			}
		}
		if here > 5 && here*4 > all {
			r.r.Ask = fmt.Sprintf("%d of the %d things in the %s that came from here aren't on the Psion now. Delete them from the calendars and address books too?", here, all, s.what)
			return nil
		}
		if away > 5 && away*4 > all {
			r.r.Ask = fmt.Sprintf("%d of the %d things in the %s have gone from the calendars and address books. Take them off the Psion too?", away, all, s.what)
			return nil
		}
	}

	// The first time that they meet, some may be in both.
	r.introduce(new)

	var ids []string
	for id := range r.m.Items {
		ids = append(ids, id)
	}
	for _, id := range r.p.ids {
		if r.m.Items[id] == nil {
			ids = append(ids, id)
		}
	}
	for id := range new {
		if r.m.Items[id] == nil && r.p.set[id] == nil {
			ids = append(ids, id)
		}
	}
	sort.Strings(ids)
	for _, id := range ids {
		if ctx.Err() != nil {
			break
		}
		if err = r.one(ctx, id, new[id], urls); err != nil {
			break // what's been done has been done, and the Psion should know of it
		}
	}
	r.m.Skipped = skipped
	if len(r.to) > 0 || len(r.p.fresh) > 0 && len(r.then) > 0 {
		out := r.p.write(s, r.to)
		if len(out) > s.most {
			return Trouble(fmt.Sprintf("There's too much for the Psion's %s: %d KB, and it can have %d. Choose fewer calendars or address books", s.what, len(out)>>10, s.most>>10))
		}
		if e := d.Write(context.WithoutCancel(ctx), s.folder, s.file, out); e != nil {
			r.save()
			return e
		}
	}
	for _, f := range r.then {
		f()
	}
	r.save()
	return err
}

// introduce finds what's in both already, though they've never met, and gives the Psion's the other's ID.
func (r *run) introduce(new map[string]*there) {
	key := func(k Look) string { return strings.ToLower(k.Text) + "\n" + k.Start + "\n" + k.Rule }
	byKey := map[string]*there{}
	byName := map[string][]*there{}
	for _, x := range new {
		if r.m.Items[x.id] != nil || r.p.set[x.id] != nil {
			continue
		}
		if r.s.card {
			n := strings.ToLower(called(x.all))
			byName[n] = append(byName[n], x)
		} else if k, ok := r.h.look(x.give, nil); ok {
			byKey[key(k)] = x
		}
	}
	for n, id := range r.p.ids {
		if r.m.Items[id] != nil || new[id] != nil {
			continue
		}
		var x *there
		if r.s.card {
			for _, y := range byName[strings.ToLower(called(r.p.set[id][0]))] {
				if y != nil && r.p.set[y.id] == nil && samePerson(y.all, r.p.set[id][0]) {
					x = y
					break
				}
			}
		} else {
			k := key(r.p.look[id])
			x = byKey[k]
			delete(byKey, k)
		}
		if x == nil {
			continue
		}
		set := r.p.set[id]
		for _, e := range set {
			e.set(newLine("UID", "", x.id))
		}
		delete(r.p.set, id)
		r.p.ids[n], r.p.set[x.id] = x.id, set
		r.p.look[x.id], r.p.lines[x.id] = r.p.look[id], r.p.lines[id]
	}
}

func (r *run) give(x *there) {
	r.to[x.id] = x.give
	r.r.Here++
	i := r.h.agree(r.s, x)
	r.then = append(r.then, func() { r.m.Items[x.id] = i })
}

func (r *run) take(id string) {
	r.to[id] = nil
	r.r.Here++
	r.then = append(r.then, func() { delete(r.m.Items, id) })
}

// one does whatever there is to do about one thing. x is how it is there, if that's new or it's changed.
func (r *run) one(ctx context.Context, id string, x *there, urls map[string]*place) error {
	i, set := r.m.Items[id], r.p.set[id]
	var c *place
	if i != nil {
		if c = urls[i.In]; c == nil && x == nil { // from somewhere that isn't being kept the same any more: it stays as it is
			return nil
		}
		if c == nil {
			i = nil
		}
	}
	if i == nil {
		switch {
		case x == nil && set != nil:
			return r.add(ctx, id, set)
		case x != nil && set == nil:
			r.give(x)
		case x != nil: // it's in both, and they've only now met
			return r.meet(ctx, x, set)
		}
		return nil
	}
	gone := c.etags[i.At] == "" && x == nil
	changed := set != nil && !r.same(i, id)
	switch {
	case set == nil && gone:
		delete(r.m.Items, id)
	case set == nil && x != nil: // deleted here, and changed there: that's one to keep
		r.give(x)
		r.r.note("%s had been deleted from the Psion, but it's been changed since, so it's back", name(r.s, x.set))
	case set == nil:
		return r.remove(ctx, c, id, i)
	case gone && !changed:
		r.take(id)
	case gone: // deleted there, and changed here
		delete(r.m.Items, id)
		r.r.note("%s had been deleted, but it's been changed on the Psion since, so it's back", name(r.s, set))
		return r.add(ctx, id, set)
	case x == nil && !changed:
	case !changed:
		if r.same(r.h.agree(r.s, x), id) { // nothing that a Psion can see
			n := r.h.agree(r.s, x)
			r.then = append(r.then, func() { r.m.Items[id] = n })
			return nil
		}
		r.give(x)
	default:
		return r.merge(ctx, c, id, i, x, set)
	}
	return nil
}

func (r *run) same(i *item, id string) bool {
	if r.s.card {
		return equal(i.Lines, r.p.lines[id])
	}
	return i.Look != nil && *i.Look == r.p.look[id]
}

// file is where something new goes, in a collection.
func file(c *place, id string, card bool) string {
	ok := true
	for _, x := range id {
		ok = ok && (x >= 'a' && x <= 'z' || x >= 'A' && x <= 'Z' || x >= '0' && x <= '9' || x == '-' || x == '_' || x == '.' || x == '@')
	}
	if !ok || len(id) > 100 || strings.HasPrefix(id, ".") {
		id = hash(id)[:40]
	}
	return c.URL + url.PathEscape(id) + map[bool]string{false: ".ics", true: ".vcf"}[card]
}

// add puts something that's new on the Psion in the calendar or the address book.
func (r *run) add(ctx context.Context, id string, set []*part) error {
	c := r.fresh
	if c == nil {
		r.r.note("There's nowhere to put new %s: choose which one they go in", map[bool]string{true: "contacts", false: "entries"}[r.s.card])
		return nil
	}
	var text string
	if r.s.card {
		if called(set[0]) == "" {
			return nil
		}
		p := set[0].copy()
		if p.get("VERSION") == "" {
			p.lines = append([]line{newLine("VERSION", "", "3.0")}, p.lines...)
		}
		if p.get("N") == "" { // it has to have one
			n := called(p)
			k := strings.LastIndexByte(n, ' ')
			p.lines = append(p.lines, newLine("N", "", escape(n[k+1:])+";"+escape(strings.TrimSpace(n[:max(k, 0)]))+";;;"))
		}
		if p.get("FN") == "" {
			p.lines = append(p.lines, newLine("FN", "", escape(called(p))))
		}
		text = p.String()
	} else {
		text = r.h.fromPsion(set, r.p.all).String()
	}
	at := file(c, id, r.s.card)
	t, err := c.d.put(ctx, at, "", text, r.s.card)
	if err == errChanged {
		if c.etags[at] != "" && r.to[id] == nil { // something that isn't being kept the same, too old perhaps, has its name
			if err := r.copy(ctx, id, set); err != nil {
				return err
			}
			r.to[id] = nil
		}
		return nil // or it's from a time that was cut short, and next time will see to it
	}
	if err == errReadOnly {
		r.r.note("%s can't be added to, so what's new on the Psion is only there", c.Name)
		r.fresh = nil
		return nil
	}
	if err != nil {
		if _, ok := err.(Trouble); ok && err != errPassword { // it didn't like that one: the others may be all right
			r.r.note("%s wasn't added: %s", name(r.s, set), err)
			return nil
		}
		return plainly(err, c.host)
	}
	r.r.There++
	r.remember(c, id, at, t)
	return nil
}

// remember is for when the Psion's has gone there: they agree, as it is on the Psion.
func (r *run) remember(c *place, id, at string, t thing) {
	i := &item{In: c.URL, At: at, Etag: t.etag, Raw: t.text}
	if r.s.card {
		i.Lines = r.p.lines[id]
	} else {
		k := r.p.look[id]
		i.Look = &k
	}
	if r.p.fresh[id] { // the Psion doesn't know its ID yet
		r.then = append(r.then, func() { r.m.Items[id] = i })
		return
	}
	r.m.Items[id] = i
	r.save()
}

func (r *run) remove(ctx context.Context, c *place, id string, i *item) error {
	x := r.h.understand(r.s, c, i.At, thing{i.Etag, i.Raw}, time.Time{})
	back := func(why string) {
		if x != nil {
			r.give(x)
			r.r.note(why, name(r.s, x.set), c.Name)
		}
	}
	if c.ReadOnly {
		back("%s is back on the Psion, as %s can't be changed")
		return nil
	}
	if x != nil && !r.s.card && invited(x.set) {
		back("%s is back on the Psion: it has other people in it, so it has to be deleted from %s itself")
		return nil
	}
	switch err := c.d.remove(ctx, i.At, i.Etag); err {
	case nil:
		delete(r.m.Items, id)
		r.r.There++
		r.save()
	case errReadOnly:
		back("%s is back on the Psion, as %s can't be changed")
	case errChanged: // next time
	default:
		return plainly(err, c.host)
	}
	return nil
}

// merge sends what's been changed on the Psion, when it may have been changed there too: x isn't nil if it has.
func (r *run) merge(ctx context.Context, c *place, id string, i *item, x *there, set []*part) error {
	both := x != nil
	if x == nil {
		if x = r.h.understand(r.s, c, i.At, thing{i.Etag, i.Raw}, time.Time{}); x == nil {
			return nil
		}
	}
	if c.ReadOnly || !r.s.card && invited(x.set) {
		r.give(x)
		if c.ReadOnly {
			r.r.note("%s is as it was on the Psion, as %s can't be changed", name(r.s, x.set), c.Name)
		} else {
			r.r.note("%s is as it was on the Psion: it has other people in it, so it has to be changed in %s itself", name(r.s, x.set), c.Name)
		}
		return nil
	}
	copied := false
	if r.s.card {
		if changeCard(x.all, i.Lines, r.p.lines[id]) {
			r.r.note("%s had been changed in both places. What was in %s has stayed", name(r.s, x.set), c.Name)
		}
	} else {
		was, now := *i.Look, r.p.look[id]
		if both {
			its, _ := r.h.look(x.give, nil)
			if copied = clash(was, now, its); copied { // both, then: the Psion's becomes one of its own
				if err := r.copy(ctx, id, set); err != nil {
					return err
				}
				r.give(x)
				r.r.note("%s had been changed in both places, so there are two of it now: delete the one that's wrong", name(r.s, x.set))
				return nil
			}
			// Only what the Psion changed, on top of what it is there now.
			was, now = its, only(was, now, its)
		}
		if was != now {
			r.h.change(x.all, x.set, was, now)
		}
	}
	t, err := c.d.put(ctx, x.at, x.t.etag, x.wrapped(r.s), r.s.card)
	switch {
	case err == errChanged:
		return nil
	case err == errReadOnly:
		if y := r.h.understand(r.s, c, x.at, thing{i.Etag, i.Raw}, time.Time{}); y != nil {
			r.give(y)
		}
		r.r.note("%s is as it was on the Psion, as %s can't be changed", name(r.s, x.set), c.Name)
		return nil
	case err != nil:
		if _, ok := err.(Trouble); ok && err != errPassword {
			r.r.note("%s wasn't changed: %s", name(r.s, set), err)
			return nil
		}
		return plainly(err, c.host)
	}
	r.r.There++
	if y := r.h.understand(r.s, c, x.at, t, time.Time{}); y != nil {
		if n := r.h.agree(r.s, y); !r.same(n, id) { // it has some of theirs now as well
			r.give(y)
			return nil
		}
	}
	r.remember(c, id, x.at, t)
	return nil
}

func (x *there) wrapped(s side) string { return x.all.String() }

// copy is another of something on the Psion, with an ID of its own.
func (r *run) copy(ctx context.Context, id string, set []*part) error {
	new := id + "-" + hash(fmt.Sprint(r.p.look[id], r.p.lines[id]))[:8]
	e := set[0].copy()
	e.set(newLine("UID", "", new))
	r.to[new] = []*part{e}
	k := r.p.look[id]
	k.Moved = ""
	r.p.look[new], r.p.lines[new] = k, r.p.lines[id]
	r.p.fresh[new] = true
	return r.add(ctx, new, []*part{e})
}

// fields goes through the things that can be changed.
func fields(k *Look) []*string {
	return []*string{&k.Text, &k.Start, &k.End, &k.Rule, &k.Except, &k.Alarm, &k.Moved}
}

// clash says whether both have changed the same thing, and not to the same.
func clash(was, a, b Look) bool {
	x, y, z := fields(&was), fields(&a), fields(&b)
	time := func(p []*string) string { return *p[1] + *p[2] }
	if time(x) != time(y) && time(x) != time(z) && time(y) != time(z) { // the start and the end go together
		return true
	}
	for i := range x {
		if i != 1 && i != 2 && *x[i] != *y[i] && *x[i] != *z[i] && *y[i] != *z[i] {
			return true
		}
	}
	return false
}

// only is its, with what's changed from was to now.
func only(was, now, its Look) Look {
	x, y, z := fields(&was), fields(&now), fields(&its)
	if *x[1] != *y[1] || *x[2] != *y[2] {
		*z[1], *z[2] = *y[1], *y[2]
	}
	for i := range x {
		if i != 1 && i != 2 && *x[i] != *y[i] {
			*z[i] = *y[i]
		}
	}
	return its
}

// meet is for something with the same ID, or that comes to the same thing, that's in both the first time.
func (r *run) meet(ctx context.Context, x *there, set []*part) error {
	// Having the same ID doesn't make them the same thing: a Psion whose clock's been set back can use one again.
	other := false
	if r.s.card {
		other = !strings.EqualFold(called(x.all), called(set[0]))
	} else if k, ok := r.h.look(x.give, nil); ok {
		p := r.p.look[x.id]
		other = k.Text != p.Text || k.Start != p.Start || k.Rule != p.Rule
	}
	if other {
		if err := r.copy(ctx, x.id, set); err != nil {
			return err
		}
		r.give(x)
		r.r.note("%s on the Psion and %s online seemed to be the same thing, but aren't, so there are both now", name(r.s, set), name(r.s, x.set))
		return nil
	}
	if r.s.card {
		if !x.c.ReadOnly && addFrom(x.all, set[0]) {
			t, err := x.c.d.put(ctx, x.at, x.t.etag, x.all.String(), true)
			if err == nil {
				r.r.There++
				if y := r.h.understand(r.s, x.c, x.at, t, time.Time{}); y != nil {
					x = y
				}
			} else if _, ok := err.(Trouble); !ok || err == errPassword {
				return plainly(err, x.c.host)
			} else {
				return nil
			}
		}
		if n := r.h.agree(r.s, x); equal(n.Lines, r.p.lines[x.id]) {
			r.then = append(r.then, func() { r.m.Items[x.id] = n })
			return nil
		}
	} else if n := r.h.agree(r.s, x); reflect.DeepEqual(*n.Look, r.p.look[x.id]) {
		r.then = append(r.then, func() { r.m.Items[x.id] = n })
		r.to[x.id] = set // its ID may have changed
		return nil
	}
	if !r.s.card {
		r.r.note("%s was different on the Psion, and is now as it is online", name(r.s, x.set))
	}
	r.give(x)
	return nil
}

func write(path string, b []byte) error {
	if err := os.WriteFile(path+".new", b, 0o600); err != nil {
		return err
	}
	return os.Rename(path+".new", path)
}
