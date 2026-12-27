// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package main

import (
	"archive/zip"
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"path/filepath"
	"regexp"
	"time"

	"kilobyte.uk/pocketlink/backup"
	"kilobyte.uk/pocketlink/psion"
)

// Looking after a Psion: keeping a copy of its card, and bringing Pocket up to date.

// ---- backups

// backups is where one Psion's go. The end of its ID keeps two with the same name apart.
func (p *Page) backups(id string) string {
	name := "Psion"
	for _, k := range p.set.Psions {
		if k.ID == id {
			name = k.Name
		}
	}
	return filepath.Join(p.saves, "Backups", psion.Name(name)+" "+id[max(0, len(id)-4):])
}

// last is when a Psion was last backed up, if it has been. (With the lock held.)
func (p *Page) last(id string) *time.Time {
	if p.lastOf != id {
		p.lastOf = id
		p.lastWas, _ = backup.Last(p.backups(id))
	}
	return p.lastWas
}

func (p *Page) alone(f func(x *psion.Psion, at string) (*backup.Report, error)) (*backup.Report, error) {
	x, err := p.here()
	if err != nil {
		return nil, err
	}
	p.mu.Lock()
	busy, at := p.copying, p.backups(x.S.Who)
	if !busy {
		p.copying = true
	}
	p.mu.Unlock()
	if busy {
		return nil, errors.New("It's doing that already")
	}
	defer func() { p.mu.Lock(); p.copying, p.lastOf = false, ""; p.changed(); p.mu.Unlock(); p.look(x) }()
	return f(x, at)
}

func (p *Page) backUp(ctx context.Context, most int64) (*backup.Report, error) {
	return p.alone(func(x *psion.Psion, at string) (*backup.Report, error) { return backup.Save(ctx, x, at, most, p.doing) })
}
func (p *Page) putBack(ctx context.Context, over bool) (*backup.Report, error) {
	return p.alone(func(x *psion.Psion, at string) (*backup.Report, error) {
		return backup.Restore(ctx, x, at, over, p.doing)
	})
}

// ---- a newer Pocket

// newestAt has the newest Pocket: a note of when it was made and its SHA-256, and the zip that's for putting on a card.
var newestAt = "https://github.com/pjwalton1972/KilobytePocket/releases/download/latest/"

const (
	noteName = "Pocket-for-5mx.txt"
	zipName  = "Pocket-for-5mx.zip"
)

type newest struct {
	made, sum string
	asked     time.Time
}

var note = regexp.MustCompile(`^(\d{4}-\d\d-\d\d \d\d:\d\d) ([0-9a-f]{64})\s*$`)

func download(ctx context.Context, name string, most int64) ([]byte, error) {
	r, err := http.NewRequestWithContext(ctx, "GET", newestAt+name, nil)
	if err != nil {
		return nil, err
	}
	a, err := http.DefaultClient.Do(r)
	if err != nil {
		return nil, errors.New("The newest Pocket can't be got at just now")
	}
	defer a.Body.Close()
	if a.StatusCode != 200 {
		return nil, errors.New("The newest Pocket isn't there just now. Try again in a few minutes")
	}
	b, err := io.ReadAll(io.LimitReader(a.Body, most+1))
	if err != nil || int64(len(b)) > most {
		return nil, errors.New("The newest Pocket didn't all come")
	}
	return b, nil
}

// lookForNewest is asked for when there's a Psion here, and looks at most every few hours.
func (h *Hub) lookForNewest() {
	h.mu.Lock()
	again := time.Since(h.newest.asked) > 6*time.Hour
	if again {
		h.newest.asked = time.Now()
	}
	h.mu.Unlock()
	if !again {
		return
	}
	ctx, stop := context.WithTimeout(context.Background(), 30*time.Second)
	defer stop()
	b, err := download(ctx, noteName, 1000)
	m := note.FindStringSubmatch(string(b))
	h.mu.Lock()
	defer h.mu.Unlock()
	if err != nil || m == nil {
		h.newest.asked = time.Now().Add(10*time.Minute - 6*time.Hour) // not for a while
		return
	}
	h.newest.made, h.newest.sum = m[1], m[2]
	h.changed()
}

// newer is when the newest one was made, if that's after the Psion's. (With the lock held.)
func (h *Hub) newer() string {
	if h.psion == nil || h.info.Pocket == "" || h.newest.made <= h.info.Pocket {
		return ""
	}
	return h.newest.made
}

// unpacked is the two files that are Pocket, out of the zip, if they're what they should be.
func unpacked(b []byte, made string) (exe, ldd []byte, err error) {
	z, err := zip.NewReader(bytes.NewReader(b), int64(len(b)))
	if err != nil {
		return nil, nil, err
	}
	for _, f := range z.File {
		to := map[string]*[]byte{"POCKET.EXE": &exe, "POCKET.LDD": &ldd}[f.Name]
		if to == nil || f.UncompressedSize64 > 8<<20 {
			continue
		}
		r, err := f.Open()
		if err != nil {
			return nil, nil, err
		}
		*to, err = io.ReadAll(io.LimitReader(r, 8<<20))
		if r.Close(); err != nil {
			return nil, nil, err
		}
	}
	for _, x := range [][]byte{exe, ldd} {
		if len(x) < 200 || string(x[16:20]) != "EPOC" {
			return nil, nil, errors.New("Pocket isn't in it")
		}
	}
	if !bytes.Contains(ldd, []byte("KBBUILT "+made+"\x00")) {
		return nil, nil, errors.New("it's another one")
	}
	return exe, ldd, nil
}

func (p *Page) update(ctx context.Context) (string, error) {
	x, err := p.here()
	if err != nil {
		return "", err
	}
	p.mu.Lock()
	n, newer := p.newest, p.newer()
	p.mu.Unlock()
	if newer == "" {
		return "", errors.New("The Psion has the newest Pocket already")
	}
	progress, end := p.doing("The newest Pocket", true)
	defer end()
	b, err := download(ctx, zipName, 32<<20)
	if err != nil {
		return "", err
	}
	if s := sha256.Sum256(b); hex.EncodeToString(s[:]) != n.sum {
		p.mu.Lock()
		p.newest.asked = time.Time{} // it may have been changed for a newer one, between the two
		p.mu.Unlock()
		go p.lookForNewest()
		return "", errors.New("What came isn't what it should be, so nothing was changed. Try again in a few minutes")
	}
	exe, ldd, err := unpacked(b, n.made)
	if err != nil {
		return "", fmt.Errorf("Nothing was changed: %w", err)
	}
	when, _ := time.ParseInLocation("2006-01-02 15:04", n.made, time.UTC)
	if err := x.Update(ctx, exe, ldd, n.made, when, progress); err != nil {
		return "", err
	}
	p.look(x)
	return n.made, nil
}
