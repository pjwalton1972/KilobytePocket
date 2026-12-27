// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"bytes"
	"crypto/rand"
	"crypto/tls"
	"encoding/base64"
	"encoding/hex"
	"fmt"
	"mime"
	"mime/quotedprintable"
	"net/mail"
	"net/smtp"
	"path"
	"regexp"
	"strings"
	"time"

	"kilobyte.uk/pocketlink/web"
)

type login struct {
	*Account
	how string
}

func (l login) Start(s *smtp.ServerInfo) (string, []byte, error) {
	if l.how == "PLAIN" {
		return l.how, []byte("\x00" + l.User + "\x00" + l.Password), nil
	}
	return l.how, nil, nil
}
func (l login) Next(b []byte, more bool) ([]byte, error) {
	if !more {
		return nil, nil
	}
	if strings.Contains(strings.ToLower(string(b)), "pass") {
		return []byte(l.Password), nil
	}
	return []byte(l.User), nil
}

// signOut is a sign-in to send, and the server's certificate's fingerprint.
func signOut(a *Account) (*smtp.Client, string, error) {
	c, err := dial(a.SMTP)
	if err != nil {
		return nil, "", err
	}
	seen := ""
	conf := security(a.SMTP.Host, a.SMTPPin, &seen)
	if a.SMTP.Port == 465 {
		t := tls.Client(c, conf)
		if err := t.Handshake(); err != nil {
			c.Close()
			return nil, "", err
		}
		c = t
	}
	s, err := smtp.NewClient(c, a.SMTP.Host)
	if err != nil {
		c.Close()
		return nil, "", err
	}
	fail := func(err error) (*smtp.Client, string, error) { s.Close(); return nil, "", err }
	if err := s.Hello("[127.0.0.1]"); err != nil {
		return fail(err)
	}
	if a.SMTP.Port != 465 {
		if ok, _ := s.Extension("STARTTLS"); !ok {
			return fail(noEncryption(a.SMTP.Host))
		}
		if err := s.StartTLS(conf); err != nil {
			return fail(err)
		}
	}
	if ok, how := s.Extension("AUTH"); ok { // one at home may take it from here without
		l := login{a, "LOGIN"}
		for _, h := range strings.Fields(strings.ToUpper(how)) {
			if h == "PLAIN" {
				l.how = h
			}
		}
		if err := s.Auth(l); err != nil {
			if p := Plainly(err, ""); strings.HasPrefix(p, "The mail server said") {
				err = refused(a)
			}
			return fail(err)
		}
	}
	return s, seen, nil
}

// letter is something to send.
type letter struct {
	bytes []byte
	every []string // whom to
	about map[string]string
}

var (
	each    = regexp.MustCompile(`(?:"[^"]*"|[^",;])+`)
	named   = regexp.MustCompile(`^"?([^"<]*?)"?\s*<([^<>]*)>$`)
	address = regexp.MustCompile(`^[^@\s<>"(),;:]+@[^@\s<>"(),;:]+$`)
	ident   = regexp.MustCompile(`<[^<>\s]+>`)
)

// fold is a header, in lines that aren't too long.
func fold(k, v string) string {
	o, line := k+":", len(k)+1
	for _, w := range strings.Split(v, " ") {
		if line+1+len(w) > 76 && line > len(k)+1 {
			o += "\r\n"
			line = 0
		}
		o += " " + w
		line += 1 + len(w)
	}
	return o + "\r\n"
}

func plainWords(b []byte) bool {
	n := 0
	for _, c := range b {
		if n++; c == '\n' {
			n = 0
		}
		if c >= 127 || c < 32 && c != '\n' && c != '\t' || n > 900 {
			return false
		}
	}
	return true
}

// compose is the message for what the Psion has written: lines of what it's for, an empty one, and then the words. blob gives
// what else was sent.
func compose(a *Account, text string, blob func(string) ([]byte, error)) (*letter, error) {
	head, body, _ := strings.Cut(text, "\n\n")
	l := &letter{about: map[string]string{}}
	var files [][2]string
	for _, x := range strings.Split(head, "\n") {
		k, v, _ := strings.Cut(x, "\t")
		if k == "File" {
			b, n, _ := strings.Cut(v, "\t")
			files = append(files, [2]string{b, n})
		} else {
			l.about[k] = strings.TrimSpace(clean(v))
		}
	}
	var o bytes.Buffer
	o.WriteString(fold("From", (&mail.Address{Name: a.Name, Address: a.Address}).String()))
	for _, k := range []string{"To", "Cc", "Bcc"} {
		var who []string
		for _, one := range each.FindAllString(l.about[k], -1) {
			if one = strings.TrimSpace(one); one == "" {
				continue
			}
			p := person{address: one}
			if x := named.FindStringSubmatch(one); x != nil {
				p = person{strings.TrimSpace(x[1]), strings.TrimSpace(x[2])}
			}
			if !address.MatchString(p.address) {
				if p.address == "" {
					p.address = p.name
				}
				return nil, Trouble("\u201c" + p.address + "\u201d isn't an email address")
			}
			l.every = append(l.every, p.address)
			if p.name != "" {
				who = append(who, (&mail.Address{Name: p.name, Address: p.address}).String())
			} else {
				who = append(who, p.address)
			}
		}
		if len(who) > 0 && k != "Bcc" {
			o.WriteString(fold(k, strings.Join(who, ", ")))
		}
	}
	if len(l.every) == 0 {
		return nil, Trouble("It isn't addressed to anyone")
	}
	random := func() string { b := make([]byte, 12); rand.Read(b); return hex.EncodeToString(b) }
	o.WriteString(fold("Subject", mime.QEncoding.Encode("utf-8", l.about["Subject"])))
	o.WriteString(fold("Date", time.Now().Format(time.RFC1123Z)))
	o.WriteString(fold("Message-ID", "<"+random()+"@"+domain(a.Address)+">"))
	if r := l.about["Reply"]; ident.FindString(r) == r && r != "" {
		o.WriteString("In-Reply-To: " + r + "\r\nReferences: " + r + "\r\n")
	}
	o.WriteString("X-Mailer: Kilobyte Pocket (Psion Series 5mx)\r\nMIME-Version: 1.0\r\n")
	if !strings.HasSuffix(body, "\n") {
		body += "\n"
	}
	body = strings.ReplaceAll(body, "\r", "")
	line := random()
	if len(files) > 0 {
		o.WriteString("Content-Type: multipart/mixed; boundary=\"" + line + "\"\r\n\r\n--" + line + "\r\n")
	}
	o.WriteString("Content-Type: text/plain; charset=utf-8\r\n")
	if plainWords([]byte(body)) {
		o.WriteString("Content-Transfer-Encoding: 7bit\r\n\r\n" + strings.ReplaceAll(body, "\n", "\r\n"))
	} else {
		o.WriteString("Content-Transfer-Encoding: quoted-printable\r\n\r\n")
		q := quotedprintable.NewWriter(&o)
		q.Write([]byte(strings.ReplaceAll(body, "\n", "\r\n")))
		q.Close()
	}
	for _, f := range files {
		b, err := blob(f[0])
		if err != nil {
			return nil, err
		}
		n := clean(f[1])
		t, _, _ := strings.Cut(mime.TypeByExtension(path.Ext(n)), ";")
		if t == "" || strings.HasPrefix(t, "multipart/") || strings.HasPrefix(t, "message/") {
			t = "application/octet-stream"
		}
		how := mime.FormatMediaType("attachment", map[string]string{"filename": n})
		if how == "" {
			how = "attachment"
		}
		fmt.Fprintf(&o, "\r\n--%s\r\nContent-Type: %s\r\nContent-Transfer-Encoding: base64\r\nContent-Disposition: %s\r\n\r\n", line, t, how)
		for s := base64.StdEncoding.EncodeToString(b); s != ""; {
			n := min(76, len(s))
			o.WriteString(s[:n] + "\r\n")
			s = s[n:]
		}
	}
	if len(files) > 0 {
		o.WriteString("\r\n--" + line + "--\r\n")
	}
	l.bytes = o.Bytes()
	return l, nil
}

// send says who it didn't go to, if there's anyone.
func send(a *Account, l *letter) (string, error) {
	s, _, err := signOut(a)
	if err != nil {
		return "", Trouble(Plainly(err, a.SMTP.Host))
	}
	defer s.Close()
	if err := s.Mail(a.Address); err != nil {
		return "", Trouble(Plainly(err, a.SMTP.Host))
	}
	var no, why []string
	for _, x := range l.every {
		if err := s.Rcpt(x); err != nil {
			no, why = append(no, x), append(why, x+": "+strings.TrimPrefix(Plainly(err, a.SMTP.Host), "The mail server said: "))
		}
	}
	if len(no) == len(l.every) {
		w := "It wasn't taken: " + strings.Join(why, "; ")
		return "", Trouble(web.Short(w, 150))
	}
	w, err := s.Data()
	if err == nil {
		if _, err = w.Write(l.bytes); err == nil {
			err = w.Close()
		}
	}
	if err != nil {
		return "", Trouble(Plainly(err, a.SMTP.Host))
	}
	s.Quit()
	if no != nil {
		return "It went, but not to " + strings.Join(no, ", "), nil
	}
	return "", nil
}
