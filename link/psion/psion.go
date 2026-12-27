// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package psion asks a Psion to do things with the files on its card. pocket5mx/share.cpp is what answers.
package psion

import (
	"bytes"
	"compress/flate"
	"context"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
	"path"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf16"

	"kilobyte.uk/pocketlink/wire"
)

type Psion struct {
	S      *wire.Stream
	mu     sync.Mutex // one thing at a time
	Speaks int        // the version of all this that it does
}

type Info struct {
	Size   int64     `json:"size"` // in KB, both
	Free   int64     `json:"free"`
	Clock  time.Time `json:"clock"`
	Mains  bool      `json:"mains"`
	Pocket string    `json:"pocket"` // when the Pocket on its card was made, or "" if it can't be changed from here
	Behind int64     `json:"behind"` // seconds that its clock is slow by
}

type Entry struct {
	Name   string    `json:"name"`
	Size   int64     `json:"size"`
	When   time.Time `json:"when"`
	Folder bool      `json:"folder"`
}

// Refused is the Psion saying why it won't.
type Refused string

func (r Refused) Error() string { return string(r) }

var ErrQuiet = errors.New("the Psion has stopped answering")

const wait = 60 * time.Second

func (p *Psion) hear(ctx context.Context) (byte, []byte, error) {
	t := time.NewTimer(wait)
	defer t.Stop()
	for {
		select {
		case m := <-p.S.Messages:
			if len(m) == 0 {
				continue
			}
			if m[0] == 'E' {
				return 'E', nil, Refused(m[1:])
			}
			return m[0], m[1:], nil
		case <-p.S.Gone():
			return 0, nil, wire.ErrGone
		case <-ctx.Done():
			return 0, nil, ctx.Err()
		case <-t.C:
			return 0, nil, ErrQuiet
		}
	}
}

func (p *Psion) say(kind byte, s string) error { return p.S.Send(append([]byte{kind}, s...)) }

func (p *Psion) do(kind byte, s string) ([]byte, error) {
	if err := p.say(kind, s); err != nil {
		return nil, err
	}
	k, b, err := p.hear(context.Background())
	if err == nil && k != 'K' {
		err = errors.New("the Psion said something strange")
	}
	return b, err
}

// After something's been stopped halfway: what's still on its way is let go past.
func (p *Psion) settle() {
	p.say('C', "")
	p.say('I', "")
	for {
		k, b, err := p.hear(context.Background())
		var r Refused
		if errors.As(err, &r) {
			continue
		}
		if err != nil || k == 'K' && bytes.HasPrefix(b, []byte("size=")) {
			return
		}
	}
}

// Greet is what's said first: our name, how to find us by WiFi, and whether the Psion's known here.
// known is the ID that it's known by, if it is.
func (p *Psion) Greet(name, address, known string) error {
	k := "new"
	if known != "" {
		k = "known\n" + strings.ToUpper(known)
	}
	return p.say('W', name+"\n"+address+"\n"+k)
}

// Hello waits for the Psion to say what it is: the version of this that it speaks, and the IDs that computers know it by,
// with the likeliest first.
func (p *Psion) Hello() (version int, ids []string, err error) {
	k, b, err := p.hear(context.Background())
	if err != nil {
		return 0, nil, err
	}
	l := strings.Split(string(b), "\n")
	if k != 'H' || len(l) < 2 {
		return 0, nil, errors.New("the Psion said something strange")
	}
	version, _ = strconv.Atoi(l[0])
	ids = l[1:2]
	if len(l) > 2 && l[2] != "" {
		ids = append(ids, strings.Split(l[2], ",")...)
	}
	return version, ids, nil
}

var epoch = time.Date(2000, 1, 1, 0, 0, 0, 0, time.UTC)

// The Psion's clock knows nothing of time zones. This is what ours says, as if it didn't either.
func local(t time.Time) time.Time {
	t = t.Local()
	return time.Date(t.Year(), t.Month(), t.Day(), t.Hour(), t.Minute(), t.Second(), 0, time.UTC)
}

func (p *Psion) Info() (i Info, err error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	b, err := p.do('I', "")
	if err != nil {
		return i, err
	}
	for _, l := range strings.Split(string(b), "\n") {
		k, v, _ := strings.Cut(l, "=")
		n, _ := strconv.ParseInt(v, 10, 64)
		switch k {
		case "size":
			i.Size = n
		case "free":
			i.Free = n
		case "clock":
			i.Clock = epoch.Add(time.Duration(n) * time.Second)
			i.Behind = int64(local(time.Now()).Sub(i.Clock) / time.Second)
		case "power":
			i.Mains = v == "mains"
		case "pocket":
			i.Pocket = v
		}
	}
	return i, nil
}

func (p *Psion) SetClock() error {
	p.mu.Lock()
	defer p.mu.Unlock()
	_, err := p.do('T', strconv.FormatInt(int64(local(time.Now()).Sub(epoch)/time.Second), 10))
	return err
}

func dosTime(n uint32) time.Time {
	if n == 0 {
		return time.Time{}
	}
	return time.Date(int(n>>25)+1980, time.Month(n>>21&15), int(n>>16&31), int(n>>11&31), int(n>>5&63), int(n&31)*2, 0, time.Local)
}

func toDos(t time.Time) uint32 {
	t = t.Local()
	if t.Year() < 1980 || t.Year() > 2107 {
		t = time.Now()
	}
	return uint32(t.Year()-1980)<<25 | uint32(t.Month())<<21 | uint32(t.Day())<<16 | uint32(t.Hour())<<11 | uint32(t.Minute())<<5 | uint32(t.Second()/2)
}

func (p *Psion) List(folder string) ([]Entry, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	if err := p.say('L', folder); err != nil {
		return nil, err
	}
	l := []Entry{}
	for {
		k, b, err := p.hear(context.Background())
		if err != nil {
			return nil, err
		}
		if k == 'K' {
			break
		}
		for _, s := range strings.Split(string(b), "\n") {
			f := strings.SplitN(s, "\t", 4)
			if len(f) < 4 {
				continue
			}
			size, _ := strconv.ParseInt(f[1], 10, 64)
			when, _ := strconv.ParseUint(f[2], 10, 32)
			l = append(l, Entry{Name: f[3], Size: size, When: dosTime(uint32(when)), Folder: f[0] == "D"})
		}
	}
	sort.Slice(l, func(a, b int) bool {
		if l[a].Folder != l[b].Folder {
			return l[a].Folder
		}
		return strings.ToLower(l[a].Name) < strings.ToLower(l[b].Name)
	})
	return l, nil
}

// Get copies a file from the card. progress has how much has come, and how much there is.
func (p *Psion) Get(ctx context.Context, file string, w io.Writer, progress func(done, size int64)) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	b, err := p.do('G', file)
	if err != nil {
		return err
	}
	size, _ := strconv.ParseInt(string(b), 10, 64)
	var done int64
	sum := crc32.NewIEEE()
	progress(0, size)
	for {
		k, b, err := p.hear(ctx)
		if err != nil {
			if ctx.Err() != nil {
				p.settle()
			}
			return err
		}
		if k == 'Z' {
			if done != size || string(b) != strconv.FormatUint(uint64(sum.Sum32()), 10) {
				return errors.New("it was damaged on the way")
			}
			return nil
		}
		if k != 'D' {
			continue
		}
		sum.Write(b)
		if _, err := w.Write(b); err != nil {
			p.settle()
			return err
		}
		done += int64(len(b))
		progress(done, size)
	}
}

// Put copies a file to the card. If there's one there already, it's only replaced once all of this one has arrived.
func (p *Psion) Put(ctx context.Context, file string, r io.Reader, size int64, when time.Time, progress func(done, size int64)) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	if size >= 1<<32 {
		return Refused("Files on the card have to be under 4 GB")
	}
	return p.put(ctx, 'P', file, r, size, when, progress)
}

func (p *Psion) put(ctx context.Context, kind byte, file string, r io.Reader, size int64, when time.Time, progress func(done, size int64)) error {
	if _, err := p.do(kind, fmt.Sprintf("%s\n%d\n%d", file, size, toDos(when))); err != nil {
		return err
	}
	var done int64
	sum := crc32.NewIEEE()
	progress(0, size)
	buf := make([]byte, 3600)
	if p.Speaks >= 3 {
		buf = make([]byte, 8192)
	}
	for done < size {
		n, err := io.ReadFull(r, buf[:min(int64(len(buf)), size-done)])
		if err != nil {
			p.settle()
			if ctx.Err() != nil {
				return ctx.Err()
			}
			return fmt.Errorf("it couldn't be read: %w", err)
		}
		sum.Write(buf[:n])
		if err := p.S.Send(p.squashed(buf[:n])); err != nil {
			return err
		}
		done += int64(n)
		progress(done, size)
		select {
		case m := <-p.S.Messages: // it only says anything now if it can't go on
			p.settle()
			if len(m) > 0 && m[0] == 'E' {
				return Refused(m[1:])
			}
			return errors.New("the Psion said something strange")
		case <-ctx.Done():
			p.settle()
			return ctx.Err()
		default:
		}
	}
	_, err := p.do('Z', strconv.FormatUint(uint64(sum.Sum32()), 10))
	return err
}

// squashed is some of a file, made smaller if it can be, and if the Psion understands that.
func (p *Psion) squashed(b []byte) []byte {
	if p.Speaks >= 3 {
		o := bytes.NewBuffer([]byte{'d', byte(len(b)), byte(len(b) >> 8)})
		w, _ := flate.NewWriter(o, 9)
		w.Write(b)
		if w.Close(); o.Len() < len(b)*9/10 {
			return o.Bytes()
		}
	}
	return append([]byte{'D'}, b...)
}

// Update puts a new Pocket on the card. made is what it says about when it was made. Both files wait beside the old ones until they've all come, and been read back.
func (p *Psion) Update(ctx context.Context, exe, ldd []byte, made string, when time.Time, progress func(done, size int64)) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	if p.Speaks < 3 {
		return Refused("The Pocket on the Psion is too old for that")
	}
	size, before := int64(len(exe)+len(ldd)), int64(0)
	for _, f := range []struct {
		name string
		b    []byte
	}{{"POCKET.EXE", exe}, {"POCKET.LDD", ldd}} {
		if err := p.put(ctx, 'U', f.name, bytes.NewReader(f.b), int64(len(f.b)), when, func(done, _ int64) { progress(before+done, size) }); err != nil {
			return err
		}
		before += int64(len(f.b))
	}
	_, err := p.do('V', made)
	return err
}

func (p *Psion) one(kind byte, s string) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	_, err := p.do(kind, s)
	return err
}

func (p *Psion) MakeFolder(f string) error    { return p.one('M', f) }
func (p *Psion) Rename(from, to string) error { return p.one('R', from+"\n"+to) }

// Delete takes everything in a folder with it.
func (p *Psion) Delete(f string, folder bool) error {
	if folder {
		l, err := p.List(f)
		if err != nil {
			return err
		}
		for _, e := range l {
			if err := p.Delete(path.Join(f, e.Name), e.Folder); err != nil {
				return err
			}
		}
	}
	return p.one('X', f)
}

// Name makes one that the card can have.
func Name(s string) string {
	s = strings.Map(func(r rune) rune {
		if r < 32 || strings.ContainsRune("\"*/:<>?\\|", r) {
			return '_'
		}
		return r
	}, strings.TrimSpace(s))
	s = strings.TrimRight(s, ". ")
	if u := utf16.Encode([]rune(s)); len(u) > 110 {
		e := path.Ext(s)
		if len(e) > 10 {
			e = ""
		}
		s = string(utf16.Decode(u[:100])) + e
	}
	if s == "" {
		s = "File"
	}
	return s
}
