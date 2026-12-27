// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"bytes"
	"context"
	"crypto/md5"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"encoding/hex"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"time"

	"kilobyte.uk/pocketlink/mail"
)

// Trouble is what went wrong, in words for a person.
type Trouble string

func (t Trouble) Error() string { return string(t) }

const (
	errPassword = Trouble("The name or password was turned down")
	errChanged  = Trouble("It has changed there since")
	errReadOnly = Trouble("That can't be changed there")
	errGone     = Trouble("It isn't there any more")
)

// dav is a calendar server or an address book's. (They're the same but for what's in them.)
type dav struct {
	user, password, pin string
	seen                string // the certificate's fingerprint
	c                   *http.Client
	digest              map[string]string // what it wants for a password that isn't sent as it is
	count               int
}

func newDav(user, password, pin string) *dav {
	d := &dav{user: user, password: password, pin: pin}
	t := &http.Transport{Proxy: http.ProxyFromEnvironment, DialContext: (&net.Dialer{Timeout: 20 * time.Second}).DialContext, TLSHandshakeTimeout: 20 * time.Second, ResponseHeaderTimeout: 60 * time.Second, IdleConnTimeout: 30 * time.Second, MaxIdleConnsPerHost: 2}
	if pin != "" {
		t.TLSClientConfig = mail.Security("", pin, &d.seen)
	} else {
		t.TLSClientConfig = &tls.Config{MinVersion: tls.VersionTLS12}
	}
	d.c = &http.Client{Transport: t, Timeout: 3 * time.Minute, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	return d
}

func (d *dav) close() { d.c.CloseIdleConnections() }

var words = regexp.MustCompile(`(\w+)=(?:"([^"]*)"|([^\s,]+))`)

func (d *dav) sign(q *http.Request) {
	if d.digest == nil {
		q.SetBasicAuth(d.user, d.password)
		return
	}
	h := func(l ...string) string { s := md5.Sum([]byte(strings.Join(l, ":"))); return hex.EncodeToString(s[:]) }
	d.count++
	b := make([]byte, 8)
	rand.Read(b)
	n, c, uri := fmt.Sprintf("%08x", d.count), hex.EncodeToString(b), q.URL.RequestURI()
	a, m := h(d.user, d.digest["realm"], d.password), h(q.Method, uri)
	s := fmt.Sprintf(`Digest username="%s", realm="%s", nonce="%s", uri="%s"`, d.user, d.digest["realm"], d.digest["nonce"], uri)
	if strings.Contains(d.digest["qop"], "auth") {
		s += fmt.Sprintf(`, qop=auth, nc=%s, cnonce="%s", response="%s"`, n, c, h(a, d.digest["nonce"], n, c, "auth", m))
	} else {
		s += fmt.Sprintf(`, response="%s"`, h(a, d.digest["nonce"], m))
	}
	if o := d.digest["opaque"]; o != "" {
		s += `, opaque="` + o + `"`
	}
	q.Header.Set("Authorization", s)
}

// near says whether a password that's for one place can go to another: p34-caldav.icloud.com, from caldav.icloud.com.
func near(a, b *url.URL) bool {
	if a.Hostname() == b.Hostname() {
		return b.Scheme == a.Scheme || b.Scheme == "https"
	}
	x, y := strings.Split(a.Hostname(), "."), strings.Split(b.Hostname(), ".")
	if b.Scheme != "https" || net.ParseIP(a.Hostname()) != nil || len(x) < 2 || len(y) < 2 {
		return false
	}
	n := 2
	if len(x[len(x)-1]) == 2 && len(x[len(x)-2]) <= 3 { // .co.uk
		n = 3
	}
	return len(x) >= n && len(y) >= n && strings.Join(x[len(x)-n:], ".") == strings.Join(y[len(y)-n:], ".")
}

// do asks for something. Where it ended up may not be where it was sent.
func (d *dav) do(ctx context.Context, method, at string, header map[string]string, body string) (code int, h http.Header, b []byte, end string, err error) {
	for hops, tries := 0, 0; ; {
		q, err := http.NewRequestWithContext(ctx, method, at, strings.NewReader(body))
		if err != nil {
			return 0, nil, nil, at, Trouble("That isn't an address")
		}
		if q.URL.Scheme != "https" && !atHome(q.URL.Hostname()) {
			return 0, nil, nil, at, mail.NoEncryption(q.URL.Hostname())
		}
		for k, v := range header {
			q.Header.Set(k, v)
		}
		q.Header.Set("User-Agent", "Kilobyte Pocket Link")
		d.sign(q)
		a, err := d.c.Do(q)
		if err != nil {
			return 0, nil, nil, at, err
		}
		b, err := io.ReadAll(io.LimitReader(a.Body, 64<<20))
		a.Body.Close()
		if err != nil {
			return 0, nil, nil, at, err
		}
		if to := a.Header.Get("Location"); a.StatusCode >= 301 && a.StatusCode <= 308 && a.StatusCode != 304 && to != "" {
			u, err := q.URL.Parse(to)
			if hops++; err != nil || hops > 5 || !near(q.URL, u) {
				return 0, nil, nil, at, Trouble("It sends us somewhere else, to " + to)
			}
			at = u.String()
			continue
		}
		if a.StatusCode == http.StatusUnauthorized {
			if tries++; tries == 1 {
				again := false
				for _, w := range a.Header.Values("WWW-Authenticate") {
					if len(w) > 7 && strings.EqualFold(w[:7], "digest ") && !strings.Contains(strings.ToUpper(w), "SHA-256") {
						d.digest, d.count, again = map[string]string{}, 0, true
						for _, m := range words.FindAllStringSubmatch(w, -1) {
							d.digest[strings.ToLower(m[1])] = m[2] + m[3]
						}
					} else if len(w) >= 5 && strings.EqualFold(w[:5], "basic") {
						again = false
						d.digest = nil
						break
					}
				}
				if again {
					continue
				}
			}
			return a.StatusCode, a.Header, b, at, errPassword
		}
		return a.StatusCode, a.Header, b, at, nil
	}
}

func atHome(host string) bool {
	if strings.HasSuffix(host, ".local") || host == "localhost" || !strings.Contains(host, ".") && !strings.Contains(host, ":") {
		return true
	}
	l := []net.IP{net.ParseIP(host)}
	if l[0] == nil {
		l, _ = net.LookupIP(host)
	}
	for _, a := range l {
		if a == nil || !a.IsPrivate() && !a.IsLoopback() && !a.IsLinkLocalUnicast() {
			return false
		}
	}
	return len(l) > 0
}

// ------------------------------------------------ what they say

type href struct {
	Href string `xml:"DAV: href"`
}
type prop struct {
	Type struct {
		Collection *struct{} `xml:"DAV: collection"`
		Calendar   *struct{} `xml:"urn:ietf:params:xml:ns:caldav calendar"`
		Book       *struct{} `xml:"urn:ietf:params:xml:ns:carddav addressbook"`
	} `xml:"DAV: resourcetype"`
	Name       string `xml:"DAV: displayname"`
	Etag       string `xml:"DAV: getetag"`
	Principal  href   `xml:"DAV: current-user-principal"`
	Calendars  []href `xml:"urn:ietf:params:xml:ns:caldav calendar-home-set"`
	Books      []href `xml:"urn:ietf:params:xml:ns:carddav addressbook-home-set"`
	Data       string `xml:"urn:ietf:params:xml:ns:caldav calendar-data"`
	Card       string `xml:"urn:ietf:params:xml:ns:carddav address-data"`
	Components *struct {
		L []struct {
			Name string `xml:"name,attr"`
		} `xml:"urn:ietf:params:xml:ns:caldav comp"`
	} `xml:"urn:ietf:params:xml:ns:caldav supported-calendar-component-set"`
	Privileges *struct {
		L []struct {
			All    *struct{} `xml:"DAV: all"`
			Write  *struct{} `xml:"DAV: write"`
			Within *struct{} `xml:"DAV: write-content"`
			Bind   *struct{} `xml:"DAV: bind"`
		} `xml:"DAV: privilege"`
	} `xml:"DAV: current-user-privilege-set"`
}
type answer struct {
	Href   string `xml:"DAV: href"`
	Status string `xml:"DAV: status"`
	Props  []struct {
		Status string `xml:"DAV: status"`
		Prop   prop   `xml:"DAV: prop"`
	} `xml:"DAV: propstat"`
}

func (a answer) prop() *prop {
	for i := range a.Props {
		if strings.Contains(a.Props[i].Status, " 200") {
			return &a.Props[i].Prop
		}
	}
	return nil
}

const spaces = ` xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav" xmlns:a="urn:ietf:params:xml:ns:carddav"`

func (d *dav) many(ctx context.Context, method, at, depth, body string) ([]answer, string, error) {
	code, _, b, end, err := d.do(ctx, method, at, map[string]string{"Depth": depth, "Content-Type": "application/xml; charset=utf-8"}, `<?xml version="1.0" encoding="utf-8"?>`+body)
	if err != nil {
		return nil, end, err
	}
	switch {
	case code == http.StatusForbidden:
		return nil, end, Trouble("It won't let this in")
	case code == http.StatusNotFound || code == http.StatusGone || code == http.StatusMethodNotAllowed || code == http.StatusNotImplemented:
		return nil, end, errGone
	case code != http.StatusMultiStatus:
		return nil, end, Trouble(fmt.Sprintf("It said %d %s", code, http.StatusText(code)))
	}
	var m struct {
		XMLName xml.Name `xml:"DAV: multistatus"`
		L       []answer `xml:"DAV: response"`
	}
	x := xml.NewDecoder(bytes.NewReader(b))
	x.Strict = false
	x.CharsetReader = func(_ string, r io.Reader) (io.Reader, error) { return r, nil }
	if err := x.Decode(&m); err != nil {
		return nil, end, Trouble("What it said didn't make sense")
	}
	return m.L, end, nil
}

func (d *dav) props(ctx context.Context, at, depth string, which ...string) ([]answer, string, error) {
	return d.many(ctx, "PROPFIND", at, depth, "<d:propfind"+spaces+"><d:prop><"+strings.Join(which, "/><")+"/></d:prop></d:propfind>")
}

// from makes an address that's in an answer whole.
func from(base, to string) string {
	b, err := url.Parse(base)
	if err != nil {
		return ""
	}
	u, err := b.Parse(strings.TrimSpace(to))
	if err != nil {
		return ""
	}
	return u.String()
}

// Collection is one calendar or address book.
type Collection struct {
	URL      string `json:"url"`
	Name     string `json:"name"`
	Card     bool   `json:"card,omitempty"`
	On       bool   `json:"on"`
	ReadOnly bool   `json:"readOnly,omitempty"`
}

// find has the calendars, or the address books, that there are from an address: it can be one itself, or anywhere that leads to them.
func (d *dav) find(ctx context.Context, at string, card bool) ([]Collection, error) {
	home := "c:calendar-home-set"
	if card {
		home = "a:addressbook-home-set"
	}
	what := []string{"d:resourcetype", "d:displayname", "d:current-user-principal", "d:current-user-privilege-set", "c:supported-calendar-component-set", home}
	var homes []string
	for i := 0; i < 3 && homes == nil; i++ {
		l, end, err := d.props(ctx, at, "0", what...)
		if err != nil {
			return nil, err
		}
		if len(l) == 0 || l[0].prop() == nil {
			return nil, errGone
		}
		p := l[0].prop()
		if c, ok := collection(end, l[0], card); ok {
			return []Collection{c}, nil
		}
		for _, h := range append(append([]href{}, p.Calendars...), p.Books...) {
			if h.Href != "" {
				homes = append(homes, from(end, h.Href))
			}
		}
		if homes == nil {
			if to := from(end, p.Principal.Href); p.Principal.Href != "" && to != at {
				at = to
				continue
			}
			homes = []string{end} // it may be a folder of them
		}
	}
	var found []Collection
	for _, h := range homes {
		b, _ := url.Parse(at)
		if u, err := url.Parse(h); err != nil || !near(b, u) {
			continue
		}
		l, end, err := d.props(ctx, h, "1", what...)
		if err != nil {
			return nil, err
		}
		for _, a := range l {
			if c, ok := collection(end, a, card); ok {
				found = append(found, c)
			}
		}
	}
	return found, nil
}

func collection(base string, a answer, card bool) (c Collection, ok bool) {
	p := a.prop()
	if p == nil || card && p.Type.Book == nil || !card && p.Type.Calendar == nil {
		return c, false
	}
	if p.Components != nil && !card {
		events := false
		for _, x := range p.Components.L {
			events = events || strings.EqualFold(x.Name, "VEVENT")
		}
		if !events {
			return c, false
		}
	}
	c = Collection{URL: from(base, a.Href), Name: strings.TrimSpace(plain(p.Name)), Card: card}
	if !strings.HasSuffix(c.URL, "/") {
		c.URL += "/"
	}
	if c.Name == "" {
		u, _ := url.Parse(strings.TrimSuffix(c.URL, "/"))
		c.Name = u.Path[strings.LastIndexByte(u.Path, '/')+1:]
	}
	if p.Privileges != nil && len(p.Privileges.L) > 0 {
		c.ReadOnly = true
		for _, x := range p.Privileges.L {
			if x.All != nil || x.Write != nil || x.Within != nil || x.Bind != nil {
				c.ReadOnly = false
			}
		}
	}
	return c, true
}

// etags is what's in a collection: each thing's address, and something that's different whenever it is.
func (d *dav) etags(ctx context.Context, c Collection) (map[string]string, error) {
	l, end, err := d.props(ctx, c.URL, "1", "d:getetag", "d:resourcetype")
	if err != nil {
		return nil, err
	}
	m := map[string]string{}
	for _, a := range l {
		if p := a.prop(); p != nil && p.Etag != "" && p.Type.Collection == nil {
			m[from(end, a.Href)] = p.Etag
		}
	}
	return m, nil
}

type thing struct{ etag, text string }

// get has some of what's in a collection.
func (d *dav) get(ctx context.Context, c Collection, l []string, m map[string]thing) error {
	kind, data := "c:calendar-multiget", "c:calendar-data"
	if c.Card {
		kind, data = "a:addressbook-multiget", "a:address-data"
	}
	for len(l) > 0 {
		n := min(len(l), 50)
		var b strings.Builder
		b.WriteString("<" + kind + spaces + "><d:prop><d:getetag/><" + data + "/></d:prop>")
		for _, h := range l[:n] {
			u, err := url.Parse(h)
			if err != nil {
				continue
			}
			b.WriteString("<d:href>")
			xml.EscapeText(&b, []byte(u.EscapedPath()))
			b.WriteString("</d:href>")
		}
		b.WriteString("</" + kind + ">")
		r, end, err := d.many(ctx, "REPORT", c.URL, "1", b.String())
		if err != nil {
			return err
		}
		for _, a := range r {
			if p := a.prop(); p != nil && p.Data+p.Card != "" {
				m[from(end, a.Href)] = thing{p.Etag, p.Data + p.Card}
			}
		}
		l = l[n:]
	}
	return nil
}

func (d *dav) one(ctx context.Context, at string) (thing, error) {
	code, h, b, _, err := d.do(ctx, "GET", at, nil, "")
	if err == nil && code != http.StatusOK {
		err = errGone
	}
	return thing{h.Get("Etag"), string(b)}, err
}

// put writes something: over the one with an etag, or a new one if that's "". It has what's there afterwards.
func (d *dav) put(ctx context.Context, at, etag, text string, card bool) (thing, error) {
	kind := "text/calendar; charset=utf-8"
	if card {
		kind = "text/vcard; charset=utf-8"
	}
	header := map[string]string{"Content-Type": kind}
	if etag == "" {
		header["If-None-Match"] = "*"
	} else {
		header["If-Match"] = etag
	}
	code, h, b, _, err := d.do(ctx, "PUT", at, header, text)
	if err != nil {
		return thing{}, err
	}
	switch {
	case code == http.StatusPreconditionFailed || code == http.StatusConflict:
		return thing{}, errChanged
	case code == http.StatusForbidden || code == http.StatusMethodNotAllowed:
		return thing{}, errReadOnly
	case code/100 != 2:
		return thing{}, Trouble(fmt.Sprintf("It wouldn't take something: %d %s", code, short(string(b))))
	}
	if e := h.Get("Etag"); e != "" && !strings.HasPrefix(e, "W/") {
		return thing{e, text}, nil
	}
	return d.one(ctx, at) // it may have made changes of its own
}

func (d *dav) remove(ctx context.Context, at, etag string) error {
	header := map[string]string{}
	if etag != "" {
		header["If-Match"] = etag
	}
	code, _, _, _, err := d.do(ctx, "DELETE", at, header, "")
	switch {
	case err != nil:
		return err
	case code == http.StatusPreconditionFailed:
		return errChanged
	case code == http.StatusForbidden || code == http.StatusMethodNotAllowed:
		return errReadOnly
	case code/100 != 2 && code != http.StatusNotFound && code != http.StatusGone:
		return Trouble(fmt.Sprintf("It wouldn't delete something: %d", code))
	}
	return nil
}

var tags = regexp.MustCompile(`<[^>]*>`)

func short(s string) string {
	s = strings.Join(strings.Fields(plain(tags.ReplaceAllString(s, " "))), " ")
	if r := []rune(s); len(r) > 100 {
		s = string(r[:100])
	}
	return s
}

func plainly(err error, host string) error {
	var (
		t    Trouble
		m    mail.Trouble
		cert *tls.CertificateVerificationError
		name x509.HostnameError
		dns  *net.DNSError
	)
	switch {
	case err == nil || errors.Is(err, context.Canceled):
		return err
	case errors.As(err, &t):
		if t == errPassword {
			return Trouble(host + " turned the name or password down" + map[bool]string{true: ". It needs an app password, not the usual one"}[appPassword(host)])
		}
		return t
	case errors.As(err, &m):
		return Trouble(m)
	case errors.As(err, &cert) || errors.As(err, &name):
		return Trouble(host + " has a certificate that can't be checked: it's home-made, out of date or for another name")
	case errors.As(err, &dns) && dns.IsNotFound:
		return Trouble("There's nothing called " + host)
	}
	return Trouble(host + " isn't answering")
}

func appPassword(host string) bool {
	for _, s := range []string{"google.com", "googleapis.com", "yahoo.com", "icloud.com"} {
		if strings.HasSuffix(host, s) {
			return true
		}
	}
	return false
}
