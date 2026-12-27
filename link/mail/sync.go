// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"context"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"log"
	"math"
	"net/mail"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"kilobyte.uk/pocketlink/web"
)

type add = func(kind byte, b []byte)

// Mail is the accounts, and what each Psion's in the middle of sending.
type Mail struct {
	path string
	mu   sync.Mutex
	all  struct {
		Accounts []*Account  `json:"accounts"`
		Went     [][2]string `json:"went"` // what's been sent lately, so that it can't go twice
	}
	blobs map[string]map[string][]byte // by Psion, and then by name
	busy  map[string]*sync.Mutex
}

func Open(folder string) *Mail {
	m := &Mail{path: filepath.Join(folder, "mail.json"), blobs: map[string]map[string][]byte{}, busy: map[string]*sync.Mutex{}}
	if b, err := os.ReadFile(m.path); err == nil {
		json.Unmarshal(b, &m.all)
	}
	return m
}

func (m *Mail) save() {
	b, _ := json.MarshalIndent(m.all, "", " ")
	if os.WriteFile(m.path+".new", b, 0o600) == nil {
		os.Rename(m.path+".new", m.path)
	}
}

// Accounts are all of them, or one Psion's. They're copies.
func (m *Mail) Accounts(psion string) []Account {
	m.mu.Lock()
	defer m.mu.Unlock()
	l := []Account{}
	for _, a := range m.all.Accounts {
		if psion == "" || a.Psion == psion || a.Psion == "*" {
			l = append(l, *a)
		}
	}
	return l
}

func (m *Mail) account(psion, id string) (*Account, error) {
	for _, a := range m.Accounts(psion) {
		if a.ID == id {
			return &a, nil
		}
	}
	return nil, Trouble("That account isn't on the computer any more")
}

// Add keeps a new one, in place of any for the same address.
func (m *Mail) Add(a *Account) {
	m.mu.Lock()
	defer m.mu.Unlock()
	var l []*Account
	for _, x := range m.all.Accounts {
		if !strings.EqualFold(x.Address, a.Address) || x.Psion != a.Psion {
			l = append(l, x)
		}
	}
	m.all.Accounts = append(l, a)
	m.save()
}

// Change is for one of them, or removes it if f says so.
func (m *Mail) Change(id string, f func(*Account) (keep bool)) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	for i, a := range m.all.Accounts {
		if a.ID == id {
			if !f(a) {
				m.all.Accounts = append(m.all.Accounts[:i], m.all.Accounts[i+1:]...)
			}
			m.save()
			return nil
		}
	}
	return Trouble("That account isn't here any more")
}

// Forget is for a Psion that's been removed.
func (m *Mail) Forget(psion string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	var l []*Account
	for _, a := range m.all.Accounts {
		if a.Psion != psion {
			l = append(l, a)
		}
	}
	m.all.Accounts = l
	delete(m.blobs, psion)
	m.save()
}

const lost = Trouble("That got lost on the way. Try again")

func (m *Mail) upload(psion, name string, at int, b []byte) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	l := m.blobs[psion]
	if l == nil {
		l = map[string][]byte{}
		m.blobs[psion] = l
	}
	if at == 0 {
		l[name] = []byte{}
	}
	if x, ok := l[name]; !ok || at < 0 || at > len(x) {
		return lost
	}
	n := len(b)
	for _, x := range l {
		n += len(x)
	}
	if n > 4<<20 || len(l) > 60 {
		delete(m.blobs, psion)
		return Trouble("That's too much to send at once")
	}
	l[name] = append(l[name][:at:at], b...)
	return nil
}

func (m *Mail) blob(psion, name string) ([]byte, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	b, ok := m.blobs[psion][name]
	if !ok {
		return nil, lost
	}
	return b, nil
}

func zeros(l ...string) []byte { return []byte(strings.Join(l, "\x00") + "\x00") }

func (m *Mail) say(psion string, add add) {
	for _, a := range m.Accounts(psion) {
		add('A', zeros(a.ID, a.Address, a.Name, a.Sign))
	}
}

// Answer does what a Psion has asked for: what's the first line, and more what came after it.
func (m *Mail) Answer(ctx context.Context, psion, what string, more []byte, add add) error {
	p := strings.Split(what, " ")
	num := func(i int) int { n, _ := strconv.Atoi(p[i]); return n }
	switch {
	case p[0] == "MU" && len(p) == 3:
		if err := m.upload(psion, p[1], num(2), more); err != nil {
			return err
		}
	case p[0] == "ML":
		m.say(psion, add)
	case p[0] == "MS" && len(p) == 3:
		m.mu.Lock()
		l := m.busy[psion]
		if l == nil {
			l = &sync.Mutex{}
			m.busy[psion] = l
		}
		m.mu.Unlock()
		l.Lock()
		defer l.Unlock()
		// How much its clock differs from ours, to a quarter of an hour, so that what it shows is its own time.
		offset := math.Round((float64(num(2))-float64(time.Now().Unix()))/900) * 900
		if math.Abs(offset) >= 90000 {
			offset = 0
		}
		w := &work{m: m, ctx: ctx, add: add, offset: int64(offset)}
		if err := w.sync(psion, p[1]); err != nil {
			return err
		}
	case p[0] == "MF" && len(p) == 2:
		a, err := m.account(psion, p[1])
		if err != nil {
			return err
		}
		i, err := signIn(a)
		if err != nil {
			return Trouble(Plainly(err, a.IMAP.Host))
		}
		defer i.logout()
		l, err := i.folders()
		if err != nil {
			return Trouble(Plainly(err, a.IMAP.Host))
		}
		var n []string
		for _, f := range l {
			if clean(f.name) == f.name {
				n = append(n, f.name)
			}
		}
		add('L', []byte(web.Short(strings.Join(n, "\n"), 20000)))
	case (p[0] == "MG" || p[0] == "MP") && len(p) == 5:
		a, err := m.account(psion, p[1])
		if err != nil {
			return err
		}
		add('S', []byte("Getting it from the mail server"))
		files, err := one(a, string(more), uint32(num(2)), uint32(num(3)))
		if err != nil {
			return Trouble(Plainly(err, a.IMAP.Host))
		}
		n := num(4)
		if n < 0 || n >= len(files) {
			return Trouble("That isn't there any more")
		}
		f := files[n]
		if p[0] == "MP" {
			g, err := web.NewGrey(f.data)
			if err != nil || g == nil {
				return Trouble("That picture can't be shown")
			}
			b, _ := web.Pack(&web.Got{Title: f.name, URL: "mail:", Pics: []web.Pic{{Alt: f.name, W: g.W, H: g.H}}, Body: "\x01p\x07000"}, 0, 1)
			add('P', web.Deflate(b))
			add('I', g.Message(0))
			break
		}
		if len(f.data) > web.FileMost {
			return Trouble("It's too big for the card")
		}
		web.SendFile(add, web.DOSName(f.name, map[string]bool{}, false), "", f.name, f.data, 0, 1)
	default:
		return Trouble("The computer doesn't understand that")
	}
	add('D', nil)
	return nil
}

// one has what's attached to one message.
func one(a *Account, folder string, valid, uid uint32) ([]attached, error) {
	i, err := signIn(a)
	if err != nil {
		return nil, err
	}
	defer i.logout()
	_, v, err := i.choose(folder, false)
	if err != nil {
		return nil, err
	}
	if v == valid {
		l, err := i.fetch(strconv.FormatUint(uint64(uid), 10), "BODY.PEEK[]")
		if err != nil {
			return nil, err
		}
		for _, f := range l {
			if f.whole {
				return boil(f.raw, true).files, nil
			}
		}
	}
	return nil, Trouble("That message isn't on the mail server any more")
}

// work is one go at everything.
type work struct {
	m      *Mail
	ctx    context.Context
	add    add
	offset int64
}

func (w *work) say(s string) { w.add('S', []byte(web.Short(web.Letters(s), 200))) }

type held struct {
	n      int // what the Psion calls the folder
	folder string
	valid  uint32
	has    map[uint32]bool
}
type change struct {
	folder     string
	valid, uid uint32
	what, to   string
}

// sync sends everything that's waiting to go, and then has everything that's new.
func (w *work) sync(psion, name string) error {
	list, err := w.m.blob(psion, name)
	if err != nil {
		return err
	}
	keep, n := 100, 0
	boxes, changes, out := map[string][]held{}, map[string][]change{}, [][3]string{}
	u32 := func(s string) uint32 { x, _ := strconv.ParseUint(s, 10, 32); return uint32(x) }
	for _, l := range strings.Split(string(list), "\n") {
		p := strings.Split(l, "\t")
		switch {
		case p[0] == "K" && len(p) == 2:
			k, _ := strconv.Atoi(p[1])
			keep = max(10, min(300, k))
		case p[0] == "B" && len(p) == 5:
			boxes[p[1]] = append(boxes[p[1]], held{n, p[2], u32(p[3]), unranges(p[4])})
			n++
		case p[0] == "C" && len(p) == 7:
			changes[p[1]] = append(changes[p[1]], change{p[2], u32(p[3]), u32(p[4]), p[5], p[6]})
		case p[0] == "W" && len(p) == 4:
			out = append(out, [3]string{p[1], p[2], p[3]})
		}
	}
	w.m.say(psion, w.add)
	for _, o := range out {
		w.say("Sending")
		why, err := w.send(psion, o)
		if err != nil {
			w.add('O', append([]byte(o[0]), "\x000"+err.Error()+"\x00"...))
		} else {
			w.add('O', append([]byte(o[0]), "\x001"+why+"\x00"...))
		}
	}
	for _, a := range w.m.Accounts(psion) {
		if w.ctx.Err() != nil {
			return w.ctx.Err()
		}
		if len(boxes[a.ID]) == 0 && len(changes[a.ID]) == 0 {
			continue
		}
		if err := w.account(&a, boxes[a.ID], changes[a.ID], keep); err != nil {
			if w.ctx.Err() != nil {
				return err
			}
			w.add('T', zeros(a.ID, Plainly(err, a.IMAP.Host)))
		}
	}
	w.m.mu.Lock()
	delete(w.m.blobs, psion)
	w.m.mu.Unlock()
	return nil
}

func (w *work) send(psion string, o [3]string) (string, error) {
	a, err := w.m.account(psion, o[1])
	if err != nil {
		return "", err
	}
	this := [2]string{o[0], psion}
	w.m.mu.Lock()
	before := false
	for _, x := range w.m.all.Went {
		before = before || x == this
	}
	w.m.mu.Unlock()
	if before {
		return "", nil
	}
	text, err := w.m.blob(psion, o[2])
	if err != nil {
		return "", err
	}
	l, err := compose(a, string(text), func(n string) ([]byte, error) { return w.m.blob(psion, n) })
	if err != nil {
		return "", err
	}
	why, err := send(a, l)
	if err != nil {
		return "", err
	}
	w.m.mu.Lock()
	w.m.all.Went = append(w.m.all.Went[max(0, len(w.m.all.Went)-300):], this)
	w.m.save()
	w.m.mu.Unlock()
	if err := after(a, l); err != nil {
		log.Print("A copy of what was sent couldn't be kept: ", Plainly(err, a.IMAP.Host))
	}
	return why, nil
}

var answers = regexp.MustCompile(`^(\d+) (\d+) (.+)$`)

// after is for when it has gone: a copy goes with what's been sent, and what it answers is marked. It doesn't matter much if that fails.
func after(a *Account, l *letter) error {
	gmail := strings.Contains(a.IMAP.Host, "gmail") // which keeps its own copy
	x := answers.FindStringSubmatch(l.about["Answers"])
	if gmail && x == nil {
		return nil
	}
	i, err := signIn(a)
	if err != nil {
		return err
	}
	defer i.logout()
	if !gmail {
		all, err := i.folders()
		if err != nil {
			return err
		}
		to := special(all, "sent", "sent", "sent items", "sent messages", "sent mail")
		if to == "" {
			to = i.create("Sent")
		}
		if _, err := i.doWith(fmt.Sprintf(`APPEND %s (\Seen) {%d}`, box(to), len(l.bytes)), func(string) string { return string(l.bytes) }); err != nil {
			return err
		}
	}
	if x != nil {
		_, v, err := i.choose(x[3], true)
		if err != nil {
			return err
		}
		if strconv.FormatUint(uint64(v), 10) == x[1] {
			return i.store(x[2], `+FLAGS.SILENT (\Answered)`)
		}
	}
	return nil
}

func (w *work) account(a *Account, boxes []held, l []change, keep int) error {
	i, err := signIn(a)
	if err != nil {
		return err
	}
	defer i.logout()
	if len(l) > 0 {
		all, err := i.folders()
		if err != nil {
			return err
		}
		done := map[string]bool{}
		for _, c := range l {
			if done[c.folder] {
				continue
			}
			done[c.folder] = true
			var no saidNo
			var t Trouble
			if err := alter(i, c.folder, l, all); err != nil && !errors.As(err, &no) && !errors.As(err, &t) {
				return err
			}
		}
	}
	for _, b := range boxes {
		if err := w.box(i, a, b, keep); err != nil {
			return err
		}
	}
	return nil
}

func alter(i *imap, folder string, l []change, all []folder) error {
	_, valid, err := i.choose(folder, true)
	if err != nil {
		return err
	}
	for _, c := range l {
		if c.folder != folder || c.valid != valid {
			continue
		}
		uid := strconv.FormatUint(uint64(c.uid), 10)
		var err error
		switch c.what {
		case "S":
			err = i.store(uid, `+FLAGS.SILENT (\Seen)`)
		case "s":
			err = i.store(uid, `-FLAGS.SILENT (\Seen)`)
		case "F":
			err = i.store(uid, `+FLAGS.SILENT (\Flagged)`)
		case "f":
			err = i.store(uid, `-FLAGS.SILENT (\Flagged)`)
		case "D":
			bin := special(all, "trash", "trash", "deleted items", "deleted messages", "bin", "deleted")
			if bin == "" {
				bin = i.create("Trash")
			}
			if bin == folder {
				err = i.remove(uid)
			} else {
				err = i.move(uid, bin)
			}
		case "A":
			to := special(all, "archive", "archive", "archives")
			if to == "" {
				to = special(all, "all", "[gmail]/all mail")
			}
			if to == "" {
				to = i.create("Archive")
			}
			err = i.move(uid, to)
		case "V":
			for _, f := range all {
				if f.name == c.to {
					err = i.move(uid, c.to)
				}
			}
		}
		var no saidNo
		if err != nil && !errors.As(err, &no) { // one that's gone already doesn't matter
			return err
		}
	}
	return nil
}

func (w *work) box(i *imap, a *Account, b held, keep int) error {
	s := "Looking in " + a.Address
	if !strings.EqualFold(b.folder, "INBOX") {
		s += ", " + b.folder
	}
	w.say(s)
	total, valid, err := i.choose(b.folder, false)
	if err != nil {
		return err
	}
	reset := b.valid != 0 && b.valid != valid
	has := b.has
	if reset || b.valid == 0 {
		has = map[uint32]bool{}
	}
	var there, unread []uint32
	if total > 0 {
		if there, err = i.search("ALL"); err != nil {
			return err
		}
		if unread, err = i.search("UNSEEN"); err != nil {
			return err
		}
	}
	want := map[uint32]bool{}
	for _, u := range there[max(0, len(there)-keep):] {
		want[u] = true
	}
	var old, fresh, gone []uint32
	for u := range want {
		if has[u] {
			old = append(old, u)
		} else {
			fresh = append(fresh, u)
		}
	}
	for u := range has {
		if !want[u] {
			gone = append(gone, u)
		}
	}
	var flagged [3][]uint32
	if len(old) > 0 {
		l, err := i.fetch(ranges(old), "FLAGS")
		if err != nil {
			return err
		}
		for _, f := range l {
			for k := range flagged {
				if f.flags>>k&1 != 0 {
					flagged[k] = append(flagged[k], f.uid)
				}
			}
		}
	}
	h := binary.LittleEndian.AppendUint32([]byte{byte(b.n)}, valid)
	if h = append(h, 0); reset {
		h[5] = 1
	}
	h = binary.LittleEndian.AppendUint32(h, uint32(len(there)))
	h = binary.LittleEndian.AppendUint32(h, uint32(len(unread)))
	w.add('U', append(h, zeros(ranges(gone), ranges(flagged[0]), ranges(flagged[1]), ranges(flagged[2]))...))
	sort.Slice(fresh, func(a, b int) bool { return fresh[a] > fresh[b] })
	about := map[uint32]fetch{}
	for n := 0; n < len(fresh); n += 200 {
		l, err := i.fetch(ranges(fresh[n:min(len(fresh), n+200)]), "FLAGS RFC822.SIZE INTERNALDATE")
		if err != nil {
			return err
		}
		for _, f := range l {
			if f.size >= 0 {
				about[f.uid] = f
			}
		}
	}
	var l []uint32
	for _, u := range fresh {
		if _, ok := about[u]; ok {
			l = append(l, u)
		}
	}
	for done := 0; done < len(l); {
		// Several little ones at a time, newest first.
		n, size := 0, int64(0)
		for done+n < len(l) && n < 12 && about[l[done+n]].size <= wholeMost && (n == 0 || size+about[l[done+n]].size < 1<<20) {
			size += about[l[done+n]].size
			n++
		}
		what, whole := "BODY.PEEK[]", n > 0
		if !whole {
			n, what = 1, "BODY.PEEK[]<0.400000>"
		}
		some := l[done : done+n]
		w.say(fmt.Sprintf("%s: %d of %d", a.Address, done+1, len(l)))
		got, err := i.fetch(ranges(some), what)
		if err != nil {
			return err
		}
		raw := map[uint32]fetch{}
		for _, f := range got {
			raw[f.uid] = f
		}
		for _, u := range some {
			if w.ctx.Err() != nil {
				return w.ctx.Err()
			}
			if f := raw[u]; f.whole {
				x := about[u]
				x.raw = f.raw
				w.message(b, x, whole)
			}
		}
		done += n
	}
	return nil
}

func (w *work) message(b held, f fetch, whole bool) {
	// One that's odd mustn't keep the rest from coming.
	defer func() {
		if e := recover(); e != nil {
			log.Print("Trouble with a message: ", e)
			if len(f.raw) > 0 {
				f.raw = []byte("Subject: This message is too strange to show\r\n\r\n")
				w.message(b, f, true)
			}
		}
	}()
	m := boil(f.raw, whole)
	g, n := m.page()
	t, err := mail.ParseDate(m.get("Date"))
	if err != nil || t.Unix() <= 0 || t.After(time.Now().Add(24*time.Hour)) {
		if t, err = time.Parse("_2-Jan-2006 15:04:05 -0700", f.date); err != nil {
			t = time.Now()
		}
	}
	all := func(k string) string {
		var s []string
		for _, v := range m.head[strings.ToLower(k)] {
			for _, p := range people(v) {
				if p.address != "" && len(s) < 20 {
					s = append(s, p.String())
				}
			}
		}
		return strings.Join(s, ", ")
	}
	var from person
	if l := people(m.get("From")); len(l) > 0 {
		from = l[0]
	}
	if from.name == "" {
		from.name = from.address
	}
	reply := ""
	if l := people(m.get("Reply-To")); len(l) > 0 && l[0].address != from.address {
		reply = l[0].address
	}
	o := binary.LittleEndian.AppendUint32([]byte{byte(b.n)}, f.uid)
	o = binary.LittleEndian.AppendUint32(o, uint32(max(0, t.Unix()+w.offset)))
	o = append(o, f.flags, byte(min(n, 255)))
	o = binary.LittleEndian.AppendUint32(o, uint32(min(f.size, math.MaxUint32)))
	for _, x := range []struct {
		s string
		n int
	}{{from.name, 80}, {from.address, 200}, {all("To"), 1500}, {all("Cc"), 1500}, {g.Title, 300}, {ident.FindString(m.get("Message-ID")), 300}, {reply, 200}} {
		r := []rune(web.Letters(clean(x.s)))
		o = append(o, string(r[:min(x.n, len(r))])+"\x00"...)
	}
	p, _ := web.Pack(g, f.uid, 1)
	w.add('M', append(o, web.Deflate(p)...))
}
