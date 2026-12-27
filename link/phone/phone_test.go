// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package phone

import (
	"crypto/tls"
	"io"
	"net"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestCable(t *testing.T) {
	at := filepath.Join(t.TempDir(), "s")
	p, err := Open(at)
	if err != nil {
		t.Skip(err) // (Windows may not have them)
	}
	told := make(chan bool, 9)
	p.Changed = func() { told <- true }
	call := func(what string) net.Conn {
		c, err := net.Dial("unix", at)
		if err != nil {
			t.Fatal(err)
		}
		io.WriteString(c, what+"\n")
		return c
	}
	c := call("phone")
	io.WriteString(c, `{"usb":"An adapter","addresses":["10.0.0.2"]}`+"\n")
	<-told
	if n := p.Now(); n.USB != "An adapter" || len(n.Addresses) != 1 {
		t.Error(n)
	}
	go func() { c.Read(make([]byte, 99)); io.WriteString(c, `{"serial":"It's stuck"}`+"\n") }()
	if _, err := p.Serial(); err == nil || err.Error() != "It's stuck" {
		t.Error(err)
	}
	go func() { c.Read(make([]byte, 99)); io.WriteString(call("serial"), "~hello") }()
	s, err := p.Serial()
	if err != nil {
		t.Fatal(err)
	}
	b := make([]byte, 6)
	if io.ReadFull(s, b); string(b) != "~hello" {
		t.Errorf("%q", b)
	}
}

// For Android's emulator: whether names can be looked up there, and secure connections trusted.
func TestWorld(t *testing.T) {
	if os.Getenv("POCKET_WORLD") == "" {
		t.Skip("only when it's asked for")
	}
	c, err := tls.DialWithDialer(&net.Dialer{Timeout: 20 * time.Second}, "tcp", "github.com:443", nil)
	if err != nil {
		t.Fatal(err)
	}
	c.Close()
}
