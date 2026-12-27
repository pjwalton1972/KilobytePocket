// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package phone is for when Link is inside an Android app, which has what an ordinary program there can't: the USB adapter that the
// cable's in, a browser, and the addresses. They talk by a socket that only the app can reach. Each call begins with a line that
// says what it's for: "phone", for lines of JSON both ways; "serial", and then it's the cable itself; or "web", for a browser.
package phone

import (
	"bufio"
	"encoding/json"
	"errors"
	"io"
	"net"
	"os"
	"strings"
	"sync"
	"time"
)

// Now is how things are with the phone.
type Now struct {
	USB       string   // the adapter that's plugged in, or ""
	Addresses []string // on WiFi, or its own hotspot
	Away      bool     // what's on the cable was ready, and isn't now
}

type Phone struct {
	Changed func()
	l       net.Listener
	mu      sync.Mutex
	now     Now
	control net.Conn
	serial  chan any // an io.ReadWriteCloser, or an error
	web     chan *Browser
	browser *Browser
}

// Open has the socket's path.
func Open(path string) (*Phone, error) {
	os.Remove(path)
	l, err := net.Listen("unix", path)
	if err != nil {
		return nil, err
	}
	os.Chmod(path, 0o600)
	p := &Phone{l: l, serial: make(chan any, 1), web: make(chan *Browser, 1)}
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go p.call(c)
		}
	}()
	return p, nil
}

func (p *Phone) Now() Now { p.mu.Lock(); defer p.mu.Unlock(); return p.now }

// Tell asks the app to do something, in its own time.
func (p *Phone) Tell(do string, on bool) { p.tell(map[string]any{"do": do, "on": on}) }

// Speed changes the cable's.
func (p *Phone) Speed(baud int) { p.tell(map[string]any{"do": "speed", "baud": baud}) }

func (p *Phone) tell(m map[string]any) {
	p.mu.Lock()
	defer p.mu.Unlock()
	if p.control != nil {
		b, _ := json.Marshal(m)
		p.control.SetWriteDeadline(time.Now().Add(5 * time.Second))
		p.control.Write(append(b, '\n'))
	}
}

// line has a call and what's been read of it.
type line struct {
	net.Conn
	r *bufio.Reader
}

func (l line) Read(b []byte) (int, error) { return l.r.Read(b) }

func put[T any](c chan T, v T, spare func(T)) {
	for {
		select {
		case c <- v:
			return
		case old := <-c:
			spare(old)
		}
	}
}

func shut(v any) {
	if c, ok := v.(io.Closer); ok {
		c.Close()
	}
}

func (p *Phone) call(c net.Conn) {
	l := line{c, bufio.NewReaderSize(c, 1<<16)}
	c.SetReadDeadline(time.Now().Add(10 * time.Second))
	what, err := l.r.ReadString('\n')
	c.SetReadDeadline(time.Time{})
	if err != nil {
		c.Close()
		return
	}
	switch strings.TrimSpace(what) {
	case "phone":
		p.mu.Lock()
		p.control = c
		p.mu.Unlock()
		for {
			b, err := l.r.ReadBytes('\n')
			if err != nil {
				break
			}
			var m struct {
				USB       *string
				Addresses []string
				Away      *bool
				Serial    string // why it can't be opened
			}
			if json.Unmarshal(b, &m) != nil {
				continue
			}
			if m.Serial != "" {
				put(p.serial, any(errors.New(m.Serial)), shut)
				continue
			}
			p.mu.Lock()
			if m.USB != nil {
				p.now.USB, p.now.Addresses = *m.USB, m.Addresses
			}
			if m.Away != nil {
				p.now.Away = *m.Away
			}
			p.mu.Unlock()
			if p.Changed != nil {
				p.Changed()
			}
		}
		p.mu.Lock()
		if p.control == c {
			p.control = nil
		}
		p.mu.Unlock()
		c.Close()
	case "serial":
		put(p.serial, any(l), shut)
	case "web":
		put(p.web, newBrowser(l), func(b *Browser) { b.Close() })
	default:
		c.Close()
	}
}

// Serial opens the cable: someone may have to say that it can.
func (p *Phone) Serial() (io.ReadWriteCloser, error) {
	select {
	case v := <-p.serial: // from before
		shut(v)
	default:
	}
	p.Tell("serial", true)
	select {
	case v := <-p.serial:
		if e, ok := v.(error); ok {
			return nil, e
		}
		return v.(io.ReadWriteCloser), nil
	case <-time.After(40 * time.Second):
		return nil, errors.New("The phone hasn't been told that it can use the adapter")
	}
}

// Web is its browser, which is started if it isn't there.
func (p *Phone) Web() (b *Browser, err error) {
	p.mu.Lock()
	b = p.browser
	p.mu.Unlock()
	if b != nil && b.Alive() {
		return b, nil
	}
	select {
	case v := <-p.web:
		v.Close()
	default:
	}
	p.Tell("web", true)
	select {
	case b = <-p.web:
	case <-time.After(20 * time.Second):
		return nil, errors.New("no browser")
	}
	p.mu.Lock()
	p.browser = b
	p.mu.Unlock()
	return b, nil
}

func (p *Phone) NoWeb() {
	p.mu.Lock()
	b := p.browser
	p.browser = nil
	p.mu.Unlock()
	if b != nil {
		b.Close()
		p.Tell("web", false)
	}
}

// ------------------------------------------------ the browser

// Refused is the browser saying no.
type Refused string

func (r Refused) Error() string { return string(r) }

// Browser is asked for things a line at a time, and says when something happens.
type Browser struct {
	c     line
	dead  chan struct{}
	mu    sync.Mutex
	next  int
	asked map[int]chan reply
	event func(json.RawMessage)
}

type reply struct {
	Value json.RawMessage
	Error string
}

func newBrowser(c line) *Browser {
	b := &Browser{c: c, dead: make(chan struct{}), asked: map[int]chan reply{}}
	go func() {
		for {
			s, err := c.r.ReadBytes('\n')
			if err != nil {
				break
			}
			var m struct {
				ID int
				reply
				Event string
			}
			if json.Unmarshal(s, &m) != nil {
				continue
			}
			b.mu.Lock()
			a, f := b.asked[m.ID], b.event
			delete(b.asked, m.ID)
			b.mu.Unlock()
			if m.Event != "" {
				if f != nil {
					f(s)
				}
			} else if a != nil {
				a <- m.reply
			}
		}
		c.Close()
		close(b.dead)
	}()
	return b
}

func (b *Browser) Close() { b.c.Close() }
func (b *Browser) Alive() bool {
	select {
	case <-b.dead:
		return false
	default:
		return true
	}
}
func (b *Browser) Listen(f func(json.RawMessage)) { b.mu.Lock(); b.event = f; b.mu.Unlock() }

// Ask waits up to so many seconds.
func (b *Browser) Ask(do string, wait int, with map[string]any) (json.RawMessage, error) {
	a := make(chan reply, 1)
	b.mu.Lock()
	b.next++
	n := b.next
	b.asked[n] = a
	m := map[string]any{"id": n, "do": do}
	for k, v := range with {
		m[k] = v
	}
	s, _ := json.Marshal(m)
	b.c.SetWriteDeadline(time.Now().Add(10 * time.Second))
	_, err := b.c.Write(append(s, '\n'))
	b.mu.Unlock()
	quiet := errors.New("the browser isn't answering")
	if err != nil {
		return nil, quiet
	}
	t := time.NewTimer(time.Duration(wait) * time.Second)
	defer t.Stop()
	select {
	case r := <-a:
		if r.Error != "" {
			return nil, Refused(r.Error)
		}
		return r.Value, nil
	case <-b.dead:
	case <-t.C:
	}
	b.mu.Lock()
	delete(b.asked, n)
	b.mu.Unlock()
	return nil, quiet
}
