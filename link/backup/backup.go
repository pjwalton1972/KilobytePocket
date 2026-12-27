// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package backup keeps a copy of what's on a Psion's card, in ordinary folders that anything can open:
//
//	Latest    the card, as it was the last time
//	Earlier   a folder for each time before that something had changed, with what it was before
package backup

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"sort"
	"strings"
	"time"

	"kilobyte.uk/pocketlink/psion"
)

// Card is the Psion's.
type Card interface {
	List(folder string) ([]psion.Entry, error)
	Get(ctx context.Context, file string, w io.Writer, progress func(done, size int64)) error
	Put(ctx context.Context, file string, r io.Reader, size int64, when time.Time, progress func(done, size int64)) error
	MakeFolder(string) error
}

// Doing is told what's being copied, and gives somewhere to say how it's getting on, and that it's finished.
type Doing func(name string, out bool) (progress func(done, size int64), end func())

const (
	latest  = "Latest"
	earlier = "Earlier"
	notes   = "backup.json"
	keeps   = 20 // of the folders in Earlier
)

type file struct {
	Size int64  `json:"size"`
	When string `json:"when"` // by the Psion's clock, wherever it was
	At   string `json:"at"`   // where it is below Latest: this computer may not be able to have its name
}

const clock = "2006-01-02 15:04:05"

type book struct {
	Last    time.Time       `json:"last"`  // when it was last finished
	Files   map[string]file `json:"files"` // by their names on the card
	Folders []string        `json:"folders"`
}

// Report is what was done.
type Report struct {
	Copied, Same, Gone int
	Big                []string // left out, for being too big
	Kept               []string // not put back, as there's something newer there
}

// Last is when the backup in this folder was finished, and how many files are in it. Nil if there isn't one.
func Last(at string) (*time.Time, int) {
	b, err := read(at)
	if err != nil || b.Last.IsZero() {
		return nil, 0
	}
	return &b.Last, len(b.Files)
}

func read(at string) (*book, error) {
	b := &book{Files: map[string]file{}}
	j, err := os.ReadFile(filepath.Join(at, notes))
	if errors.Is(err, os.ErrNotExist) {
		return b, nil
	}
	if err == nil {
		err = json.Unmarshal(j, b)
	}
	if b.Files == nil {
		b.Files = map[string]file{}
	}
	return b, err
}

func (b *book) write(at string) error {
	j, err := json.MarshalIndent(b, "", " ")
	if err != nil {
		return err
	}
	f := filepath.Join(at, notes)
	if err := os.WriteFile(f+".new", j, 0o600); err != nil {
		return err
	}
	return os.Rename(f+".new", f)
}

var devices = regexp.MustCompile(`(?i)^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\.|$)`)

// place is where a file on the card goes, with names that any computer can have. No part of it can lead out of the folder.
func place(f string) string {
	l := strings.Split(f, "/")
	for i, s := range l {
		s = psion.Name(s)
		if devices.MatchString(s) || strings.Trim(s, ".") == "" {
			s = "_" + s
		}
		l[i] = s
	}
	return filepath.Join(l...)
}

type entry struct {
	name string // all of it
	psion.Entry
}

// secret has what's only for the Psion itself: its private SSH key, and what its random numbers come from, which mustn't be used twice.
var secret = map[string]bool{"SSH/KEY.DAT": true, "SSH/SEED.DAT": true}

func everything(ctx context.Context, c Card, folder string, l []entry) ([]entry, error) {
	if ctx.Err() != nil {
		return nil, ctx.Err()
	}
	in, err := c.List(folder)
	if err != nil {
		return nil, err
	}
	for _, e := range in {
		n := path.Join(folder, e.Name)
		if secret[strings.ToUpper(n)] {
			continue
		}
		if l = append(l, entry{n, e}); e.Folder {
			if l, err = everything(ctx, c, n, l); err != nil {
				return nil, err
			}
		}
	}
	return l, nil
}

// Save copies what's changed since the last time to the folder at. If it's stopped, what's been copied is there the next time.
// most is the biggest file to have, or 0 for any.
func Save(ctx context.Context, c Card, at string, most int64, doing Doing) (*Report, error) {
	b, err := read(at)
	if err != nil {
		return nil, fmt.Errorf("the backup that's there can't be read: %w", err)
	}
	if err := os.MkdirAll(filepath.Join(at, latest), 0o755); err != nil {
		return nil, err
	}
	l, err := everything(ctx, c, "", nil)
	if err != nil {
		return nil, err
	}
	r, now, old := &Report{}, time.Now(), ""
	// What's there now makes way for what's new, but it isn't thrown away.
	aside := func(f file) error {
		from := filepath.Join(at, latest, f.At)
		if _, err := os.Lstat(from); err != nil {
			return nil
		}
		if old == "" {
			old = filepath.Join(at, earlier, now.Format("2006-01-02 15.04.05"))
		}
		to := filepath.Join(old, f.At)
		if err := os.MkdirAll(filepath.Dir(to), 0o755); err != nil {
			return err
		}
		return os.Rename(from, to)
	}
	there, used := map[string]bool{}, map[string]string{}
	was := b.Folders
	b.Folders = nil
	for n, f := range b.Files {
		used[strings.ToLower(f.At)] = n
	}
	for _, e := range l {
		if e.Folder {
			b.Folders = append(b.Folders, e.name)
			continue
		}
		there[e.name] = true
	}
	// Those that have gone from the card first, so that something else can have the name.
	for n, f := range b.Files {
		if !there[n] {
			if err := aside(f); err != nil {
				return nil, err
			}
			delete(b.Files, n)
			delete(used, strings.ToLower(f.At))
			r.Gone++
		}
	}
	sort.Sort(sort.Reverse(sort.StringSlice(was)))
	for _, n := range was {
		if !slices.Contains(b.Folders, n) {
			os.Remove(filepath.Join(at, latest, place(n))) // which it won't, if there's something in it
		}
	}
	for _, n := range b.Folders {
		if err := os.MkdirAll(filepath.Join(at, latest, place(n)), 0o755); err != nil {
			return nil, err
		}
	}
	for _, e := range l {
		if e.Folder {
			continue
		}
		f, had := b.Files[e.name]
		if had && f.Size == e.Size && f.When == e.When.Format(clock) {
			if i, err := os.Stat(filepath.Join(at, latest, f.At)); err == nil && i.Size() == f.Size {
				r.Same++
				continue
			}
		}
		if most > 0 && e.Size > most {
			r.Big = append(r.Big, e.name)
			continue
		}
		if !had {
			f.At = place(e.name)
			for i := 2; ; i++ { // two names on the card may come to the same one here
				if _, taken := used[strings.ToLower(f.At)]; !taken {
					break
				}
				x := filepath.Ext(place(e.name))
				f.At = fmt.Sprintf("%s (%d)%s", strings.TrimSuffix(place(e.name), x), i, x)
			}
			used[strings.ToLower(f.At)] = e.name
		}
		to := filepath.Join(at, latest, f.At)
		if err := fetch(ctx, c, e, to, doing); err != nil {
			b.write(at)
			return nil, err
		}
		if had {
			if err := aside(f); err != nil {
				return nil, err
			}
		}
		if err := os.Rename(to+".part", to); err != nil {
			return nil, err
		}
		f.Size, f.When = e.Size, e.When.Format(clock)
		b.Files[e.name] = f
		if r.Copied++; r.Copied%20 == 0 {
			b.write(at)
		}
	}
	b.Last = now
	if err := b.write(at); err != nil {
		return nil, err
	}
	prune(filepath.Join(at, earlier))
	return r, nil
}

func fetch(ctx context.Context, c Card, e entry, to string, doing Doing) error {
	if err := os.MkdirAll(filepath.Dir(to), 0o755); err != nil {
		return err
	}
	o, err := os.Create(to + ".part")
	if err != nil {
		return err
	}
	progress, end := doing(e.name, false)
	err = c.Get(ctx, e.name, o, progress)
	end()
	if x := o.Close(); err == nil {
		err = x
	}
	if err != nil {
		os.Remove(to + ".part")
		return err
	}
	if !e.When.IsZero() {
		os.Chtimes(to+".part", e.When, e.When)
	}
	return nil
}

var dated = regexp.MustCompile(`^\d{4}-\d\d-\d\d \d\d\.\d\d\.\d\d$`)

// prune forgets the oldest. Only folders that are named as ours are touched.
func prune(at string) {
	l, _ := os.ReadDir(at)
	var ours []string
	for _, e := range l {
		if e.IsDir() && dated.MatchString(e.Name()) {
			ours = append(ours, e.Name())
		}
	}
	sort.Strings(ours)
	for len(ours) > keeps {
		os.RemoveAll(filepath.Join(at, ours[0]))
		ours = ours[1:]
	}
}

// Restore puts it back on the card. What's there already is left alone, unless over: then what's different is replaced. Nothing's
// deleted from the card either way.
func Restore(ctx context.Context, c Card, at string, over bool, doing Doing) (*Report, error) {
	b, err := read(at)
	if err != nil {
		return nil, err
	}
	if len(b.Files) == 0 {
		return nil, errors.New("there's no backup of this Psion here")
	}
	l, err := everything(ctx, c, "", nil)
	if err != nil {
		return nil, err
	}
	have := map[string]entry{}
	for _, e := range l {
		have[strings.ToLower(e.name)] = e
	}
	sort.Strings(b.Folders) // so that what a folder's in comes before it
	for _, f := range b.Folders {
		if _, ok := have[strings.ToLower(f)]; !ok {
			if err := c.MakeFolder(f); err != nil {
				return nil, fmt.Errorf("%s: %w", f, err)
			}
		}
	}
	names := make([]string, 0, len(b.Files))
	for n := range b.Files {
		names = append(names, n)
	}
	sort.Strings(names)
	r := &Report{}
	for _, n := range names {
		f := b.Files[n]
		if e, ok := have[strings.ToLower(n)]; ok {
			if e.Size == f.Size && e.When.Format(clock) == f.When {
				r.Same++
				continue
			}
			if !over {
				r.Kept = append(r.Kept, n)
				continue
			}
		}
		when, _ := time.ParseInLocation(clock, f.When, time.Local)
		if err := put(ctx, c, n, filepath.Join(at, latest, f.At), when, doing); err != nil {
			return r, fmt.Errorf("%s: %w", n, err)
		}
		r.Copied++
	}
	return r, nil
}

func put(ctx context.Context, c Card, name, from string, when time.Time, doing Doing) error {
	i, err := os.Open(from)
	if err != nil {
		return errors.New("it's gone from the backup")
	}
	defer i.Close()
	s, err := i.Stat()
	if err != nil {
		return err
	}
	progress, end := doing(name, true)
	defer end()
	return c.Put(ctx, name, i, s.Size(), when, progress)
}
