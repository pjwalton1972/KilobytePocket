// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package modem

import (
	"bytes"
	"fmt"
	"io"
	"net"
	"strings"
	"sync"
	"testing"
	"time"
)

// cable is one end of a pretend one. What's sent to it is kept.
type cable struct {
	r    *io.PipeReader
	w    *io.PipeWriter
	mu   sync.Mutex
	said bytes.Buffer
}

func (c *cable) Read(b []byte) (int, error) { return c.r.Read(b) }
func (c *cable) Write(b []byte) (int, error) {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.said.Write(b)
}
func (c *cable) Close() error   { return c.r.Close() }
func (c *cable) type_(s string) { io.WriteString(c.w, s) }
func (c *cable) hears(t *testing.T, want string) string {
	t.Helper()
	for end := time.Now().Add(5 * time.Second); time.Now().Before(end); time.Sleep(5 * time.Millisecond) {
		c.mu.Lock()
		s := c.said.String()
		if strings.Contains(s, want) {
			c.said.Reset()
			c.mu.Unlock()
			return s
		}
		c.mu.Unlock()
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	t.Fatalf("%q never came, but %q did", want, c.said.String())
	return ""
}

func framed(b []byte) string {
	p := ppp{hide: 0}
	c := uint16(0xFFFF)
	for _, x := range b {
		c = check(c, x)
	}
	c = ^c
	p.out = []byte{0x7E}
	for _, x := range append(append([]byte{}, b...), byte(c), byte(c>>8)) {
		if x == 0x7E || x == 0x7D || x == 0xFF {
			p.out = append(p.out, 0x7D)
			x ^= 0x20
		}
		p.out = append(p.out, x)
	}
	return string(append(p.out, 0x7E))
}

func TestShare(t *testing.T) {
	l, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Skip(err)
	}
	defer l.Close()
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func() { io.WriteString(c, "Hello "); io.Copy(c, c); c.Close() }()
		}
	}()
	r, w := io.Pipe()
	c := &cable{r: r, w: w}
	var mu sync.Mutex
	there, on := true, true
	s := Share(c, Options{On: func() bool { mu.Lock(); defer mu.Unlock(); return on }, Speed: func(int) {},
		There: func() (bool, bool) { mu.Lock(); defer mu.Unlock(); return there, true }})
	defer s.Close()
	var link bytes.Buffer
	go func() {
		b := make([]byte, 999)
		for {
			n, err := s.Read(b)
			mu.Lock()
			link.Write(b[:n])
			mu.Unlock()
			if err != nil {
				return
			}
		}
	}()
	knock := framed(append([]byte("N\x01\x00\x00"), bytes.Repeat([]byte("AT\x7e\r"), 14)...))
	got := func(want string) {
		t.Helper()
		for i := 0; i < 400; i++ {
			mu.Lock()
			ok := strings.Contains(link.String(), want)
			mu.Unlock()
			if ok {
				return
			}
			time.Sleep(5 * time.Millisecond)
		}
		t.Fatal("Link never had that")
	}
	quiet := func() {
		t.Helper()
		time.Sleep(200 * time.Millisecond)
		c.mu.Lock()
		defer c.mu.Unlock()
		if c.said.Len() > 0 {
			t.Fatalf("it said %q", c.said.String())
		}
	}

	c.type_(knock) // which has ATs in it, and they aren't for the modem
	got(knock)
	quiet()
	time.Sleep(time.Second)
	dial := fmt.Sprintf("ATDT%s\r", l.Addr())
	c.type_("\rAT\r")
	c.hears(t, "OK")
	c.type_(dial)
	c.hears(t, "Hello")
	c.type_("~ATx~")
	c.hears(t, "~ATx~")

	// Link again, though no one hung up. It has every byte of the knock, and the modem has let go.
	mu.Lock()
	link.Reset()
	mu.Unlock()
	c.type_(knock)
	got(knock)
	time.Sleep(1100 * time.Millisecond)
	c.mu.Lock()
	c.said.Reset()
	c.mu.Unlock()
	c.type_("AT\r")
	c.hears(t, "OK")

	// The internet, and then something that dials without having hung up.
	c.type_("ATDT777\r")
	c.hears(t, "CONNECT")
	c.type_(framed([]byte{0xFF, 3, 0xC0, 0x21, 1, 1, 0, 4}))
	c.hears(t, "~")
	time.Sleep(1100 * time.Millisecond)
	c.type_("\rAT\r")
	c.hears(t, "OK")
	c.type_(dial)
	c.hears(t, "Hello")
	time.Sleep(400 * time.Millisecond) // for it to see that it is there
	mu.Lock()
	there = false
	mu.Unlock()
	time.Sleep(400 * time.Millisecond)
	c.type_("AT\r")
	c.hears(t, "OK")

	mu.Lock()
	on = false
	mu.Unlock()
	c.type_("AT\r")
	quiet()
}

func TestSpeeds(t *testing.T) {
	r, w := io.Pipe()
	c := &cable{r: r, w: w}
	had := make(chan int, 9)
	s := Share(c, Options{On: func() bool { return true }, Speed: func(n int) { had <- n }})
	defer s.Close()
	go io.Copy(io.Discard, s)
	c.type_("hello, this is only words\r")
	time.Sleep(300 * time.Millisecond)
	c.type_("\x80\x00\xf8\x1c\x80")
	if n := <-had; n != 9600 {
		t.Error(n)
	}
	c.type_("AT\r")
	c.hears(t, "OK")
	if testing.Short() {
		return
	}
	if n := <-had; n != 115200 { // when it's been quiet
		t.Error(n)
	}
}
