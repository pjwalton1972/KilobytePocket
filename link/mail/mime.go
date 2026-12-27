// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package mail is email for a Psion: this signs in to the accounts (IMAP to read, SMTP to send, both always encrypted), so that the
// Psion never has their passwords, and boils each message down to what it can show.
package mail

import (
	"bytes"
	"encoding/base64"
	"io"
	"mime"
	"net/url"
	"regexp"
	"strings"
	"unicode/utf8"

	"golang.org/x/text/encoding/charmap"
	"golang.org/x/text/encoding/htmlindex"

	"kilobyte.uk/pocketlink/web"
)

type Trouble = web.Trouble

var controls = regexp.MustCompile(`[\x00-\x1f\x7f-\x{9f}]+`)

func clean(s string) string { return controls.ReplaceAllString(s, " ") }

// words is what bytes say, in whatever alphabet they claim to be, or failing that in a likely one.
func words(b []byte, set string) string {
	set = strings.ToLower(strings.TrimSpace(set))
	if set == "" || set == "utf-8" || set == "utf8" || set == "us-ascii" {
		if utf8.Valid(b) {
			return string(b)
		}
	} else if e, err := htmlindex.Get(set); err == nil {
		if o, err := e.NewDecoder().Bytes(b); err == nil {
			return string(o)
		}
	} else if utf8.Valid(b) {
		return string(b)
	}
	o, _ := charmap.Windows1252.NewDecoder().Bytes(b)
	return string(o)
}

var decoder = mime.WordDecoder{CharsetReader: func(set string, r io.Reader) (io.Reader, error) {
	b, err := io.ReadAll(r)
	return strings.NewReader(words(b, set)), err
}}

var encodedWord = regexp.MustCompile(`=\?[^?\s]+\?[bBqQ]\?[^?]*\?=`)

// decoded is a header as a person would read it.
func decoded(s string) string {
	if !utf8.ValidString(s) {
		s = words([]byte(s), "")
	}
	if strings.Contains(s, "=?") {
		if o, err := decoder.DecodeHeader(s); err == nil {
			s = o
		} else { // each that can be
			s = encodedWord.ReplaceAllStringFunc(s, func(w string) string {
				if o, err := decoder.Decode(w); err == nil {
					return o
				}
				return w
			})
		}
	}
	return clean(s)
}

type part struct {
	head   map[string][]string
	kind   string // text/plain, say
	params map[string]string
	how    string // attachment or inline
	file   string // its name, if it has one
	kids   []*part
	body   []byte // decoded
}

func (p *part) get(k string) string {
	if l := p.head[strings.ToLower(k)]; len(l) > 0 {
		return l[0]
	}
	return ""
}

var param = regexp.MustCompile(`;\s*([\w*-]+)\s*=\s*("[^"]*"?|[^;\s]*)`)

// media is what a header with more after a semicolon says, however badly it's put.
func media(s string) (string, map[string]string) {
	k, p, err := mime.ParseMediaType(s)
	if err == nil {
		return k, p
	}
	k, _, _ = strings.Cut(s, ";")
	p = map[string]string{}
	for _, m := range param.FindAllStringSubmatch(s, 50) {
		n := strings.ToLower(m[1])
		v := strings.Trim(m[2], `"`)
		if strings.HasSuffix(n, "*") {
			n = strings.TrimSuffix(n, "*")
			if a := strings.SplitN(v, "'", 3); len(a) == 3 {
				if u, err := url.PathUnescape(a[2]); err == nil {
					v = words([]byte(u), a[0])
				}
			}
		}
		if p[n] == "" {
			p[n] = v
		}
	}
	return strings.ToLower(strings.TrimSpace(k)), p
}

func parse(b []byte, usual string, depth int) *part {
	p := &part{head: map[string][]string{}, params: map[string]string{}}
	last := ""
	for len(b) > 0 {
		l, rest, _ := bytes.Cut(b, []byte("\n"))
		l = bytes.TrimRight(l, "\r")
		if len(l) == 0 {
			b = rest
			break
		}
		if (l[0] == ' ' || l[0] == '\t') && last != "" {
			h := p.head[last]
			h[len(h)-1] += " " + strings.TrimLeft(string(l), " \t")
		} else if k, v, ok := bytes.Cut(l, []byte(":")); ok && !bytes.ContainsAny(k, " \t") && len(k) > 0 {
			last = strings.ToLower(string(k))
			p.head[last] = append(p.head[last], strings.TrimSpace(string(v)))
		} else if !bytes.HasPrefix(l, []byte("From ")) {
			break // it isn't one, so the words have begun
		}
		b = rest
	}
	if p.kind = usual; p.get("Content-Type") != "" {
		p.kind, p.params = media(p.get("Content-Type"))
	}
	if !strings.Contains(p.kind, "/") {
		p.kind = "text/plain"
	}
	var d map[string]string
	if s := p.get("Content-Disposition"); s != "" {
		p.how, d = media(s)
	}
	if p.file = d["filename"]; p.file == "" {
		p.file = p.params["name"]
	}
	p.file = strings.TrimSpace(decoded(p.file))
	if e := p.params["boundary"]; strings.HasPrefix(p.kind, "multipart/") && e != "" && depth < 20 {
		usual = "text/plain"
		if p.kind == "multipart/digest" {
			usual = "message/rfc822"
		}
		for _, k := range pieces(b, "--"+e) {
			p.kids = append(p.kids, parse(k, usual, depth+1))
		}
		if p.kids != nil {
			return p
		}
	}
	if strings.HasPrefix(p.kind, "multipart/") {
		p.kind = "text/plain"
	}
	switch strings.ToLower(strings.TrimSpace(p.get("Content-Transfer-Encoding"))) {
	case "base64":
		b = unbase(b)
	case "quoted-printable":
		b = unquote(b)
	}
	p.body = b
	return p
}

// pieces are what's between the lines that divide a message up.
func pieces(b []byte, line string) (l [][]byte) {
	from := -1
	for at := 0; at < len(b); {
		end := len(b)
		if i := bytes.IndexByte(b[at:], '\n'); i >= 0 {
			end = at + i + 1
		}
		if t := bytes.TrimRight(b[at:end], " \t\r\n"); bytes.HasPrefix(t, []byte(line)) && (len(t) == len(line) || string(t[len(line):]) == "--") {
			if from >= 0 {
				k := b[from:at]
				k = bytes.TrimSuffix(k, []byte("\n"))
				l = append(l, bytes.TrimSuffix(k, []byte("\r")))
			}
			if from = end; len(t) > len(line) {
				return l
			}
		}
		at = end
	}
	if from >= 0 && from < len(b) {
		l = append(l, b[from:])
	}
	return l
}

func unbase(b []byte) []byte {
	b = bytes.Map(func(c rune) rune {
		if c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '+' || c == '/' {
			return c
		}
		return -1
	}, b)
	if len(b)%4 == 1 {
		b = b[:len(b)-1]
	}
	o := make([]byte, base64.RawStdEncoding.DecodedLen(len(b)))
	n, _ := base64.RawStdEncoding.Decode(o, b)
	return o[:n]
}

func unquote(b []byte) []byte {
	hex := func(c byte) int { return strings.IndexByte("0123456789ABCDEF", c&^(c>>1&0x20)) }
	o := make([]byte, 0, len(b))
	for i := 0; i < len(b); i++ {
		if b[i] != '=' {
			o = append(o, b[i])
			continue
		}
		if i+2 < len(b) && hex(b[i+1]) >= 0 && hex(b[i+2]) >= 0 {
			o = append(o, byte(hex(b[i+1])<<4|hex(b[i+2])))
			i += 2
			continue
		}
		k := i + 1
		for k < len(b) && (b[k] == ' ' || b[k] == '\t' || b[k] == '\r') {
			k++
		}
		if k < len(b) && b[k] == '\n' {
			i = k // the line goes on
		} else if k < len(b) {
			o = append(o, '=')
		} else {
			i = k
		}
	}
	return o
}

type person struct{ name, address string }

func (p person) String() string {
	if p.name != "" {
		return p.name + " <" + p.address + ">"
	}
	return p.address
}

// people are who's in a header, however it's put.
func people(s string) (l []person) {
	var one strings.Builder
	quoted, angle, comment := false, false, 0
	var name, address string
	done := func() {
		t := strings.TrimSpace(one.String())
		one.Reset()
		p := person{strings.TrimSpace(name), strings.TrimSpace(address)}
		if address == "" && t != "" {
			p.address = t
			if !strings.Contains(t, "@") {
				p = person{name: t}
			}
		}
		name, address, angle = "", "", false
		if p.address != "" || p.name != "" {
			p.name = strings.TrimSpace(decoded(p.name))
			l = append(l, p)
		}
	}
	group := false
	for i := 0; i < len(s) && len(l) < 100; i++ {
		c := s[i]
		switch {
		case c == '\\' && i+1 < len(s) && (quoted || comment > 0):
			if i++; comment == 0 {
				one.WriteByte(s[i])
			}
		case comment > 0:
			if c == '(' {
				comment++
			} else if c == ')' {
				comment--
			}
		case c == '"':
			quoted = !quoted
		case quoted:
			one.WriteByte(c)
		case c == '(':
			comment++
		case c == '<':
			name, angle = one.String(), true
			one.Reset()
		case c == '>' && angle:
			address, angle = one.String(), false
			one.Reset()
		case c == ',' || c == ';':
			done()
			if c == ';' {
				group = false
			}
		case c == ':' && !angle && !group:
			group = true
			one.Reset()
		default:
			one.WriteByte(c)
		}
	}
	if angle {
		address = one.String()
		one.Reset()
	}
	done()
	return l
}
