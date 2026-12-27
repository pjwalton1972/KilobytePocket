// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"io"
	"regexp"
	"strconv"
	"strings"
	"unicode/utf8"

	"golang.org/x/text/encoding/charmap"
	"golang.org/x/text/unicode/norm"
)

const (
	FileMost = 1 << 20 // the biggest that Pocket puts on a card this way
	allMost  = 3 << 20 // out of one zip at once
	block    = 16384
)

var (
	notDOS   = regexp.MustCompile(`[^A-Z0-9_-]`)
	reserved = regexp.MustCompile(`^(CON|PRN|AUX|NUL|CLOCK|(COM|LPT)\d)$`)
	control  = regexp.MustCompile(`[\x00-\x1f]`)
)

// DOSName is one that DOS can have, and that isn't in use.
func DOSName(name string, used map[string]bool, folder bool) string {
	name = name[strings.LastIndexAny(name, `/\`)+1:]
	name = strings.ToUpper(norm.NFKD.String(name))
	first, last := name, ""
	if i := strings.LastIndexByte(name, '.'); i >= 0 {
		first, last = name[:i], name[i+1:]
		if folder {
			last = ""
			if first == "" {
				first = name
			}
		}
	}
	ok := func(s string, n int) string {
		s = notDOS.ReplaceAllString(strings.ReplaceAll(s, " ", "_"), "")
		return s[:min(n, len(s))]
	}
	if first, last = ok(first, 8), ok(last, 3); first == "" {
		first = "FILE"
	}
	if reserved.MatchString(first) {
		first = "_" + first[:min(7, len(first))]
	}
	if last == "KPW" {
		last = "KP_"
	}
	base := first
	for n := 1; ; n++ {
		full := first
		if last != "" {
			full += "." + last
		}
		if !used[full] {
			used[full] = true
			return full
		}
		s := strconv.Itoa(n)
		first = base[:min(len(base), 7-len(s))] + "~" + s
	}
}

func HowBig(n int64) string {
	switch {
	case n == 1:
		return "1 byte"
	case n < 1024:
		return fmt.Sprintf("%d bytes", n)
	case n < 10<<20:
		return fmt.Sprintf("%d KB", (n+1023)/1024)
	}
	return fmt.Sprintf("%d MB", n>>20)
}

// File is something that isn't a page: what's said about it, and what can be put on the Psion's card. A zip is opened.
type File struct {
	number         uint32
	name, url, dos string
	folder         string
	data           []byte // or none, if it was too big
	size           int64
	inside         []inZip
	odd            int
}
type inZip struct {
	dos, full string
	f         *zip.File
}

func newFile(name, url string, data []byte, size int64) *File {
	used := map[string]bool{}
	f := &File{number: number(), name: name, url: url, data: data, size: size, dos: DOSName(name, used, false), folder: DOSName(name, map[string]bool{}, true)}
	if bytes.HasPrefix(data, []byte("PK")) {
		if z, err := zip.NewReader(bytes.NewReader(data), int64(len(data))); err == nil {
			for _, x := range z.File {
				n := x.Name
				if x.NonUTF8 && !utf8.ValidString(n) {
					n, _ = charmap.CodePage437.NewDecoder().String(n)
				}
				if strings.HasSuffix(n, "/") || strings.HasPrefix(n, "__MACOSX/") {
					continue
				}
				if x.UncompressedSize64 > FileMost || x.Flags&1 != 0 || len(f.inside) >= 200 {
					f.odd++
				} else {
					f.inside = append(f.inside, inZip{DOSName(n, used, false), n, x})
				}
			}
		}
	}
	return f
}

func howLong(n int64) string {
	switch {
	case n < 16500:
		return "about a second"
	case n < 660000:
		return fmt.Sprintf("about %d seconds", (n+5500)/11000)
	}
	return fmt.Sprintf("about %.1f minutes", float64(n)/660000)
}

func (f *File) page() *Got {
	g := &Got{Title: control.ReplaceAllString(f.name, ""), URL: f.url}
	body := []string{"\x011" + g.Title}
	link := func(what, words string) string {
		g.Links = append(g.Links, fmt.Sprintf("pocketfile:%d/%s", f.number, what))
		return "\x02" + Mark(len(g.Links)-1) + control.ReplaceAllString(words, "") + "\x03"
	}
	say := func(s string, a ...any) { body = append(body, fmt.Sprintf(s, a...)) }
	if f.data == nil {
		say("\x01pThis is a file, and it\u2019s too big to fetch for a Psion (%s).", HowBig(f.size))
	} else {
		n, total := int64(len(f.data)), int64(0)
		say("\x01pThis is a file, of %s.", HowBig(n))
		for _, i := range f.inside {
			total += int64(i.f.UncompressedSize64)
		}
		whole := "it"
		if len(f.inside) > 0 {
			whole = "the zip itself"
			if total <= allMost {
				s := "s"
				if len(f.inside) == 1 {
					s = ""
				}
				say("\x01p%s (%d file%s, %s, %s)", link("all", "Put what\u2019s in it on the card, in a folder called "+f.folder), len(f.inside), s, HowBig(total), howLong(total))
			}
		}
		if n <= FileMost {
			say("\x01p%s, as %s (%s)", link("it", "Put "+whole+" on the card"), f.dos, howLong(n))
		} else {
			say("\x01pIt\u2019s too big to put on the card whole: the most is 1 MB. Kilobyte Pocket Link can send it from its window.")
		}
		if len(f.inside) > 0 {
			say("\x012What\u2019s in it")
			for k, i := range f.inside {
				s := "\x01A" + link(strconv.Itoa(k), i.dos) + "  " + HowBig(int64(i.f.UncompressedSize64))
				if strings.ToUpper(i.full) != i.dos {
					s += "  (" + control.ReplaceAllString(i.full, "") + ")"
				}
				body = append(body, s)
			}
		}
		if f.odd > 0 {
			say("\x01pAnother %d can\u2019t be sent: they\u2019re too big, or locked with a password.", f.odd)
		}
	}
	g.Body = strings.Join(body, "\n")
	return g
}

const gone = Trouble("That file has gone. Open the page again")

// send has what's wanted go, one file at a time.
func (f *File) send(what string, add func(kind byte, b []byte)) error {
	if what == "it" && f.data != nil && len(f.data) <= FileMost {
		SendFile(add, f.dos, "", "", f.data, 0, 1)
		return nil
	}
	some, folder := f.inside, f.folder
	if what != "all" {
		n, err := strconv.Atoi(what)
		if err != nil || n < 0 || n >= len(some) {
			return gone
		}
		some, folder = some[n:n+1], ""
	}
	if len(some) == 0 {
		return gone
	}
	for n, i := range some {
		r, err := i.f.Open()
		if err != nil {
			return Trouble(i.dos + " can't be read out of the zip")
		}
		b, err := io.ReadAll(io.LimitReader(r, FileMost+1))
		r.Close()
		if err != nil {
			return Trouble(i.dos + " is damaged in the zip")
		}
		if len(b) > FileMost {
			return Trouble(i.dos + " is too big")
		}
		SendFile(add, i.dos, folder, "", b, n, len(some))
	}
	return nil
}

// SendFile sends one of several, to go on the card.
func SendFile(add func(kind byte, b []byte), dos, folder, whole string, b []byte, n, count int) {
	h := binary.LittleEndian.AppendUint32(nil, uint32(len(b)))
	h = binary.LittleEndian.AppendUint32(h, crc32.ChecksumIEEE(b))
	h = binary.LittleEndian.AppendUint16(h, uint16(n))
	h = binary.LittleEndian.AppendUint16(h, uint16(count))
	h = append(h, dos+"\x00"+folder+"\x00"...)
	if whole != "" {
		h = append(h, Short(Letters(whole), 120)+"\x00"...)
	}
	add('F', h)
	for at := 0; at < len(b); at += block {
		add('B', Deflate(b[at:min(len(b), at+block)]))
	}
}
