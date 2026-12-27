// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package wire has messages to and from a Psion, in order and none missing, over a cable or a network. pocket5mx/stream.cpp is
// the other end.
package wire

import (
	"bytes"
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

// Key finds the key that goes with who a Psion says it is, or nil.
type Key func(id string) []byte

var ErrGone = errors.New("the Psion has gone")

// Stream is one connection, from a Psion's first knock till it goes.
type Stream struct {
	T        *tunnel.Tunnel
	ID       string // what it knocked as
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

// Serve looks after whoever knocks on c, one after another, until it closes. bad: someone got it wrong.
func Serve(c io.ReadWriteCloser, key Key, found func(*Stream), bad func()) {
	frames := make(chan []byte, 64)
	quit := make(chan struct{})
	defer close(quit)
	go read(c, frames, quit)
	var s *line
	defer func() {
		if s != nil {
			s.Close()
		}
	}()
	tick := time.NewTicker(100 * time.Millisecond)
	defer tick.Stop()
	for {
		var send chan []byte
		var closed chan struct{}
		if s != nil {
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
				k := key(string(f[4:12]))
				if k == nil {
					bad()
					continue
				}
				t, err := tunnel.Answer(f[4:], k)
				if err != nil {
					bad()
					continue
				}
				if s != nil {
					s.Close()
				}
				now := time.Now()
				s = &line{Stream: &Stream{T: t, ID: string(f[4:12]), Messages: make(chan []byte, 64), send: make(chan []byte), closed: make(chan struct{})},
					c: c, knock: f, reply: frame(append([]byte{'n', 0, 0, 0}, t.Reply...)), heard: now, at: now, said: now}
				c.Write(s.reply)
				go found(s.Stream)
			} else if s != nil && f[0] == 'C' {
				if b, ok := s.T.Open(f[1:]); ok && len(b) >= 4 {
					s.take(b)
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
		case <-closed:
			s.seal('x', 0, nil)
			s = nil
			continue
		case <-tick.C:
		}
		if s != nil && !s.push() {
			s.Close()
			s = nil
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
	s.heard, s.met = now, true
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
