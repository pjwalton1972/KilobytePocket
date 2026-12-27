// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"fmt"
	"regexp"
	"strings"
	"unicode/utf8"

	"golang.org/x/net/html"

	"kilobyte.uk/pocketlink/web"
)

const lettersMost = 45000 // of one message

var (
	zero   = regexp.MustCompile("[\u200b-\u200f\u2028-\u202e\u2060\ufeff\u00ad\u034f]+")
	blank  = regexp.MustCompile(`[ \t\r\n\f]+`)
	aLink  = regexp.MustCompile("\\b(?:https?://|www\\.)[^\\s<>\"\u201c\u201d]+[^\\s<>\"\u201c\u201d.,;:!?)\\]'\u2019]|\\b[\\w.+-]+@[\\w-]+(?:\\.[\\w-]+)+\\b")
	bolder = regexp.MustCompile(`font-weight:(bold|[6-9]00)`)
	usual  = regexp.MustCompile(`font-weight:(normal|400)`)
	picEnd = regexp.MustCompile(`(?i)\.(png|jpe?g|gif)$`)
	places = regexp.MustCompile(`(?i)^(https?://|mailto:)`)
)

func set(s string) map[string]bool {
	m := map[string]bool{}
	for _, x := range strings.Fields(s) {
		m[x] = true
	}
	return m
}

var (
	blocks = map[string]string{"h1": "1", "h2": "2", "h3": "3", "h4": "3", "h5": "3", "h6": "3", "tr": "n", "li": "A"}
	skip   = set("script style head title template svg noscript object select textarea")
	empty  = set("br hr img input meta link area base col wbr source embed track param")
)

func init() {
	for t := range set("p div section article header footer table ul ol dl dt dd center address form figure blockquote") {
		blocks[t] = "p"
	}
}

type state struct {
	tag                                   string
	link, bold, pre, quote, lists, hidden int
}

// reader boils HTML down, without running or fetching anything that's in it. The marks are those of web/page.js.
type reader struct {
	state
	out     strings.Builder
	links   []string
	open    []state
	pending string
	space   bool
	linkOut int
	boldOut bool
	size    int
}

func (r *reader) block(k string) {
	if (k == "p" || k == "n") && r.quote > 0 {
		k = "q"
	}
	if !strings.Contains("ABCD123", r.pending) || r.pending == "" || k != "p" && k != "n" {
		if r.pending != "p" || k != "n" {
			r.pending = k
		}
	}
}

func (r *reader) mark() {
	if r.pending != "" {
		if r.linkOut >= 0 {
			r.out.WriteByte(3)
		}
		if r.boldOut {
			r.out.WriteByte(5)
		}
		r.linkOut, r.boldOut, r.space = -1, false, false
		if r.out.Len() > 0 {
			r.out.WriteByte('\n')
		}
		r.out.WriteString("\x01" + r.pending)
		r.pending = ""
	}
	if r.space {
		if r.linkOut >= 0 && r.linkOut != r.link {
			r.out.WriteByte(3)
			r.linkOut = -1
		}
		r.out.WriteByte(' ')
		r.space = false
	}
	if r.linkOut != r.link {
		if r.linkOut >= 0 {
			r.out.WriteByte(3)
		}
		if r.link >= 0 {
			r.out.WriteString("\x02" + web.Mark(r.link))
		}
		r.linkOut = r.link
	}
	if r.boldOut != (r.bold > 0) {
		if r.boldOut = r.bold > 0; r.boldOut {
			r.out.WriteByte(4)
		} else {
			r.out.WriteByte(5)
		}
	}
}

func (r *reader) say(s string) {
	if r.hidden > 0 || r.size > lettersMost {
		return
	}
	if r.pre > 0 {
		for i, l := range strings.Split(strings.ReplaceAll(s, "\r", ""), "\n") {
			if i > 0 {
				r.pending = "c"
			}
			if strings.TrimSpace(l) != "" {
				r.mark()
				r.out.WriteString(clean(strings.ReplaceAll(l, "\t", "    ")))
				r.size += utf8.RuneCountInString(l)
			}
		}
		return
	}
	if s = zero.ReplaceAllString(s, ""); s == "" {
		return
	}
	const ws = " \t\r\n\f"
	lead, trail := strings.IndexByte(ws, s[0]) >= 0, strings.IndexByte(ws, s[len(s)-1]) >= 0
	s = strings.Trim(blank.ReplaceAllString(s, " "), " ")
	if lead {
		r.space = r.pending == ""
	}
	if s == "" || r.pending != "" && strings.Trim(s, "\u00a0") == "" {
		return
	}
	r.mark()
	r.out.WriteString(clean(s))
	r.size += utf8.RuneCountInString(s)
	r.space = trail
}

func (r *reader) start(tag string, a map[string]string) {
	style := strings.ReplaceAll(strings.ToLower(a["style"]), " ", "")
	_, hidden := a["hidden"]
	gone := skip[tag] || hidden || strings.Contains(style, "display:none") || strings.Contains(style, "visibility:hidden") || strings.Contains(style, "max-height:0") ||
		strings.Contains(style+";", "font-size:0;") && (tag == "span" || tag == "div") && strings.Contains(style, "mso")
	if empty[tag] {
		switch tag {
		case "br":
			if r.pre > 0 {
				r.pending = "c"
			} else if r.pending == "" {
				r.block("n")
			}
		case "hr":
			if r.hidden == 0 && r.out.Len() > 0 {
				if r.linkOut >= 0 {
					r.out.WriteByte(3)
				}
				if r.boldOut {
					r.out.WriteByte(5)
				}
				r.linkOut, r.boldOut = -1, false
				r.out.WriteString("\n\x01h")
				r.pending = "p"
			}
		case "img":
			if alt := strings.TrimSpace(clean(a["alt"])); alt != "" && r.link >= 0 && !picEnd.MatchString(alt) {
				if l := []rune(alt); len(l) > 120 {
					alt = string(l[:120])
				}
				r.say(alt)
			}
		}
		return
	}
	was := r.state
	was.tag = tag
	r.open = append(r.open, was)
	if gone {
		r.hidden++
	}
	if tag == "a" {
		if to := strings.TrimSpace(clean(a["href"])); places.MatchString(to) && len(to) < 1400 {
			r.links = append(r.links, to)
			r.link = len(r.links) - 1
		}
	} else if tag == "b" || tag == "strong" || tag == "th" || bolder.MatchString(style) {
		r.bold++
	} else if usual.MatchString(style) {
		r.bold = 0
	}
	switch tag {
	case "pre":
		r.pre++
		r.pending = "c"
	case "blockquote":
		r.quote++
	case "ul", "ol":
		r.lists++
	case "td", "th":
		if r.pending == "" {
			r.say("\u00a0\u00a0")
		}
	}
	if tag == "li" {
		n := min(3, max(0, r.lists-1))
		r.pending = "ABCD"[n : n+1]
	} else if k := blocks[tag]; k != "" {
		r.block(k)
	}
}

func (r *reader) end(tag string) {
	for i := len(r.open) - 1; i >= max(0, len(r.open)-59); i-- {
		if r.open[i].tag != tag {
			continue
		}
		r.state = r.open[i]
		r.open = r.open[:i]
		if tag == "tr" || tag == "li" {
			r.block("n")
		} else if blocks[tag] != "" || tag == "pre" {
			r.block("p")
		}
		return
	}
}

func fromHTML(s string) (string, []string) {
	r := &reader{state: state{link: -1}, pending: "p", linkOut: -1}
	z := html.NewTokenizer(strings.NewReader(s[:min(len(s), 3_000_000)]))
	z.SetMaxBuf(4_000_000)
	for {
		k := z.Next()
		if k == html.ErrorToken {
			break
		}
		t := z.Token()
		switch k {
		case html.TextToken:
			r.say(t.Data)
		case html.StartTagToken, html.SelfClosingTagToken:
			a := map[string]string{}
			for _, x := range t.Attr {
				if _, ok := a[x.Key]; !ok {
					a[x.Key] = x.Val
				}
			}
			r.start(t.Data, a)
			if k == html.SelfClosingTagToken && !empty[t.Data] {
				r.end(t.Data)
			}
		case html.EndTagToken:
			r.end(t.Data)
		}
	}
	if r.linkOut >= 0 {
		r.out.WriteByte(3)
	}
	if r.boldOut {
		r.out.WriteByte(5)
	}
	return r.out.String(), r.links
}

var (
	quoteMark = regexp.MustCompile(`^((?:> ?)+)(.*)$`)
	newLine   = regexp.MustCompile("^(\\s{2,}|[-*\u2022+] |\\d+[.)] |--$|[-=_*]{4,}$|[A-Z][\\w-]{1,20}: )")
)

// fromPlain is plain words, with what was broken up to fit 72 letters put together again.
func fromPlain(text string) (string, []string) {
	var out, links []string
	para, kind, kind0 := "", "p", ""
	flush := func() {
		if para != "" {
			out = append(out, "\x01"+kind+aLink.ReplaceAllStringFunc(para, func(t string) string {
				to := t
				if strings.HasPrefix(t, "www.") {
					to = "http://" + t
				} else if !strings.HasPrefix(t, "http") {
					to = "mailto:" + t
				}
				links = append(links, to)
				return "\x02" + web.Mark(len(links)-1) + t + "\x03"
			}))
		}
		para = ""
	}
	last, gap := 0, true
	for _, l := range strings.Split(zero.ReplaceAllString(strings.ReplaceAll(text, "\r", ""), ""), "\n") {
		k, w := "p", l
		if m := quoteMark.FindStringSubmatch(l); m != nil {
			k, w = "q", m[2]
		}
		w = strings.TrimRight(clean(strings.ReplaceAll(w, "\t", "    ")), " \u00a0")
		if strings.Trim(w, " \u00a0") == "" {
			flush()
			gap, last = true, 0
			continue
		}
		if para != "" && k == kind0 && last > 54 && strings.Contains(para, " ") && !newLine.MatchString(w) {
			para += " " + strings.TrimSpace(w)
		} else {
			flush()
			if kind0, kind, para = k, k, w; k == "q" {
				para = strings.TrimSpace(w)
			} else if !gap {
				kind = "n"
			}
		}
		gap, last = false, utf8.RuneCountInString(w)
	}
	flush()
	return strings.Join(out, "\n"), links
}

type attached struct {
	name    string
	data    []byte
	picture bool
	within  bool // the message shows it itself
}

var usualNames = map[string]string{"message/rfc822": "message.eml", "text/calendar": "invitation.ics", "image/jpeg": "picture.jpg", "image/png": "picture.png", "image/gif": "picture.gif",
	"text/plain": "text.txt", "text/html": "page.html", "application/pdf": "document.pdf"}
var notLetters = regexp.MustCompile(`[^a-z0-9]`)

func nameOf(p *part) string {
	if r := []rune(p.file); len(r) > 0 {
		return string(r[:min(120, len(r))])
	}
	if n := usualNames[p.kind]; n != "" {
		return n
	}
	e := notLetters.ReplaceAllString(p.kind[strings.LastIndexByte(p.kind, '/')+1:], "")
	return "file." + e[:min(4, len(e))]
}

type message struct {
	*part
	body  string
	links []string
	files []attached
}

var linkMark = regexp.MustCompile("(?s)\x02(...)")
var nothing = "\x01pn\n "

// boil is what's in a message: its body in marks, its links, and what's attached. whole: or only its start could be fetched.
func boil(raw []byte, whole bool) *message {
	m := &message{part: parse(raw, "text/plain", 0)}
	type text struct {
		body  string
		links []string
	}
	var texts []text
	var walk func(p *part)
	walk = func(p *part) {
		if p.kids != nil {
			if p.kind != "multipart/alternative" {
				for _, k := range p.kids {
					walk(k)
				}
				return
			}
			var best, plain *part
			for _, k := range p.kids {
				if k.kind == "text/html" || k.kids != nil {
					best = k
				} else if k.kind == "text/plain" && plain == nil {
					plain = k
				}
			}
			if best == nil {
				best = plain
			}
			if best != nil {
				n := len(texts)
				walk(best)
				said := ""
				for _, t := range texts[n:] {
					said += t.body
				}
				if strings.Trim(said, nothing) == "" && plain != nil && plain != best { // some put nothing in one of them
					texts = texts[:n]
					walk(plain)
				}
			}
			for _, k := range p.kids {
				if k.kind == "text/calendar" {
					walk(k)
				}
			}
			return
		}
		isText := p.kind == "text/plain" || p.kind == "text/html"
		if isText && p.how != "attachment" && (p.file == "" || len(texts) == 0) {
			w := words(p.body, p.params["charset"])
			var t text
			if p.kind == "text/html" {
				t.body, t.links = fromHTML(w)
			} else {
				t.body, t.links = fromPlain(web.Short(w, 200000))
			}
			texts = append(texts, t)
			return
		}
		switch p.kind {
		case "application/pgp-signature", "application/pkcs7-signature", "message/delivery-status":
			return
		}
		pic := map[string]bool{"image/jpeg": true, "image/png": true, "image/gif": true, "image/webp": true, "image/bmp": true}[p.kind]
		m.files = append(m.files, attached{nameOf(p), p.body, pic, p.get("Content-ID") != "" && p.how != "attachment"})
	}
	walk(m.part)
	var body []string
	for _, t := range texts {
		at := len(m.links)
		m.links = append(m.links, t.links...)
		if t.body == "" {
			continue
		}
		if at > 0 {
			t.body = linkMark.ReplaceAllStringFunc(t.body, func(s string) string {
				n := 0
				for _, c := range []byte(s[1:]) {
					n = n<<6 | int(c-48)&63
				}
				return "\x02" + web.Mark(n+at)
			})
		}
		body = append(body, t.body)
	}
	m.body = strings.Join(body, "\n")
	if r := []rune(m.body); len(r) > lettersMost {
		cut := lettersMost
		for i := cut - 1; i > 1000; i-- {
			if r[i] == '\n' {
				cut = i
				break
			}
		}
		m.body = string(r[:cut]) + "\n\x01p\x04(There\u2019s more of it, but it\u2019s too long for a Psion.)\x05"
	}
	if !whole {
		m.body += "\n\x01p\x04(It\u2019s too big to fetch, so what\u2019s attached isn\u2019t here.)\x05"
	}
	return m
}

// page is the same as web.Pack wants it, with what's attached at the end, and how many things that is.
func (m *message) page() (*web.Got, int) {
	g := &web.Got{Title: strings.TrimSpace(decoded(m.get("Subject"))), URL: "mail:", Links: m.links, Body: m.body}
	if g.Title == "" {
		g.Title = "No subject"
	}
	if g.Body == "" {
		g.Body = "\x01p\x04(There are no words in it.)\x05"
	}
	n, shown := 0, 0
	for i, f := range m.files {
		if f.within && len(f.data) < 6000 { // the little pictures in signatures
			continue
		}
		if shown++; shown > 40 {
			break
		}
		if shown == 1 {
			g.Body += "\n\x01h\n\x013With it"
		}
		if !f.within {
			n++
		}
		link := func(kind, words string) string {
			g.Links = append(g.Links, fmt.Sprintf("%s:%d", kind, i))
			return "\x02" + web.Mark(len(g.Links)-1) + words + "\x03"
		}
		g.Body += fmt.Sprintf("\n\x01A%s (%s) ", clean(f.name), web.HowBig(int64(len(f.data))))
		if f.picture {
			g.Body += link("mailpic", "See it") + "  "
		}
		if len(f.data) <= web.FileMost {
			g.Body += link("mailfile", "Put it on the card")
		} else {
			g.Body += "(too big for the card)"
		}
	}
	return g, n
}
