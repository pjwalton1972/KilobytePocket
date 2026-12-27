// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package backup

import (
	"context"
	"errors"
	"io"
	"os"
	"path"
	"path/filepath"
	"sort"
	"strings"
	"testing"
	"time"

	"kilobyte.uk/pocketlink/psion"
)

type thing struct {
	b      string
	when   time.Time
	folder bool
}
type card struct {
	m     map[string]thing
	gets  int
	fails int // the Get that goes wrong
}

func (c *card) List(f string) (l []psion.Entry, err error) {
	for n, t := range c.m {
		if d := path.Dir(n); d == f || d == "." && f == "" {
			l = append(l, psion.Entry{Name: path.Base(n), Size: int64(len(t.b)), When: t.when, Folder: t.folder})
		}
	}
	sort.Slice(l, func(i, j int) bool { return l[i].Name < l[j].Name })
	return l, nil
}
func (c *card) Get(_ context.Context, f string, w io.Writer, p func(a, b int64)) error {
	if c.gets++; c.gets == c.fails {
		return errors.New("the cable came out")
	}
	io.WriteString(w, c.m[f].b)
	return nil
}
func (c *card) Put(_ context.Context, f string, r io.Reader, n int64, when time.Time, p func(a, b int64)) error {
	if d := path.Dir(f); d != "." && !c.m[d].folder {
		return errors.New("there's no " + d)
	}
	b, err := io.ReadAll(r)
	c.m[f] = thing{b: string(b), when: when}
	return err
}
func (c *card) MakeFolder(f string) error { c.m[f] = thing{folder: true}; return nil }

func quiet(string, bool) (func(a, b int64), func()) { return func(a, b int64) {}, func() {} }

func TestThereAndBack(t *testing.T) {
	d := func(n int) time.Time { return time.Date(2026, 12, n, 10, 0, 0, 0, time.Local) }
	c := &card{m: map[string]thing{"NOTES": {folder: true}, "NOTES/a.txt": {b: "one", when: d(1)}, "NOTES/con.txt": {b: "a name that Windows can't have", when: d(1)}, "NOTES/DEEP": {folder: true}, "NOTES/DEEP/x": {b: "x", when: d(2)},
		"big": {b: strings.Repeat("b", 5000), when: d(1)}, "EMPTY": {folder: true}, "SSH": {folder: true}, "SSH/KEY.DAT": {b: "private", when: d(1)}, "../../out": {b: "somewhere it mustn't go", when: d(1)}, "gone": {b: "gone", when: d(1)}}}
	at, ctx := t.TempDir(), context.Background()
	at = filepath.Join(at, "deep", "down")
	need := func(ok bool, what ...any) {
		t.Helper()
		if !ok {
			t.Fatal(what...)
		}
	}
	has := func(f, want string) {
		t.Helper()
		b, err := os.ReadFile(filepath.Join(at, latest, f))
		need(err == nil && string(b) == want, f, err, string(b))
	}
	c.fails = 3
	_, err := Save(ctx, c, at, 0, quiet)
	need(err != nil, "it was cut off")
	if w, _ := Last(at); w != nil {
		t.Fatal("it isn't a backup yet")
	}
	delete(c.m, "../../out")
	r, err := Save(ctx, c, at, 1000, quiet)
	need(err == nil && len(r.Big) == 1 && r.Big[0] == "big", r, err)
	need(r.Same >= 1, "what had come before it was cut off", r)
	r, err = Save(ctx, c, at, 0, quiet)
	need(err == nil && r.Copied == 1 && r.Same == 4, r, err)
	has("NOTES/a.txt", "one")
	if _, err := os.Stat(filepath.Join(at, latest, "SSH", "KEY.DAT")); err == nil {
		t.Fatal("the private key is there")
	}
	has("NOTES/_con.txt", "a name that Windows can't have")
	// Nothing's fetched again if it hasn't changed, and what it was before is kept.
	c.gets, c.fails = 0, 0
	c.m["NOTES/a.txt"] = thing{b: "two", when: d(3)}
	delete(c.m, "EMPTY")
	c.m["EMPTY"] = thing{b: "a file now", when: d(3)}
	delete(c.m, "gone")
	r, err = Save(ctx, c, at, 0, quiet)
	need(err == nil && c.gets == 2 && r.Copied == 2 && r.Gone == 1, r, err, c.gets)
	has("NOTES/a.txt", "two")
	l, _ := filepath.Glob(filepath.Join(at, earlier, "*", "NOTES", "a.txt"))
	need(len(l) == 1, "the earlier one", l)
	b, _ := os.ReadFile(l[0])
	need(string(b) == "one", string(b))
	l, _ = filepath.Glob(filepath.Join(at, earlier, "*", "gone"))
	need(len(l) == 1, "what was deleted", l)
	// On to a new card.
	n := &card{m: map[string]thing{}}
	r, err = Restore(ctx, n, at, false, quiet)
	need(err == nil && r.Copied == 5 && n.m["EMPTY"].b == "a file now" && n.m["NOTES/DEEP/x"].b == "x" && n.m["NOTES/con.txt"].when.Equal(d(1)), r, err)
	n.m["NOTES/a.txt"] = thing{b: "three", when: d(4)}
	r, err = Restore(ctx, n, at, false, quiet)
	need(err == nil && r.Copied == 0 && len(r.Kept) == 1 && n.m["NOTES/a.txt"].b == "three", r, err)
	r, err = Restore(ctx, n, at, true, quiet)
	need(err == nil && r.Copied == 1 && n.m["NOTES/a.txt"].b == "two", r, err)
	if _, err := Restore(ctx, n, t.TempDir(), true, quiet); err == nil {
		t.Fatal("there's nothing there to put back")
	}
	for _, f := range []string{"../../x", "..", "a/../../b", "/etc/x", `a\..\b`, "nul", "C:x"} {
		if p := place(f); !filepath.IsLocal(p) {
			t.Error(f, "goes to", p)
		}
	}
	for i := range 30 {
		os.MkdirAll(filepath.Join(at, earlier, time.Date(2020, 1, 1, 0, i, 0, 0, time.UTC).Format("2006-01-02 15.04.05")), 0o755)
	}
	os.MkdirAll(filepath.Join(at, earlier, "Mine"), 0o755)
	prune(filepath.Join(at, earlier))
	e, _ := os.ReadDir(filepath.Join(at, earlier))
	need(len(e) == keeps+1, len(e))
}
