// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package wire has messages to and from a Psion, in order and none missing, over a cable or a network. pocket5mx/stream.cpp is
// the other end.
package wire

import (
	"bytes"
	"context"
	"errors"
	"io"
	"sync"
	"time"

	"kilobyte.uk/pocketlink/tunnel"
)

const (
	window  = 6
	piece   = 900
	biggest = 1 << 20
)

// Handlers are what's done for the Psions that call.
type Handlers struct {
	Key   func(id string) []byte // that goes with who one says it is, or nil
	Found func(*Stream)          // one that wants its files looked after
	// Ask is for one that wants a page or its email. add sends some of the answer, which ends with a D or an E.
	Ask  func(ctx context.Context, s *Stream, request []byte, add func(kind byte, b []byte))
	Bad  func() // someone got it wrong
	Once bool   // it's one call, and not a cable where another can follow
}

var ErrGone = errors.New("the Psion has gone")

// Stream is one connection, from a Psion's first knock till it goes.
type Stream struct {
	T        *tunnel.Tunnel
	ID       string // what it knocked as
	Who      string // whose it is, for whoever answers it to keep
	Messages chan []byte
	send     chan []byte
	closed   chan struct{}
	once     sync.Once
}

func (s *Stream) Close()              { s.once.Do(func() { close(s.closed) }) }
func (s *Stream) Gone() chan struct{} { return s.closed }

// Send waits if there's a lot on its way already.
func (s *Stream) Send(m []byte) error {
	select {
	case s.send <- m:
		return nil
	case <-s.closed:
		return ErrGone
	}
}

func check(c uint16, b []byte) uint16 {
	for _, x := range b {
		c ^= uint16(x)
		for i := 0; i < 8; i++ {
			if c&1 != 0 {
				c = c>>1 ^ 0x8408
			} else {
				c >>= 1
			}
		}
	}
	return c
}

func frame(b []byte) []byte {
	c := ^check(0xFFFF, b)
	o := []byte{0x7E}
	for _, x := range append(append([]byte{}, b...), byte(c), byte(c>>8)) {
		switch x {
		case 0x7E, 0x7D, 0x11, 0x13, 0xFF:
			o = append(o, 0x7D, x^0x20)
		default:
			o = append(o, x)
		}
	}
	return append(o, 0x7E)
}

// Serve looks after whoever knocks on c, one after another, until it closes.
func Serve(c io.ReadWriteCloser, h Handlers) {
	frames := make(chan []byte, 64)
	quit := make(chan struct{})
	defer close(quit)
	go read(c, frames, quit)
	var s *line
	defer func() {
		if s != nil {
			s.end()
		}
	}()
	tick := time.NewTicker(100 * time.Millisecond)
	defer tick.Stop()
	for {
		var send chan []byte
		var closed, more chan struct{}
		if s != nil && s.web != nil {
			closed, more = s.closed, s.web.more
		} else if s != nil {
			closed = s.closed
			if len(s.out) < window*2 {
				send = s.send
			}
		}
		select {
		case f, ok := <-frames:
			if !ok {
				return
			}
			if f[0] == 'N' && len(f) == 60 {
				if s != nil && bytes.Equal(f, s.knock) {
					if !s.met { // it didn't hear
						c.Write(s.reply)
					}
					continue
				}
				k := h.Key(string(f[4:12]))
				if k == nil {
					h.Bad()
					continue
				}
				t, err := tunnel.Answer(f[4:], k)
				if err != nil {
					h.Bad()
					continue
				}
				if s != nil {
					s.end()
				}
				now := time.Now()
				s = &line{Stream: &Stream{T: t, ID: string(f[4:12]), Messages: make(chan []byte, 64), send: make(chan []byte), closed: make(chan struct{})},
					c: c, knock: f, reply: frame(append([]byte{'n', 0, 0, 0}, t.Reply...)), heard: now, at: now, said: now}
				c.Write(s.reply)
			} else if s != nil && f[0] == 'C' {
				if b, ok := s.T.Open(f[1:]); ok && len(b) >= 4 {
					switch {
					case s.web != nil || !s.met && b[0] == 'Q':
						if s.web == nil {
							s.met, s.web = true, &asker{had: 0, request: -1, more: make(chan struct{}, 1)}
						}
						s.heard = time.Now()
						s.asked(b, h.Ask)
					case !s.met && (b[0] == 'm' || b[0] == 'M'):
						s.met = true
						go h.Found(s.Stream)
						s.take(b)
					case s.met:
						s.take(b)
					}
				}
			}
		case m := <-send:
			for {
				n := min(len(m), piece)
				kind := byte('m')
				if n == len(m) {
					kind = 'M'
				}
				s.out = append(s.out, append([]byte{kind}, m[:n]...))
				m = m[n:]
				if len(m) == 0 {
					break
				}
			}
		case <-more:
		case <-closed:
			if s.web == nil {
				s.seal('x', 0, nil)
			}
			s.end()
			s = nil
			if h.Once {
				return
			}
			continue
		case <-tick.C:
		}
		if s != nil && !s.push() {
			s.end()
			s = nil
			if h.Once {
				return
			}
		}
	}
}

func read(c io.Reader, frames chan []byte, quit chan struct{}) {
	defer close(frames)
	b := make([]byte, 4096)
	var f []byte
	hidden := false
	for {
		n, err := c.Read(b)
		for _, x := range b[:n] {
			switch {
			case x == 0x7E:
				if len(f) >= 6 && check(0xFFFF, f) == 0xF0B8 {
					select {
					case frames <- f[: len(f)-2 : len(f)-2]:
					case <-quit:
						return
					}
				}
				f, hidden = nil, false
			case x == 0x7D:
				hidden = true
			default:
				if hidden {
					x, hidden = x^0x20, false
				}
				if len(f) < 1200 {
					f = append(f, x)
				}
			}
		}
		if err != nil {
			return
		}
	}
}

type line struct {
	*Stream
	c                      io.Writer
	knock, reply           []byte
	met                    bool // it's got the reply
	web                    *asker
	out                    [][]byte
	going, tries           int
	first, next            uint16
	coming                 []byte
	owed                   bool
	at, heard, said, again time.Time
}

func (s *line) seal(kind byte, n uint16, b []byte) {
	s.c.Write(frame(append([]byte{'C'}, s.T.Seal(append([]byte{kind, 0, byte(n), byte(n >> 8)}, b...))...)))
	s.said = time.Now()
}

func (s *line) take(b []byte) {
	now := time.Now()
	s.heard = now
	n := uint16(b[2]) | uint16(b[3])<<8
	switch b[0] {
	case 'x':
		s.Close()
	case 'a':
		done := int(n - s.first)
		if done > 0 && done <= len(s.out) {
			s.out = s.out[done:]
			s.first, s.tries, s.at = n, 0, now
			s.going = max(0, s.going-done)
		} else if done == 0 && s.going > 0 && len(b) > 4 && now.Sub(s.again) > time.Second/2 { // it's missed one
			s.again, s.going = now, 0
		}
	case 'm', 'M':
		if n != s.next {
			s.owed = true
			if n-s.next < 100 && now.Sub(s.again) > time.Second/4 {
				s.again, s.owed = now, false
				s.seal('a', s.next, []byte("?"))
			}
			return
		}
		s.next++
		s.owed = true
		s.coming = append(s.coming, b[4:]...)
		if len(s.coming) > biggest {
			s.coming = nil
		}
		if b[0] == 'M' {
			select {
			case s.Messages <- s.coming:
			case <-time.After(20 * time.Second): // no one's taking them
				s.Close()
			}
			s.coming = nil
		}
		if b[0] == 'M' || s.next%3 == 0 {
			s.owed = false
			s.seal('a', s.next, nil)
		}
	}
}

// push sends what there is to send. False if there's no one there.
func (s *line) push() bool {
	if s.web != nil {
		s.pour()
		return time.Since(s.heard) < 10*time.Minute
	}
	now := time.Now()
	if now.Sub(s.heard) > 25*time.Second {
		return false
	}
	select {
	case <-s.closed:
		return true // the next time round says goodbye
	default:
	}
	if !s.met {
		return true
	}
	if s.going > 0 && now.Sub(s.at) > 2*time.Second {
		s.at = now
		s.tries++
		if s.tries > 10 {
			return false
		}
		s.going = 0
	}
	for s.going < window && s.going < len(s.out) {
		if s.going == 0 {
			s.at = time.Now()
		}
		p := s.out[s.going]
		s.seal(p[0], s.first+uint16(s.going), p[1:])
		s.going++
		s.owed = false
	}
	if s.owed || now.Sub(s.said) > 8*time.Second {
		s.owed = false
		s.seal('a', s.next, nil)
	}
	return true
}

// end is for when it's gone, one way or another.
func (s *line) end() {
	s.Close()
	if s.web != nil && s.web.cancel != nil {
		s.web.cancel()
	}
}

// asker is how pages and email go: a Psion asks, and what's sent is in small numbered pieces, which it asks for again if they're damaged.
type asker struct {
	mu        sync.Mutex
	request   int
	pieces    [][]byte // each with its kind in front
	sent, had int
	more      chan struct{} // there's more to send
	cancel    context.CancelFunc
}

const (
	chunk = 512
	ahead = 24
)

func (s *line) webSeal(kind byte, n int, b []byte) {
	s.c.Write(frame(append([]byte{'C'}, s.T.Seal(append([]byte{kind, byte(s.web.request), byte(n), byte(n >> 8)}, b...))...)))
}

func (s *line) asked(b []byte, ask func(context.Context, *Stream, []byte, func(byte, []byte))) {
	w := s.web
	kind, request, index := b[0], int(b[1]), int(b[2])|int(b[3])<<8
	switch {
	case kind == 'X':
		s.Close()
	case kind == 'Q' && request == w.request: // it wasn't sure that we'd heard
		w.sent = w.had
		s.webSeal('H', 0, nil)
	case kind == 'Q':
		if w.cancel != nil {
			w.cancel()
		}
		ctx, cancel := context.WithCancel(context.Background())
		n := &asker{request: request, more: w.more, cancel: cancel}
		s.web = n
		go ask(ctx, s.Stream, append([]byte{}, b[4:]...), func(kind byte, b []byte) {
			if ctx.Err() != nil {
				return
			}
			n.mu.Lock()
			for {
				k := kind
				c := b[:min(len(b), chunk)]
				if b = b[len(c):]; len(b) > 0 {
					k |= 0x80
				}
				n.pieces = append(n.pieces, append([]byte{k}, c...))
				if len(b) == 0 {
					break
				}
			}
			n.mu.Unlock()
			select {
			case n.more <- struct{}{}:
			default:
			}
		})
	case request == w.request:
		w.mu.Lock()
		all := len(w.pieces)
		w.mu.Unlock()
		if index > all {
			return
		}
		w.had = max(w.had, index)
		if kind == 'R' {
			w.sent = min(w.sent, index)
			s.webSeal('H', 0, nil) // still here
		}
	}
}

func (s *line) pour() {
	w := s.web
	for w.request >= 0 && w.sent < w.had+ahead {
		w.mu.Lock()
		if w.sent >= len(w.pieces) {
			w.mu.Unlock()
			return
		}
		p := w.pieces[w.sent]
		w.mu.Unlock()
		s.webSeal(p[0], w.sent, p[1:])
		w.sent++
	}
}
