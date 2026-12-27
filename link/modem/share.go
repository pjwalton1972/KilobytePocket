// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package modem

import (
	"io"
	"sync"
	"time"
)

// Options are what a cable can do, and what's wanted of it. All but On can be nil.
type Options struct {
	On      func() bool                // whether it's to be a modem at all
	Speed   func(baud int)             // changes the port's
	There   func() (there, known bool) // whether the other end says that it's ready
	Changed func(where string)         // what the modem's connected to now, or ""
}

// Speeds that an old program may have been set to. Ours comes first.
var speeds = []int{115200, 9600, 19200, 38400, 57600, 2400, 1200}

// shared is a cable that's read once, for both of the things that can be wanted of it: what's in Link's own frames is for whoever has
// this, and the rest is for the modem.
type shared struct {
	port    io.ReadWriteCloser
	o       Options
	m       *Modem
	frames  chan []byte
	left    []byte
	quit    chan struct{}
	once    sync.Once
	writing sync.Mutex
}

func Share(port io.ReadWriteCloser, o Options) io.ReadWriteCloser {
	s := &shared{port: port, o: o, frames: make(chan []byte, 256), quit: make(chan struct{})}
	go s.run()
	return s
}

func (s *shared) Read(b []byte) (int, error) {
	if len(s.left) == 0 {
		f, ok := <-s.frames
		if !ok {
			return 0, io.EOF
		}
		s.left = f
	}
	n := copy(b, s.left)
	s.left = s.left[n:]
	return n, nil
}
func (s *shared) Write(b []byte) (int, error) {
	s.writing.Lock()
	defer s.writing.Unlock()
	return s.port.Write(b)
}
func (s *shared) Close() error { s.once.Do(func() { close(s.quit) }); return s.port.Close() }

// knocks looks for a Psion's knock among anything at all: it means that whoever was using the modem has gone.
type knocks struct {
	raw, f []byte
	hidden bool
}

// see is given everything. It has the frame, as it came, if that was a good one that knock says is a knock.
func (k *knocks) see(x byte) (raw []byte, good, knock bool) {
	if x == 0x7E {
		c := uint16(0xFFFF)
		for _, b := range k.f {
			c = check(c, b)
		}
		good = len(k.f) >= 6 && c == 0xF0B8
		knock = good && k.f[0] == 'N' && len(k.f) == 62
		raw = append(append([]byte{0x7E}, k.raw...), 0x7E)
		k.raw, k.f, k.hidden = k.raw[:0], k.f[:0], false
		return raw, good, knock
	}
	if len(k.f) > 1300 {
		return nil, false, false
	}
	k.raw = append(k.raw, x)
	switch {
	case x == 0x7D:
		k.hidden = true
	case k.hidden:
		k.f, k.hidden = append(k.f, x^0x20), false
	default:
		k.f = append(k.f, x)
	}
	return nil, false, false
}

func (s *shared) run() {
	defer close(s.frames)
	in, wake := make(chan []byte, 16), make(chan struct{}, 1)
	go func() {
		defer close(in)
		for {
			b := make([]byte, 4096)
			n, err := s.port.Read(b)
			if n > 0 {
				select {
				case in <- b[:n]:
				case <-s.quit:
					return
				}
			}
			if err != nil {
				return
			}
		}
	}()
	s.m = New(func() {
		select {
		case wake <- struct{}{}:
		default:
		}
	})
	defer s.m.HangUp()
	began := time.Now()
	now := func() int64 { return time.Since(began).Milliseconds() + 100000 }
	var k knocks
	var stray []byte                // something that may be a modem's command, though it's busy being the internet
	var flag, came, known, at int64 // when there was a frame's mark, or anything, or something that made sense, or the modem's lines were looked at
	speed, odd, all := 0, 0, 0      // of what's come lately, how much looks like the wrong speed
	was, there := "", false
	tick := time.NewTicker(50 * time.Millisecond)
	defer tick.Stop()
	for {
		select {
		case b, ok := <-in:
			if !ok {
				return
			}
			t := now()
			s.m.now = t
			var frames []byte
			for _, x := range b {
				quiet := t - came
				raw, good, knock := k.see(x)
				if good {
					known = t
				}
				if s.m.online {
					if knock {
						s.m.HangUp()
						s.m.line = nil
						frames = append(frames, raw...)
						flag, came = t, t
						continue
					}
					// Dialling again, as whatever was there has started afresh.
					if s.m.ppp != nil {
						if stray != nil || quiet > 1000 {
							if c := x &^ 0x20; x == '\r' || x == '\n' || c == 'A' || c == 'T' && len(stray) > 0 && stray[len(stray)-1]&^0x20 == 'A' {
								stray = append(stray, x)
								if c == 'T' {
									s.m.HangUp()
									for _, y := range stray {
										s.m.Take(y)
									}
									stray = nil
								}
								came = t
								continue
							}
						}
						for _, y := range stray {
							s.m.Take(y)
						}
						stray = nil
					}
					came = t
					s.m.Take(x)
					continue
				}
				came = t
				frames = append(frames, x)
				if x == 0x7E {
					flag = t
				}
				all++
				if x > 126 || x < 32 && x != '\r' && x != '\n' {
					odd++
				}
				if on := s.o.On(); on && (t-flag > 1000 || len(s.m.line) > 1 || s.m.dialling != nil) {
					s.m.Take(x)
					if len(s.m.line) > 1 {
						known = t
					}
				} else if on {
					if s.m.recent = s.m.recent<<8 | uint32(x); s.m.recent == 0x7EFF7D23 { // PPP starts with a frame's mark too
						s.m.recent = 0x7EFF7D
						s.m.Take(x)
					}
				}
			}
			if len(frames) > 0 {
				select {
				case s.frames <- frames:
				case <-s.quit:
					return
				}
			}
		case <-wake:
		case <-tick.C:
		case <-s.quit:
			return
		}
		t := now()
		s.m.Frame(t)
		if len(s.m.Out) > 0 {
			if _, err := s.Write(s.m.Out); err != nil {
				return
			}
			s.m.Out = s.m.Out[:0]
		}
		if w := s.m.Where(); w != was {
			if was = w; s.o.Changed != nil {
				s.o.Changed(w)
			}
		}
		if s.o.There != nil && s.m.carrier() && t-at > 200 {
			at = t
			if now, ok := s.o.There(); ok {
				if there && !now { // it's been put away, or switched off
					s.m.HangUp()
				}
				there = now
			}
		} else if !s.m.carrier() {
			there = false
		}
		// Gibberish: it's at some other speed. The next time it tries, that may be the right one.
		if s.o.Speed != nil && !s.m.carrier() {
			if t-came > 150 && all > 0 {
				if odd*2 > all && all >= 3 && t-known > 20000 {
					speed = (speed + 1) % len(speeds)
					s.o.Speed(speeds[speed])
				}
				all, odd = 0, 0
			}
			if speed != 0 && t-came > 8000 {
				speed = 0
				s.o.Speed(speeds[0])
			}
		}
	}
}
