// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"bufio"
	"crypto/tls"
	"encoding/base64"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"unicode/utf16"
)

const wholeMost = 30 << 20 // bigger than this, only a message's start is fetched

// imap is one sign-in, to read.
type imap struct {
	c    net.Conn
	r    *bufio.Reader
	n    int
	caps map[string]bool
	seen string // its certificate's fingerprint
}

// row is something that the server says: its own words, and whatever it sent as it is, which has \x00 in its place there.
type row struct {
	text string
	raw  [][]byte
}

func (m *imap) row() (r row, err error) {
	var t strings.Builder
	for {
		l, err := m.r.ReadString('\n')
		if err != nil {
			return r, err
		}
		l = strings.TrimRight(l, "\r\n")
		if t.Len()+len(l) > 20<<20 {
			return r, saidNo("too much")
		}
		if i := strings.LastIndexByte(l, '{'); i >= 0 && strings.HasSuffix(l, "}") {
			if n, err := strconv.Atoi(strings.TrimSuffix(l[i+1:len(l)-1], "+")); err == nil && n >= 0 {
				if n > wholeMost+1<<20 {
					return r, saidNo("too much")
				}
				t.WriteString(l[:i] + "\x00")
				b := make([]byte, n)
				if _, err := io.ReadFull(m.r, b); err != nil {
					return r, err
				}
				r.raw = append(r.raw, b)
				continue
			}
		}
		t.WriteString(l)
		r.text = t.String()
		return r, nil
	}
}

// do has it do something, and is all that it says about it. It's an error if it won't.
func (m *imap) do(s string) ([]row, error) { return m.doWith(s, nil) }

func (m *imap) doWith(s string, more func(string) string) (l []row, err error) {
	m.n++
	tag := fmt.Sprintf("P%d", m.n)
	if _, err := io.WriteString(m.c, tag+" "+s+"\r\n"); err != nil {
		return nil, err
	}
	for {
		r, err := m.row()
		if err != nil {
			return nil, err
		}
		if strings.HasPrefix(r.text, "+") && more != nil {
			if _, err := io.WriteString(m.c, more(r.text)+"\r\n"); err != nil {
				return nil, err
			}
			more = nil
		} else if a, ok := strings.CutPrefix(r.text, tag+" "); ok {
			if strings.HasPrefix(strings.ToUpper(a), "OK") {
				return append(l, row{text: a}), nil
			}
			_, a, _ = strings.Cut(a, " ")
			return l, saidNo(a)
		} else if a, ok := strings.CutPrefix(r.text, "* "); ok {
			r.text = a
			l = append(l, r)
		}
	}
}

var capability = regexp.MustCompile(`(?i)CAPABILITY ([^\]]*)`)

func (m *imap) capabilities() error {
	l, err := m.do("CAPABILITY")
	if err != nil {
		return err
	}
	m.caps = map[string]bool{}
	for _, r := range l {
		if x := capability.FindStringSubmatch(r.text); x != nil {
			for _, c := range strings.Fields(strings.ToUpper(x[1])) {
				m.caps[c] = true
			}
		}
	}
	return nil
}

func quote(s string) string {
	return `"` + strings.NewReplacer(`\`, `\\`, `"`, `\"`, "\r", "", "\n", "").Replace(s) + `"`
}

func signIn(a *Account) (*imap, error) {
	c, err := dial(a.IMAP)
	if err != nil {
		return nil, err
	}
	m := &imap{c: c}
	fail := func(err error) (*imap, error) { m.c.Close(); return nil, err }
	secure := func() error {
		t := tls.Client(m.c, security(a.IMAP.Host, a.IMAPPin, &m.seen))
		if err := t.Handshake(); err != nil {
			return err
		}
		m.c, m.r = t, bufio.NewReaderSize(t, 1<<16)
		return nil
	}
	plain := a.IMAP.Port == 143
	if plain {
		m.r = bufio.NewReader(c)
	} else if err := secure(); err != nil {
		return fail(err)
	}
	if r, err := m.row(); err != nil {
		return fail(err)
	} else if !strings.HasPrefix(r.text, "* OK") {
		return fail(saidNo(strings.TrimPrefix(r.text, "* ")))
	}
	if err := m.capabilities(); err != nil {
		return fail(err)
	}
	if plain {
		if !m.caps["STARTTLS"] {
			return fail(noEncryption(a.IMAP.Host))
		}
		if _, err := m.do("STARTTLS"); err != nil {
			return fail(err)
		}
		if m.r.Buffered() > 0 { // someone's put more in, before it was encrypted
			return fail(saidNo("something that it shouldn't have"))
		}
		if err := secure(); err != nil {
			return fail(err)
		}
		if err := m.capabilities(); err != nil {
			return fail(err)
		}
	}
	if m.caps["AUTH=PLAIN"] {
		_, err = m.doWith("AUTHENTICATE PLAIN", func(string) string {
			return base64.StdEncoding.EncodeToString([]byte("\x00" + a.User + "\x00" + a.Password)) // which any letters can be in
		})
	} else {
		_, err = m.do("LOGIN " + quote(a.User) + " " + quote(a.Password))
	}
	if _, ok := err.(saidNo); ok {
		return fail(refused(a))
	} else if err != nil {
		return fail(err)
	}
	// What it can do may be more, once it knows who's asking.
	if err := m.capabilities(); err != nil {
		return fail(err)
	}
	return m, nil
}

func (m *imap) logout() { m.do("LOGOUT"); m.c.Close() }

// ---- folders' names, which IMAP writes in a way of its own

func toUTF7(s string) string {
	var o strings.Builder
	var odd []rune
	flush := func() {
		if odd != nil {
			var b []byte
			for _, u := range utf16.Encode(odd) {
				b = binary.BigEndian.AppendUint16(b, u)
			}
			o.WriteString("&" + strings.ReplaceAll(base64.RawStdEncoding.EncodeToString(b), "/", ",") + "-")
			odd = nil
		}
	}
	for _, c := range s {
		if c < ' ' || c > '~' {
			odd = append(odd, c)
			continue
		}
		flush()
		if o.WriteRune(c); c == '&' {
			o.WriteByte('-')
		}
	}
	flush()
	return o.String()
}

var shifted = regexp.MustCompile(`&([^-]*)-`)

func fromUTF7(s string) string {
	return shifted.ReplaceAllStringFunc(s, func(t string) string {
		if t == "&-" {
			return "&"
		}
		b, err := base64.RawStdEncoding.DecodeString(strings.ReplaceAll(t[1:len(t)-1], ",", "/"))
		if err != nil || len(b)%2 != 0 {
			return t
		}
		u := make([]uint16, len(b)/2)
		for i := range u {
			u[i] = binary.BigEndian.Uint16(b[i*2:])
		}
		return string(utf16.Decode(u))
	})
}

func box(s string) string { return quote(toUTF7(s)) }

type folder struct{ name, flags string }

var (
	listed    = regexp.MustCompile(`(?s)^LIST \(([^)]*)\) (?:"(?:\\.|[^"\\])*"|NIL) (.*)$`)
	unescaped = regexp.MustCompile(`\\(.)`)
)

// folders has their names, and what each is for if the server says: \trash and the like.
func (m *imap) folders() ([]folder, error) {
	l, err := m.do(`LIST "" "*"`)
	if err != nil {
		return nil, err
	}
	var o []folder
	for _, r := range l {
		x := listed.FindStringSubmatch(r.text)
		if x == nil {
			continue
		}
		f, n := strings.ToLower(x[1]), x[2]
		if strings.Contains(f, `\noselect`) || strings.Contains(f, `\nonexistent`) {
			continue
		}
		if n == "\x00" && len(r.raw) > 0 {
			n = string(r.raw[len(r.raw)-1])
		} else if strings.HasPrefix(n, `"`) && len(n) > 1 {
			n = unescaped.ReplaceAllString(n[1:len(n)-1], "$1")
		}
		o = append(o, folder{fromUTF7(n), f})
	}
	return o, nil
}

// special is the folder that's for something, or none.
func special(all []folder, what string, names ...string) string {
	for _, f := range all {
		if strings.Contains(f.flags+" ", `\`+what+" ") {
			return f.name
		}
	}
	for _, n := range names {
		for _, k := range []string{n, "inbox." + n, "inbox/" + n} {
			for _, f := range all {
				if strings.ToLower(f.name) == k {
					return f.name
				}
			}
		}
	}
	return ""
}

var (
	exists   = regexp.MustCompile(`^(\d+) EXISTS`)
	validity = regexp.MustCompile(`UIDVALIDITY (\d+)`)
	uidIs    = regexp.MustCompile(`\bUID (\d+)`)
	sizeIs   = regexp.MustCompile(`RFC822\.SIZE (\d+)`)
	flagsAre = regexp.MustCompile(`FLAGS \(([^)]*)\)`)
	dateIs   = regexp.MustCompile(`INTERNALDATE "([^"]*)"`)
	fetched  = regexp.MustCompile(`^\d+ FETCH `)
)

func (m *imap) choose(f string, change bool) (total int, valid uint32, err error) {
	how := "EXAMINE "
	if change {
		how = "SELECT "
	}
	l, err := m.do(how + box(f))
	if _, ok := err.(saidNo); ok {
		if change {
			return m.choose(f, false)
		}
		return 0, 0, Trouble("There\u2019s no folder called " + f + " any more")
	} else if err != nil {
		return 0, 0, err
	}
	valid = 1
	for _, r := range l {
		if x := exists.FindStringSubmatch(r.text); x != nil {
			total, _ = strconv.Atoi(x[1])
		}
		if x := validity.FindStringSubmatch(r.text); x != nil {
			v, _ := strconv.ParseUint(x[1], 10, 32)
			valid = uint32(v)
		}
	}
	return total, valid, nil
}

func (m *imap) search(what string) ([]uint32, error) {
	l, err := m.do("UID SEARCH " + what)
	if err != nil {
		return nil, err
	}
	var o []uint32
	for _, r := range l {
		if s, ok := strings.CutPrefix(r.text, "SEARCH"); ok {
			for _, x := range strings.Fields(s) {
				if n, err := strconv.ParseUint(x, 10, 32); err == nil {
					o = append(o, uint32(n))
				}
			}
		}
	}
	sort.Slice(o, func(a, b int) bool { return o[a] < o[b] })
	return o, nil
}

type fetch struct {
	uid   uint32
	flags byte
	size  int64
	date  string
	raw   []byte
	whole bool // raw came
}

func (m *imap) fetch(which, what string) ([]fetch, error) {
	l, err := m.do("UID FETCH " + which + " (UID " + what + ")")
	if err != nil {
		return nil, err
	}
	var o []fetch
	for _, r := range l {
		if !fetched.MatchString(r.text) {
			continue
		}
		x := uidIs.FindStringSubmatch(r.text)
		if x == nil {
			continue
		}
		n, _ := strconv.ParseUint(x[1], 10, 32)
		f := fetch{uid: uint32(n), size: -1}
		if x := flagsAre.FindStringSubmatch(r.text); x != nil {
			for _, s := range strings.Fields(strings.ToLower(x[1])) {
				f.flags |= map[string]byte{`\seen`: 1, `\flagged`: 2, `\answered`: 4}[s]
			}
		}
		if x := sizeIs.FindStringSubmatch(r.text); x != nil {
			f.size, _ = strconv.ParseInt(x[1], 10, 64)
		}
		if x := dateIs.FindStringSubmatch(r.text); x != nil {
			f.date = x[1]
		}
		if len(r.raw) > 0 {
			f.raw, f.whole = r.raw[len(r.raw)-1], true
		} else if strings.Contains(r.text, `BODY[] ""`) || strings.Contains(r.text, `BODY[]<0> ""`) {
			f.whole = true
		}
		o = append(o, f)
	}
	return o, nil
}

func (m *imap) store(uid, flags string) error {
	_, err := m.do("UID STORE " + uid + " " + flags)
	return err
}

func (m *imap) remove(uid string) error {
	if err := m.store(uid, `+FLAGS.SILENT (\Deleted)`); err != nil {
		return err
	}
	if m.caps["UIDPLUS"] {
		_, err := m.do("UID EXPUNGE " + uid)
		return err
	}
	_, err := m.do("EXPUNGE")
	return err
}

func (m *imap) move(uid, to string) error {
	if m.caps["MOVE"] {
		if _, err := m.do("UID MOVE " + uid + " " + box(to)); err == nil {
			return nil
		}
	}
	if _, err := m.do("UID COPY " + uid + " " + box(to)); err != nil {
		return err
	}
	return m.remove(uid)
}

func (m *imap) create(f string) string { m.do("CREATE " + box(f)); return f }

// ---- sets of messages, as IMAP writes them

func ranges(l []uint32) string {
	l = append([]uint32{}, l...)
	sort.Slice(l, func(a, b int) bool { return l[a] < l[b] })
	var o []string
	for i := 0; i < len(l); {
		k := i
		for k+1 < len(l) && l[k+1]-l[k] <= 1 {
			k++
		}
		if l[i] == l[k] {
			o = append(o, strconv.FormatUint(uint64(l[i]), 10))
		} else {
			o = append(o, fmt.Sprintf("%d:%d", l[i], l[k]))
		}
		i = k + 1
	}
	return strings.Join(o, ",")
}

func unranges(s string) map[uint32]bool {
	o := map[uint32]bool{}
	for _, p := range strings.Split(s, ",") {
		a, b, two := strings.Cut(p, ":")
		x, err := strconv.ParseUint(a, 10, 32)
		y := x
		if two && err == nil {
			y, err = strconv.ParseUint(b, 10, 32)
		}
		if err != nil {
			continue
		}
		for n := x; n <= min(y, x+5000) && len(o) < 10000; n++ {
			o[uint32(n)] = true
		}
	}
	return o
}
