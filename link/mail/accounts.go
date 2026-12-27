// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"crypto/tls"
	"crypto/x509"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/textproto"
	"regexp"
	"strconv"
	"strings"
	"time"

	"kilobyte.uk/pocketlink/web"
)

const patience = 25 * time.Second

// Place is a mail server, kept as ["host", port].
type Place struct {
	Host string
	Port int
}

func (p Place) MarshalJSON() ([]byte, error)  { return json.Marshal([]any{p.Host, p.Port}) }
func (p *Place) UnmarshalJSON(b []byte) error { return json.Unmarshal(b, &[]any{&p.Host, &p.Port}) }

// Account is one that a Psion reads. Its password is kept as it is, as it has to be said to the mail server.
type Account struct {
	ID       string `json:"id"`
	Address  string `json:"address"`
	Name     string `json:"name"`
	Sign     string `json:"sign,omitempty"` // what messages end with
	User     string `json:"user"`
	Password string `json:"password"`
	IMAP     Place  `json:"imap"`
	SMTP     Place  `json:"smtp"`
	IMAPPin  string `json:"imap_pin,omitempty"` // the fingerprint of a home-made certificate that the person has said is all right
	SMTPPin  string `json:"smtp_pin,omitempty"`
	Psion    string `json:"psion"`
}

var (
	yahoo   = regexp.MustCompile(`(yahoo|ymail|rocketmail)\.[a-z.]+$|(aol|aim)\.com$`)
	correct = regexp.MustCompile(`^[^@\s<>"]+@[^@\s<>"]+\.[^@\s<>".]+$`)
	known   = map[string][2]string{"gmail.com": {"imap.gmail.com", "smtp.gmail.com"}, "googlemail.com": {"imap.gmail.com", "smtp.gmail.com"},
		"icloud.com": {"imap.mail.me.com", "smtp.mail.me.com"}, "me.com": {"imap.mail.me.com", "smtp.mail.me.com"}, "mac.com": {"imap.mail.me.com", "smtp.mail.me.com"},
		"fastmail.com": {"imap.fastmail.com", "smtp.fastmail.com"}, "gmx.com": {"imap.gmx.com", "mail.gmx.com"}, "gmx.co.uk": {"imap.gmx.com", "mail.gmx.com"}, "zoho.com": {"imap.zoho.com", "smtp.zoho.com"},
		"btinternet.com": {"mail.btinternet.com", "mail.btinternet.com"}, "sky.com": {"imap.tools.sky.com", "smtp.tools.sky.com"}, "virginmedia.com": {"imap.virginmedia.com", "smtp.virginmedia.com"}}
)

func domain(address string) string {
	return strings.ToLower(address[strings.LastIndexByte(address, '@')+1:])
}
func gmail(address string) bool {
	d := domain(address)
	return d == "gmail.com" || d == "googlemail.com"
}

// servers are where mail for an address is likely to be kept, and sent: lists to be tried in turn.
func servers(address string) (in, out []string) {
	d := domain(address)
	if k, ok := known[d]; ok {
		return k[:1], k[1:]
	}
	if yahoo.MatchString(d) {
		n := "mail.yahoo.com"
		if d == "aol.com" || d == "aim.com" {
			n = "aol.com"
		}
		return []string{"imap." + n}, []string{"smtp." + n}
	}
	return []string{"imap." + d, "mail." + d, d}, []string{"smtp." + d, "mail." + d, d}
}

// Password is how one's kept: Google's and Yahoo's are shown with spaces in, which aren't part of them.
func Password(address, p string) string {
	if gmail(address) || yahoo.MatchString(domain(address)) {
		return strings.ReplaceAll(p, " ", "")
	}
	return p
}

// refusal is the mail server turning down a name or password.
type refusal struct{ Trouble }

func refused(a *Account) error {
	switch {
	case gmail(a.Address) || strings.Contains(a.IMAP.Host, "gmail"):
		return refusal{"Google turned that password down. It needs an app password, from myaccount.google.com/apppasswords, not the usual one"}
	case yahoo.MatchString(domain(a.Address)):
		return refusal{"Yahoo turned that password down. It needs an app password, from its Account security page, not the usual one"}
	}
	return refusal{"The mail server turned the name or password down"}
}

var errPin = Trouble("The mail server's certificate has changed. If that's expected, add the account again")

// security is the usual checks, or if there's a pin, that it's the same home-made certificate as when it was added. "any": it's being added.
func security(host, pin string, seen *string) *tls.Config {
	c := &tls.Config{ServerName: host, MinVersion: tls.VersionTLS12, InsecureSkipVerify: pin != ""}
	c.VerifyConnection = func(s tls.ConnectionState) error {
		h := sha256.Sum256(s.PeerCertificates[0].Raw)
		*seen = hex.EncodeToString(h[:])
		if pin != "" && pin != "any" && subtle.ConstantTimeCompare([]byte(*seen), []byte(pin)) != 1 {
			return errPin
		}
		return nil
	}
	return c
}

// slow gives up on a mail server that's gone quiet, though not on one that's only slow.
type slow struct{ net.Conn }

func (s slow) Read(b []byte) (int, error) {
	s.SetReadDeadline(time.Now().Add(patience))
	return s.Conn.Read(b)
}
func (s slow) Write(b []byte) (int, error) {
	s.SetWriteDeadline(time.Now().Add(patience))
	return s.Conn.Write(b)
}

func dial(p Place) (net.Conn, error) {
	c, err := net.DialTimeout("tcp", net.JoinHostPort(p.Host, strconv.Itoa(p.Port)), patience)
	if err != nil {
		return nil, err
	}
	return slow{c}, nil
}

// Plainly is what went wrong, for someone who isn't interested in computers.
func Plainly(err error, host string) string {
	var (
		t    Trouble
		r    refusal
		d    *net.DNSError
		n    net.Error
		cert *tls.CertificateVerificationError
		name x509.HostnameError
		said *textproto.Error
		no   saidNo
	)
	where := host
	if where == "" {
		where = "The mail server"
	}
	switch {
	case errors.As(err, &r):
		return string(r.Trouble)
	case errors.As(err, &t):
		return string(t)
	case errors.As(err, &cert) || errors.As(err, &name):
		return where + " has a certificate that can't be checked: it's home-made, out of date or for another name"
	case errors.As(err, &d) && d.IsNotFound:
		return "There's no mail server called " + host
	case errors.As(err, &said):
		return "The mail server said: " + web.Short(clean(strings.TrimSpace(said.Msg)), 120)
	case errors.As(err, &no):
		return "The mail server said: " + web.Short(clean(string(no)), 120)
	case errors.As(err, &n) || errors.Is(err, io.EOF) || errors.Is(err, io.ErrUnexpectedEOF) || strings.Contains(err.Error(), "tls:"):
		return where + " isn't answering"
	}
	return "Something went wrong with the mail"
}

// saidNo is what a mail server says when it won't.
type saidNo string

func (s saidNo) Error() string { return string(s) }

// New is what a person has said about an account.
type New struct {
	Address, Password, Name, User, IMAP, SMTP string
	Homemade                                  bool // its certificate is, and that's all right
}

var withPort = regexp.MustCompile(`^(.*):(\d+)$`)

// Find works out an account from that, by trying it. It's Trouble if it doesn't work.
func Find(n New) (*Account, error) {
	n.Address = strings.TrimSpace(n.Address)
	if !correct.MatchString(n.Address) {
		return nil, Trouble("That isn't an email address")
	}
	a := &Account{Address: n.Address, Name: strings.TrimSpace(clean(n.Name)), Password: Password(n.Address, n.Password)}
	in, out := servers(n.Address)
	d := domain(n.Address)
	users := []string{n.Address}
	if u := strings.TrimSpace(n.User); u != "" {
		users = []string{u}
	} else if _, ok := known[d]; !ok && !yahoo.MatchString(d) {
		users = append(users, n.Address[:strings.LastIndexByte(n.Address, '@')])
	}
	pin := ""
	if n.Homemade {
		pin = "any"
	}
	attempt := func(kind string, hosts []string, given string, ports []int, at *Place, keep *string, try func() (string, error)) error {
		if g := strings.TrimSpace(given); g != "" {
			hosts = []string{g}
		}
		var first error // the most telling trouble
		rank, where := -1, ""
		worse := func(r int, err error, host string) {
			if r > rank {
				rank, first, where = r, err, host
			}
		}
		for _, h := range hosts {
			ports := ports
			if m := withPort.FindStringSubmatch(h); m != nil {
				p, _ := strconv.Atoi(m[2])
				h, ports = m[1], []int{p}
			}
		ports:
			for _, p := range ports {
				for _, u := range users {
					a.User, *at, *keep = u, Place{h, p}, pin
					seen, err := try()
					if err == nil {
						if *keep = ""; n.Homemade {
							*keep = seen
						}
						return nil
					}
					var (
						t Trouble
						r refusal
						d *net.DNSError
						c *tls.CertificateVerificationError
					)
					switch {
					case errors.As(err, &r) || errors.As(err, &t):
						worse(3, err, h)
						continue
					case errors.As(err, &c):
						worse(2, err, h)
					case errors.As(err, &d):
						worse(0, err, h)
					default:
						worse(1, err, h)
					}
					break
				}
				if rank == 3 { // it's the right place, and said no
					break ports
				}
			}
			if rank == 3 {
				break
			}
		}
		return Trouble(kind + Plainly(first, where))
	}
	if err := attempt("To read mail: ", in, n.IMAP, []int{993, 143}, &a.IMAP, &a.IMAPPin, func() (string, error) {
		c, err := signIn(a)
		if err != nil {
			return "", err
		}
		c.logout()
		return c.seen, nil
	}); err != nil {
		return nil, err
	}
	reads := a.User
	l := []string{reads}
	for _, u := range users {
		if u != reads {
			l = append(l, u)
		}
	}
	users = l
	if err := attempt("To send mail: ", out, n.SMTP, []int{465, 587}, &a.SMTP, &a.SMTPPin, func() (string, error) {
		c, seen, err := signOut(a)
		if err != nil {
			return "", err
		}
		c.Quit()
		return seen, nil
	}); err != nil {
		return nil, err
	}
	if a.User != reads {
		return nil, Trouble("Reading and sending want different names there, which this can't do")
	}
	b := make([]byte, 3)
	rand.Read(b)
	a.ID = hex.EncodeToString(b)
	return a, nil
}

func noEncryption(host string) error {
	return Trouble(fmt.Sprintf("%s doesn't offer encryption, and without it the password could be read on the way", host))
}
