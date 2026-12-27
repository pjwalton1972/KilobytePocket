// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"bytes"
	"compress/flate"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"math"
	"strings"
	"unicode"
	"unicode/utf8"

	"golang.org/x/text/unicode/norm"
)

const part = 36000 // letters in one part of a long page

var instead = map[rune]string{'\u2010': "-", '\u2011': "-", '\u2012': "\u2013", '\u2015': "\u2014", '\u2212': "-", '\u2032': "'", '\u2033': "\"", '\u2190': "<-", '\u2192': "->", '\u2191': "^", '\u2193': "v", '\u21d2': "=>",
	'\u25ba': ">", '\u25b6': ">", '\u25b8': ">", '\u203a': ">", '\u2039': "<", '\u2009': " ", '\u200a': " ", '\u202f': "\u00a0", '\u2002': " ", '\u2003': " ", '\u2713': "*", '\u2714': "*", '\u2605': "*", '\u2606': "*",
	'\u2264': "<=", '\u2265': ">=", '\u2260': "!=", '\u2248': "~", '\u25cf': "\u2022", '\u25aa': "\u2022", '\u201a': ",", '\u201e': "\"", '\u2044': "/", '\u0131': "i", '\u0141': "L", '\u0142': "l",
	'\u0152': "OE", '\u0153': "oe", '\u0110': "D", '\u0111': "d", '\u20bf': "BTC", '\u2030': "0/00"}

// has: whether the Psion has that letter.
func has(c rune) bool {
	return c >= 32 && c < 127 || c >= 160 && c < 256 || strings.ContainsRune("\u2013\u2014\u2018\u2019\u201C\u201D\u2022\u2026\u20AC", c)
}

// Letters is what's said in letters that the Psion has, or as near as can be.
func Letters(s string) string {
	var o strings.Builder
	for _, c := range s {
		if has(c) || c == '\n' || c >= 1 && c <= 7 {
			o.WriteRune(c)
		} else if w, ok := instead[c]; ok {
			o.WriteString(w)
		} else {
			near := strings.Map(func(x rune) rune {
				if has(x) {
					return x
				}
				return -1
			}, norm.NFKD.String(string(c)))
			if near != "" {
				o.WriteString(near)
			} else if c != utf8.RuneError && (unicode.IsLetter(c) || unicode.IsNumber(c)) {
				o.WriteRune('\u25a1')
			}
		}
	}
	return o.String()
}

// Short is as much of s as fits in n bytes.
func Short(s string, n int) string {
	if len(s) <= n {
		return s
	}
	for n > 0 && !utf8.RuneStart(s[n]) {
		n--
	}
	return s[:n]
}

// split has a long page's parts, each ending where a paragraph does.
func split(s string) (l []string) {
	b := []rune(s)
	for float64(len(b)) > part*1.25 {
		cut := part
		for i := part - 1; i >= part/2; i-- {
			if b[i] == '\n' {
				cut = i
				break
			}
		}
		l = append(l, string(b[:cut]))
		if b = b[cut:]; b[0] == '\n' {
			b = b[1:]
		}
	}
	return append(l, string(b))
}

// Mark is a number in a page's body, six bits to a letter.
func Mark(n int) string {
	return string([]byte{byte(48 + (n >> 12 & 63)), byte(48 + (n >> 6 & 63)), byte(48 + (n & 63))})
}

func address(s string) string {
	var o strings.Builder
	for _, c := range []byte(s) {
		if c > 0x20 && c < 0x7F {
			o.WriteByte(c)
		} else {
			fmt.Fprintf(&o, "%%%02X", c)
		}
	}
	return Short(o.String(), 1500) + "\x00"
}

// Pack is the message for one part of a page, and which of its pictures are in it.
func Pack(g *Got, page uint32, want int) ([]byte, []int) {
	parts := split(Letters(g.Body))
	want = max(1, min(want, len(parts)))
	used := map[byte][]int{}
	var body strings.Builder
	s := parts[want-1]
	for i := 0; i < len(s); i++ {
		c := s[i]
		body.WriteByte(c)
		if c != 2 && c != 6 && c != 7 {
			continue
		}
		if i+4 > len(s) {
			break
		}
		n := 0
		for _, x := range []byte(s[i+1 : i+4]) {
			n = n<<6 | int(x-48)&63
		}
		i += 3
		most := map[byte]int{2: len(g.Links), 6: len(g.Fields), 7: len(g.Pics)}[c]
		if n >= most { // it can't be, but it mustn't matter
			n = most - 1
		}
		at := len(used[c])
		if c == 2 {
			for k, x := range used[c] {
				if x == n {
					at = k
				}
			}
		}
		if at == len(used[c]) {
			used[c] = append(used[c], n)
		}
		body.WriteString(Mark(at))
	}
	links := []string{}
	for _, n := range used[2] {
		if n < 0 {
			links = append(links, "")
			continue
		}
		links = append(links, g.Links[n])
	}
	text := body.String()
	base, _, _ := strings.Cut(g.URL, "#pocketpart=")
	for _, x := range []struct {
		n     int
		words string
	}{{want - 1, "The part before this"}, {want + 1, fmt.Sprintf("More of this page (%d of %d)", want, len(parts))}} {
		if x.n < 1 || x.n > len(parts) {
			continue
		}
		say := "\x01p\x02" + Mark(len(links)) + x.words + "\x03"
		links = append(links, fmt.Sprintf("%s#pocketpart=%d", base, x.n))
		if x.n < want {
			text = say + "\n" + text
		} else {
			text += "\n" + say
		}
	}
	line := func(t string) string { return Short(Letters(strings.ReplaceAll(t, "\x00", " ")), 2000) + "\x00" }
	title := g.Title
	if r := []rune(title); len(r) > 200 {
		title = string(r[:200])
	}
	if title == "" {
		title = base
	}
	o := binary.LittleEndian.AppendUint32(nil, page)
	two := func(n int) { o = binary.LittleEndian.AppendUint16(o, uint16(n)) }
	o = append(o, line(title)+address(g.URL)...)
	two(len(links))
	for _, l := range links {
		o = append(o, address(l)...)
	}
	two(len(used[6]))
	for _, n := range used[6] {
		f := field{Kind: "t"}
		if n >= 0 {
			f = g.Fields[n]
		}
		two(n)
		hint := f.Group
		if hint == "" {
			hint = f.Hint
		}
		for i := range f.Options {
			f.Options[i] = Letters(strings.NewReplacer("\x00", " ", "\n", " ").Replace(f.Options[i]))
		}
		o = append(o, f.Kind[:1]+line(f.Value)+line(hint)+strings.Join(f.Options, "\n")+"\x00"...)
	}
	two(len(used[7]))
	for _, n := range used[7] {
		p := Pic{}
		if n >= 0 {
			p = g.Pics[n]
		}
		k := min(1, picW/float64(max(1, p.W)), picH/float64(max(1, p.H)))
		two(int(math.Round(float64(p.W) * k)))
		two(int(math.Round(float64(p.H) * k)))
		o = append(o, line(p.Alt)...)
	}
	return append(o, text...), used[7]
}

// Deflate is how anything big goes: its size, its check, and then it, packed.
func Deflate(b []byte) []byte {
	var o bytes.Buffer
	o.Write(binary.LittleEndian.AppendUint32(binary.LittleEndian.AppendUint32(nil, uint32(len(b))), crc32.ChecksumIEEE(b)))
	w, _ := flate.NewWriter(&o, 9)
	w.Write(b)
	w.Close()
	return o.Bytes()
}
