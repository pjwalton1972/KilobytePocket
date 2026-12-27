// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package mail

import (
	"bytes"
	"math/rand/v2"
	"reflect"
	"strings"
	"testing"

	"kilobyte.uk/pocketlink/web"
)

func is(t *testing.T, what string, got, want any) {
	t.Helper()
	if !reflect.DeepEqual(got, want) {
		t.Errorf("%s: %q, not %q", what, got, want)
	}
}

func TestReader(t *testing.T) {
	for _, x := range [][3]string{
		{"words", "<p>Some <b>bold</b> words</p><p>More", "\x01pSome \x04bold \x05words\n\x01pMore"},
		{"a link", `<a href="https://a.example/?b=1&amp;c=2">here</a>.`, "\x01p\x02000here\x03."},
		{"one that does something", `<a href="javascript:x()">here</a>`, "\x01phere"},
		{"what is hidden", `<style>a{}</style><div style="display: none">secret</div><script>x</script>seen<!-- no -->`, "\x01pseen"},
		{"lists", "<ul><li>One<li>Two<ul><li>Deep</ul></ul>", "\x01AOne\n\x01ATwo\n\x01BDeep"},
		{"a table", "<table><tr><td>A</td><td>1</td></tr><tr><td>B</td><td>2</td></tr></table>", "\x01pA\u00a0\u00a01\n\x01nB\u00a0\u00a02"},
		{"quoted", "<blockquote>Once</blockquote>after", "\x01qOnce\n\x01pafter"},
	} {
		b, _ := fromHTML(x[1])
		is(t, x[0], b, x[2])
	}
	_, l := fromHTML(`<a href="https://a.example/?b=1&amp;c=2">here</a>.`)
	is(t, "its address", l, []string{"https://a.example/?b=1&c=2"})
	b, l := fromPlain("This is a line that goes on for about seventy letters so that it is\nbroken here.\n\nShort\nlines\n> said\n\nwww.a.example/x.")
	is(t, "lines put together", b, "\x01pThis is a line that goes on for about seventy letters so that it is broken here.\n\x01pShort\n\x01nlines\n\x01qsaid\n\x01p\x02000www.a.example/x\x03.")
	is(t, "its link", l, []string{"http://www.a.example/x"})
}

func TestIMAP(t *testing.T) {
	for _, s := range []string{"INBOX", "Caf\u00e9", "A&B", "\u65e5\u672c\u8a9e", "Sent Items", "\U0001f600"} {
		is(t, "a folder", fromUTF7(toUTF7(s)), s)
	}
	is(t, "as it is sent", toUTF7("Caf\u00e9 & co"), "Caf&AOk- &- co")
	is(t, "ranges", ranges([]uint32{5, 1, 2, 3, 9, 8}), "1:3,5,8:9")
	is(t, "and back", unranges("1:3,5,x,8:9"), map[uint32]bool{1: true, 2: true, 3: true, 5: true, 8: true, 9: true})
	in, _ := servers("a@yahoo.co.uk")
	is(t, "Yahoo", in, []string{"imap.mail.yahoo.com"})
	in, _ = servers("a@b.example")
	is(t, "somewhere at home", in, []string{"imap.b.example", "mail.b.example", "b.example"})
}

func TestCompose(t *testing.T) {
	a := &Account{Name: "Pete Walton", Address: "pete@a.example"}
	blob := func(string) ([]byte, error) { return []byte("data"), nil }
	l, err := compose(a, "Id\t1\nTo\t\"Smith, Bob\" <bob@x.example>, ann@x.example,\nBcc\tsecret@x.example\nSubject\tCaf\u00e9\nReply\t<1@x>\nAnswers\t5 6 INBOX\nFile\tf0\tA b.txt\n\nHello \u00a3\n", blob)
	if err != nil {
		t.Fatal(err)
	}
	is(t, "who it goes to", l.every, []string{"bob@x.example", "ann@x.example", "secret@x.example"})
	is(t, "the secret one", bytes.Contains(l.bytes, []byte("secret")), false)
	m := boil(l.bytes, true)
	is(t, "who it says", people(m.get("To")), []person{{"Smith, Bob", "bob@x.example"}, {"", "ann@x.example"}})
	is(t, "its subject", decoded(m.get("Subject")), "Caf\u00e9")
	is(t, "what it answers", m.get("In-Reply-To"), "<1@x>")
	is(t, "its words", m.body, "\x01pHello \u00a3")
	is(t, "what's with it", []string{m.files[0].name, string(m.files[0].data)}, []string{"A b.txt", "data"})
	for _, bad := range []string{"To\tnobody\n\nx", "To\t\n\nx", "To\ta@b, <c d@d.example\n\nx"} {
		if _, err := compose(a, bad, blob); err == nil {
			t.Errorf("%q was taken", bad)
		}
	}
	// A header can't be added by way of anything else.
	l, _ = compose(a, "To\ta@b.example\nSubject\tx\rBcc: y@z.example\nFile\tf\tx\r\nEvil: 1\n\nx", blob)
	if m := boil(l.bytes, true); m.get("Bcc") != "" || bytes.Contains(l.bytes, []byte("\nEvil")) {
		t.Error("a subject with more in it")
	}
}

// Rubbish does no harm.
func TestRubbish(t *testing.T) {
	good := []byte("From: A <a@b.example>\r\nSubject: =?utf-8?b?Q2Fmw6k=?=\r\nContent-Type: multipart/mixed; boundary=\"x\"\r\n\r\n--x\r\nContent-Type: multipart/alternative; boundary=y\r\n\r\n--y\r\n\r\nPlain words\r\n--y\r\nContent-Type: text/html\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n<h1>Big</h1><table><tr><td><a href=3D\"http://a.example\"><b>x</b></a></table><pre>a\n b</pre>\r\n--y--\r\n--x\r\nContent-Type: image/png; name=a.png\r\nContent-Transfer-Encoding: base64\r\n\r\n" + strings.Repeat("eHh4eHh4", 50) + "\r\n--x--\r\n")
	if m := boil(good, true); m.body != "\x011Big\n\x01p\x02000\x04x\x03\x05\n\x01ca\n\x01c b" || len(m.files) != 1 || len(m.files[0].data) != 300 {
		t.Errorf("%q, %d files", m.body, len(m.files))
	}
	r := rand.New(rand.NewPCG(1, 2))
	for range 20000 {
		b := append([]byte{}, good...)
		for range r.IntN(12) {
			k := r.IntN(len(b))
			n := min(len(b), k+r.IntN(9))
			w := make([]byte, r.IntN(5))
			for i := range w {
				w[i] = byte(r.Uint32())
			}
			b = append(b[:k:k], append(w, b[n:]...)...)
		}
		m := boil(b, r.IntN(2) == 0)
		people(m.get("From"))
		g, _ := m.page()
		web.Pack(g, 1, 1)
	}
}
