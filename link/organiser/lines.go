// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package organiser keeps a Psion's diary and contacts the same as calendars and address books elsewhere, which are got at by CalDAV and
// CardDAV. The Psion's are the files that its own programs use, so it needs know nothing of this.
//
// Nothing is thrown away on a guess. What each side had last time is remembered, so what's changed on each is known; where both have
// changed the same thing, both are kept.
package organiser

import (
	"strings"
	"unicode/utf8"
)

// line is one of a calendar's or a card's: GROUP.NAME;PARAMETERS:value.
type line struct {
	name   string // in capitals, without the group
	params string // from the first semicolon, as it was
	value  string
	raw    string // all of it, unfolded
}

func parseLine(s string) line {
	l := line{raw: s}
	quoted, semi, colon := false, -1, -1
	for i := 0; i < len(s); i++ {
		switch {
		case s[i] == '"':
			quoted = !quoted
		case quoted:
		case s[i] == ';' && semi < 0:
			semi = i
		case s[i] == ':':
			colon = i
		}
		if colon >= 0 {
			break
		}
	}
	if colon < 0 {
		colon = len(s)
	} else {
		l.value = s[colon+1:]
	}
	if semi < 0 {
		semi = colon
	}
	l.name, l.params = strings.ToUpper(s[:semi]), s[semi:colon]
	if i := strings.LastIndexByte(l.name, '.'); i >= 0 {
		l.name = l.name[i+1:]
	}
	return l
}

func newLine(name, params, value string) line { return parseLine(name + params + ":" + value) }

// param is one of its parameters' values.
func (l line) param(name string) string {
	quoted, from := false, 0
	s := strings.TrimPrefix(l.params, ";")
	for i := 0; i <= len(s); i++ {
		if i < len(s) && s[i] == '"' {
			quoted = !quoted
		}
		if i == len(s) || s[i] == ';' && !quoted {
			if k, v, ok := strings.Cut(s[from:i], "="); ok && strings.EqualFold(k, name) {
				return strings.Trim(v, `"`)
			}
			from = i + 1
		}
	}
	return ""
}

// unfold puts lines that were too long back together.
func unfold(s string) (l []line) {
	s = strings.TrimPrefix(s, "\ufeff")
	var b strings.Builder
	any := false
	end := func() {
		if any && strings.TrimSpace(b.String()) != "" {
			l = append(l, parseLine(b.String()))
		}
		b.Reset()
		any = false
	}
	for len(s) > 0 {
		i := strings.IndexByte(s, '\n')
		one := s
		if i >= 0 {
			one, s = s[:i], s[i+1:]
		} else {
			s = ""
		}
		one = strings.TrimSuffix(one, "\r")
		if any && len(one) > 0 && (one[0] == ' ' || one[0] == '\t') {
			b.WriteString(one[1:])
			continue
		}
		end()
		b.WriteString(one)
		any = true
	}
	end()
	return l
}

func fold(b *strings.Builder, s string) {
	for room := 74; len(s) > room; room = 73 {
		n := room
		for n > 0 && !utf8.RuneStart(s[n]) {
			n--
		}
		if n == 0 {
			n = room
		}
		b.WriteString(s[:n])
		b.WriteString("\r\n ")
		s = s[n:]
	}
	b.WriteString(s)
	b.WriteString("\r\n")
}

// part is something between a BEGIN and an END, and it can have others in it.
type part struct {
	name  string
	lines []line
	parts []*part
}

// parse has everything in a file, which there may be several of. What's outside any is lost.
func parse(s string) (l []*part) {
	var open []*part
	for _, x := range unfold(s) {
		switch x.name {
		case "BEGIN":
			p := &part{name: strings.ToUpper(strings.TrimSpace(x.value))}
			if n := len(open); n > 0 {
				open[n-1].parts = append(open[n-1].parts, p)
			} else {
				l = append(l, p)
			}
			open = append(open, p)
		case "END":
			if n := len(open); n > 0 {
				open = open[:n-1]
			}
		default:
			if n := len(open); n > 0 {
				open[n-1].lines = append(open[n-1].lines, x)
			}
		}
	}
	return l
}

func (p *part) write(b *strings.Builder) {
	b.WriteString("BEGIN:" + p.name + "\r\n")
	for _, l := range p.lines {
		fold(b, l.raw)
	}
	for _, q := range p.parts {
		q.write(b)
	}
	b.WriteString("END:" + p.name + "\r\n")
}

func (p *part) String() string { var b strings.Builder; p.write(&b); return b.String() }

func (p *part) find(name string) *line {
	for i := range p.lines {
		if p.lines[i].name == name {
			return &p.lines[i]
		}
	}
	return nil
}

func (p *part) get(name string) string {
	if l := p.find(name); l != nil {
		return l.value
	}
	return ""
}

func (p *part) drop(names ...string) {
	l := p.lines[:0]
	for _, x := range p.lines {
		keep := true
		for _, n := range names {
			keep = keep && x.name != n
		}
		if keep {
			l = append(l, x)
		}
	}
	p.lines = l
}

// set changes the first there is, or adds one.
func (p *part) set(l line) {
	if o := p.find(l.name); o != nil {
		*o = l
	} else {
		p.lines = append(p.lines, l)
	}
}

func (p *part) copy() *part {
	c := &part{name: p.name, lines: append([]line{}, p.lines...)}
	for _, q := range p.parts {
		c.parts = append(c.parts, q.copy())
	}
	return c
}

var escaper = strings.NewReplacer(`\`, `\\`, ",", `\,`, ";", `\;`, "\r", "", "\n", `\n`)

func escape(s string) string { return escaper.Replace(s) }

func unescape(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' || i+1 == len(s) {
			b.WriteByte(s[i])
			continue
		}
		if i++; s[i]|32 == 'n' {
			b.WriteByte('\n')
		} else {
			b.WriteByte(s[i])
		}
	}
	return b.String()
}
