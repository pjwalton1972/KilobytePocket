// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"io"
	"mime/quotedprintable"
	"regexp"
	"sort"
	"strings"
	"unicode"
	"unicode/utf8"
)

// The Psion leaves any line of a card that it hasn't changed just as it was, so what's been changed there is which lines are different.

// noUse are lines that a Psion has no use for, or no room.
var noUse = map[string]bool{"PHOTO": true, "LOGO": true, "SOUND": true, "KEY": true, "PRODID": true, "REV": true, "X-IMAGEHASH": true, "X-IMAGETYPE": true, "X-SHARED-PHOTO-DISPLAY-PREF": true, "X-ABADR": true, "IMAGE": true, "IMAGEURI": true}

// single are those that there's only ever one of.
var single = map[string]bool{"FN": true, "N": true, "ORG": true, "BDAY": true, "NOTE": true, "TITLE": true, "NICKNAME": true, "ANNIVERSARY": true, "GENDER": true, "ROLE": true, "UID": true, "VERSION": true}

func useful(l line) bool { return !noUse[l.name] && len(l.raw) < 4000 }

func cards(all []*part) (l []*part) {
	for _, p := range all {
		if p.name == "VCARD" {
			l = append(l, p)
		}
	}
	return l
}

// group says whether it's a list of people, and not one.
func group(c *part) bool {
	for _, l := range c.lines {
		if (l.name == "KIND" || l.name == "X-ADDRESSBOOKSERVER-KIND") && strings.EqualFold(strings.TrimSpace(l.value), "group") {
			return true
		}
	}
	return false
}

// cardForPsion is what of a card goes there. id is for those that haven't got one.
func cardForPsion(c *part, id string) *part {
	p := &part{name: "VCARD"}
	for _, l := range c.lines {
		if useful(l) {
			p.lines = append(p.lines, l)
		}
	}
	if p.get("UID") == "" {
		p.drop("UID")
		p.lines = append(p.lines, newLine("UID", "", id))
	}
	return p
}

// raws are a card's lines, to compare: their order doesn't matter.
func raws(c *part) []string {
	var l []string
	for _, x := range c.lines {
		if useful(x) && x.name != "UID" && x.name != "VERSION" {
			l = append(l, x.raw)
		}
	}
	sort.Strings(l)
	return l
}

func equal(a, b []string) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

// less is what's in a and not in b, allowing for there being more than one the same.
func less(a, b []string) (l []string) {
	n := map[string]int{}
	for _, s := range b {
		n[s]++
	}
	for _, s := range a {
		if n[s] > 0 {
			n[s]--
		} else {
			l = append(l, s)
		}
	}
	return l
}

// changeCard makes the address book's own card have what's been changed on the Psion. kept: something had been changed on both, and
// what's in the address book stayed.
func changeCard(c *part, was, now []string) (kept bool) {
	gone, come := less(was, now), less(now, was)
	missing := map[string]bool{} // of the single ones, those that were taken off or changed here, and there too
	for _, s := range gone {
		found := false
		for i := range c.lines {
			if c.lines[i].raw == s {
				c.lines = append(c.lines[:i:i], c.lines[i+1:]...)
				found = true
				break
			}
		}
		if l := parseLine(s); !found && single[l.name] {
			missing[l.name] = true
		}
	}
	for _, s := range come {
		l := parseLine(s)
		if single[l.name] {
			if o := c.find(l.name); o != nil {
				kept = kept || missing[l.name] || o.raw != s
				continue
			}
		}
		if have(c, l) {
			continue
		}
		c.lines = append(c.lines, l)
	}
	return kept
}

func digits(s string) string {
	s = strings.Map(func(r rune) rune {
		if r >= '0' && r <= '9' {
			return r
		}
		return -1
	}, s)
	if len(s) > 9 { // +44 1632... is 01632...
		s = s[len(s)-9:]
	}
	return s
}

// have says whether there's something that comes to the same.
func have(c *part, l line) bool {
	for _, o := range c.lines {
		if o.name != l.name {
			continue
		}
		switch l.name {
		case "TEL":
			if digits(o.value) == digits(l.value) {
				return true
			}
		default:
			if strings.EqualFold(strings.TrimSpace(o.value), strings.TrimSpace(l.value)) {
				return true
			}
		}
	}
	return false
}

func called(c *part) string {
	s := strings.TrimSpace(unescape(c.get("FN")))
	if s == "" {
		n := strings.Split(c.get("N"), ";")
		if len(n) > 1 {
			s = strings.TrimSpace(unescape(n[1]) + " " + unescape(n[0]))
		} else {
			s = strings.TrimSpace(unescape(n[0]))
		}
	}
	if s == "" {
		s = strings.TrimSpace(strings.ReplaceAll(unescape(c.get("ORG")), ";", " "))
	}
	if s == "" {
		s = c.get("EMAIL")
	}
	return strings.Join(strings.Fields(s), " ")
}

// samePerson is for the first time that two address books meet: the same name, if it's
// a whole one, or else nothing that says that they're two people. (Whatever's in either is kept.)
func samePerson(a, b *part) bool {
	if !strings.EqualFold(called(a), called(b)) || called(a) == "" {
		return false
	}
	if strings.Contains(called(a), " ") {
		return true
	}
	any, both := false, false
	for _, x := range a.lines {
		if x.name != "TEL" && x.name != "EMAIL" {
			continue
		}
		for _, y := range b.lines {
			if x.name == y.name {
				both = true
				any = any || x.name == "TEL" && digits(x.value) == digits(y.value) || strings.EqualFold(strings.TrimSpace(x.value), strings.TrimSpace(y.value))
			}
		}
	}
	return any || !both
}

// addFrom puts whatever b has and c hasn't in c.
func addFrom(c, b *part) (changed bool) {
	for _, l := range b.lines {
		if !useful(l) || l.name == "UID" || l.name == "VERSION" || single[l.name] && c.find(l.name) != nil || have(c, l) || strings.HasPrefix(l.name, "X-") {
			continue
		}
		c.lines = append(c.lines, l)
		changed = true
	}
	return changed
}

var oldKinds = regexp.MustCompile(`(?i);(ENCODING=[^;:]*|CHARSET=[^;:]*|QUOTED-PRINTABLE|BASE64|8BIT)`)

// modern makes a card that's as old as version 2.1 into one that an address book will have. It's given the text, as those fold
// differently.
func modern(s string) string {
	var out []string
	l := strings.Split(strings.ReplaceAll(s, "\r\n", "\n"), "\n")
	for i := 0; i < len(l); i++ {
		x := parseLine(l[i])
		big := strings.ToUpper(x.params)
		if !strings.Contains(big, "QUOTED-PRINTABLE") {
			out = append(out, l[i])
			continue
		}
		v := x.value
		for strings.HasSuffix(v, "=") && i+1 < len(l) {
			i++
			v = v[:len(v)-1] + l[i]
		}
		b, _ := io.ReadAll(quotedprintable.NewReader(strings.NewReader(v)))
		t := string(b)
		if !utf8.ValidString(t) {
			r := make([]rune, len(b))
			for k, c := range b {
				r[k] = rune(c)
			}
			t = string(r)
		}
		t = strings.NewReplacer("\r\n", `\n`, "\n", `\n`, ",", `\,`).Replace(t)
		if x.name != "N" && x.name != "ADR" && x.name != "ORG" {
			t = strings.ReplaceAll(t, ";", `\;`)
		}
		out = append(out, x.name+oldKinds.ReplaceAllString(x.params, "")+":"+t)
	}
	for i, s := range out { // ;HOME;VOICE is ;TYPE=HOME;TYPE=VOICE
		x := parseLine(s)
		if strings.EqualFold(x.name, "VERSION") {
			out[i] = "VERSION:3.0"
			continue
		}
		if x.params == "" || strings.HasPrefix(s, " ") {
			continue
		}
		p := strings.Split(x.params[1:], ";")
		for k, q := range p {
			if q != "" && !strings.Contains(q, "=") {
				p[k] = "TYPE=" + q
			}
		}
		out[i] = x.name + ";" + strings.Join(p, ";") + ":" + x.value
	}
	return strings.Join(out, "\r\n")
}

func plain(s string) string {
	return strings.Map(func(r rune) rune {
		if unicode.IsControl(r) {
			return ' '
		}
		return r
	}, s)
}
