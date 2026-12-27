// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package modem makes a computer or a phone be a modem for whatever's on the cable, so that a Psion's Terminal, and DOS, can get to the
// internet through it. It's core/modem.cpp, ppp.cpp and internet.cpp of the emulator over again, with Go's connections.
package modem

import (
	"context"
	"fmt"
	"net"
	"net/netip"
	"strconv"
	"strings"
	"time"
)

// Modem is given what comes down the cable, a byte at a time, and has what's to go back in Out. It isn't for more than one goroutine.
type Modem struct {
	Out  []byte
	wake func() // something has come, so it should have a turn

	line, last         []byte
	echo, words, quiet bool
	online             bool
	escape             byte
	client             int
	recent             uint32
	now, spoke         int64
	pluses             int
	plusAt             int64
	ppp                *ppp
	call               *call
	dialling           chan *call
	stop               context.CancelFunc
	where              string
	telnet, plain      bool
	telnetStep         int
	telnetVerb         byte
	port               int
}

const (
	ok        = 0
	connect   = 1
	noCarrier = 3
	wrong     = 4
	noAnswer  = 8
)

func New(wake func()) *Modem { return &Modem{wake: wake, echo: true, words: true, escape: '+'} }

func (m *Modem) carrier() bool { return m.ppp != nil || m.call != nil }

// Where is what it's connected to, or "".
func (m *Modem) Where() string {
	if m.carrier() {
		return m.where
	}
	return ""
}

func (m *Modem) HangUp() {
	if m.call != nil {
		m.call.close()
	}
	if m.stop != nil {
		m.stop()
	}
	if m.ppp != nil {
		m.ppp.net.close()
	}
	m.call, m.stop, m.dialling, m.ppp = nil, nil, nil, nil
	m.online, m.telnet, m.telnetStep, m.pluses = false, false, 0, 0
}

func (m *Modem) say(s string) { m.Out = append(m.Out, s...) }

func (m *Modem) reply(r int) {
	if m.quiet {
		return
	}
	if !m.words {
		m.say(strconv.Itoa(r) + "\r")
		return
	}
	m.say("\r\n" + map[int]string{ok: "OK", connect: "CONNECT 115200", noCarrier: "NO CARRIER", wrong: "ERROR", noAnswer: "NO ANSWER"}[r] + "\r\n")
}

func (m *Modem) start(p *ppp) {
	m.ppp, m.online, m.spoke, m.where = p, true, m.now, "the internet"
}

func (m *Modem) Take(b byte) {
	if m.online {
		// A second's quiet, three pluses and another second's quiet: back to commands.
		if b == m.escape && (m.pluses > 0 && m.now-m.plusAt < 1000 && m.pluses < 3 || m.pluses == 0 && m.now-m.spoke >= 1000) {
			m.pluses++
		} else {
			m.pluses = 0
		}
		m.plusAt, m.spoke = m.now, m.now
		if m.ppp != nil {
			m.ppp.take(b)
			return
		}
		m.call.out = append(m.call.out, b)
		if m.telnet && b == 255 {
			m.call.out = append(m.call.out, b)
		}
		return
	}
	if m.dialling != nil { // any key stops it
		if b != '\n' {
			m.HangUp()
			m.reply(noCarrier)
		}
		return
	}
	// A computer that thinks this is a cable to the internet: the start of PPP, or what Windows says first.
	m.recent = m.recent<<8 | uint32(b)
	if m.recent == 0x7EFF7D23 {
		m.line = nil
		m.start(newPPP(m.wake))
		for s := 24; s >= 0; s -= 8 {
			m.ppp.take(byte(m.recent >> s))
		}
		return
	}
	// Nothing is said, or echoed, until there's an AT: it may not be a modem that it wants.
	if len(m.line) == 0 || len(m.line) == 1 && m.line[0]|32 == 'a' {
		switch {
		case len(m.line) == 0:
			if b|32 == 'a' {
				m.line = []byte{b}
			} else if b == "CLIENT"[m.client] {
				m.client++
			} else if m.client = 0; b == 'C' {
				m.client = 1
			}
		case b|32 == 't':
			m.line = append(m.line, b)
			if m.echo {
				m.say(string(m.line))
			}
		case b == '/':
			m.line = nil
			if m.echo {
				m.say("A/")
			}
			m.command(string(m.last))
		case b|32 != 'a':
			m.line = nil
		}
		if m.client == 6 {
			m.client = 0
			m.say("CLIENTSERVER")
		}
		return
	}
	if m.echo && b != '\n' {
		m.Out = append(m.Out, b)
	}
	if b == 8 || b == 127 {
		if len(m.line) > 2 {
			m.line = m.line[:len(m.line)-1]
		}
		return
	}
	if b != '\r' {
		if len(m.line) < 300 && b >= 32 {
			m.line = append(m.line, b)
		}
		return
	}
	m.last, m.line = m.line[2:], nil
	m.command(string(m.last))
}

// number is the digits at the start of s, and how many there are.
func number(s string) (v, n int) {
	for n < len(s) && s[n] >= '0' && s[n] <= '9' && v < 1e6 {
		v = v*10 + int(s[n]-'0')
		n++
	}
	return v, n
}

func (m *Modem) command(s string) {
	at := func(i int) byte {
		if i < len(s) {
			return s[i]
		}
		return 0
	}
	for i := 0; i < len(s); {
		c := s[i] & 0x7F
		i++
		if c == ' ' {
			continue
		}
		if c >= 'a' {
			c -= 32
		}
		if c == '+' { // only what it can do about faxes, which is nothing
			switch rest := s[i:]; rest {
			case "FCLASS=?", "FCLASS?":
				m.say("\r\n0\r\n")
			case "FCLASS=0":
			default:
				m.reply(wrong)
				return
			}
			break
		}
		if c == '$' { // its WiFi and its speed aren't for this one to change
			m.reply(ok)
			return
		}
		if c == 'N' && at(i)|32 == 'e' && at(i+1)|32 == 't' {
			i += 2
			m.plain = at(i) == '0'
			i++
			continue
		}
		if c == '&' || c == '%' || c == '\\' || c == '*' {
			if i < len(s) {
				i++
			}
			_, n := number(s[i:])
			i += n
			continue
		}
		if c == 'D' {
			m.dial(s[i:])
			return
		}
		v, n := number(s[i:])
		i += n
		switch c {
		case 'E':
			m.echo = v != 0
		case 'V':
			m.words = v != 0
		case 'Q':
			m.quiet = v != 0
		case 'H':
			m.HangUp()
		case 'O':
			if m.carrier() {
				m.online, m.spoke, m.pluses = true, m.now, 0
				m.reply(connect)
			} else {
				m.reply(noCarrier)
			}
			return
		case 'A':
			m.reply(noCarrier)
			return
		case 'I':
			m.say("\r\nKilobyte Pocket Link\r\n")
		case 'Z':
			m.HangUp()
			m.echo, m.words, m.quiet, m.escape, m.plain = true, true, false, '+', false
		case 'S':
			if at(i) == '=' {
				x, n := number(s[i+1:])
				if v == 2 {
					m.escape = byte(x)
				}
				i += 1 + n
			} else if at(i) == '?' {
				i++
				m.say("\r\n" + map[bool]string{true: "043", false: "000"}[v == 2] + "\r\n")
			}
		case 'B', 'C', 'L', 'M', 'N', 'P', 'T', 'W', 'X', 'Y', ',', ';':
		default:
			m.reply(wrong)
			return
		}
	}
	m.reply(ok)
}

func (m *Modem) dial(to string) {
	m.HangUp()
	to = strings.NewReplacer(" ", "", "\"", "", ";", "").Replace(to)
	if to == "" {
		m.reply(wrong)
		return
	}
	// Digits, and what goes with them: waiting for a tone, tones or pulses, pauses.
	if strings.Trim(to, "0123456789#*,+-()wWtTpP@!") == "" && strings.ContainsAny(to, "0123456789") {
		m.reply(connect)
		m.start(newPPP(m.wake))
		return
	}
	// T for tones comes before a name too, usually: ATDTexample.com. A name that starts with one needs two.
	if to[0]|32 == 't' || to[0]|32 == 'p' {
		to = to[1:]
	}
	m.port = 23
	if i := strings.LastIndexByte(to, ':'); i >= 0 {
		n, err := strconv.Atoi(to[i+1:])
		if err != nil || n < 1 || n > 65535 {
			m.reply(wrong)
			return
		}
		m.port, to = n, to[:i]
	}
	m.where = to
	if m.port != 23 && m.port != 22 {
		m.where = fmt.Sprint(to, ":", m.port)
	}
	ctx, stop := context.WithTimeout(context.Background(), 60*time.Second)
	c := make(chan *call, 1)
	m.dialling, m.stop = c, stop
	port := m.port
	go func() {
		k, _ := (&net.Dialer{}).DialContext(ctx, "tcp4", net.JoinHostPort(to, strconv.Itoa(port)))
		if k == nil {
			c <- nil
		} else if ctx.Err() != nil {
			k.Close()
			return
		} else {
			c <- newCall(k, m.wake)
		}
		m.wake()
	}()
}

// Frame is its turn: milliseconds only go up.
func (m *Modem) Frame(ms int64) {
	m.now = ms
	if m.online && m.pluses == 3 && ms-m.plusAt >= 1000 {
		m.online, m.pluses = false, 0
		m.reply(ok)
	}
	if m.dialling != nil {
		select {
		case c := <-m.dialling:
			m.dialling = nil
			if c == nil {
				m.HangUp()
				m.reply(noCarrier)
				break
			}
			m.call, m.online, m.telnet, m.spoke = c, true, m.port == 23 && !m.plain, ms
			m.reply(connect)
		default:
		}
	}
	if m.ppp != nil {
		if m.ppp.poll(ms); m.ppp.over {
			m.Out = append(m.Out, m.ppp.out...)
			m.HangUp()
			m.reply(noCarrier)
		} else if m.online {
			m.Out = append(m.Out, m.ppp.out...)
			m.ppp.out = nil
		}
		return
	}
	if m.call == nil {
		return
	}
	m.call.push()
	for m.online && len(m.Out) < 4096 {
		b := m.call.pull()
		if b == nil {
			break
		}
		if m.telnet {
			b = m.untelnet(b)
		}
		m.Out = append(m.Out, b...)
	}
	if m.online && m.call.gone() {
		m.HangUp()
		m.reply(noCarrier)
	}
}

// untelnet takes out what telnet asks for, between the text, and answers it.
func (m *Modem) untelnet(b []byte) (o []byte) {
	for _, c := range b {
		switch m.telnetStep {
		case 0:
			if c == 255 {
				m.telnetStep = 1
			} else {
				o = append(o, c)
			}
		case 1:
			switch {
			case c == 255:
				o = append(o, c)
				m.telnetStep = 0
			case c >= 251 && c <= 254:
				m.telnetVerb, m.telnetStep = c, 2
			case c == 250:
				m.telnetStep = 3
			default:
				m.telnetStep = 0
			}
		case 2:
			fine := c == 0 || c == 1 || c == 3 // eight bits, it echoes, and no "go ahead"
			if m.telnetVerb == 251 {
				m.call.out = append(m.call.out, 255, map[bool]byte{true: 253, false: 254}[fine], c)
			}
			if m.telnetVerb == 253 {
				m.call.out = append(m.call.out, 255, map[bool]byte{true: 251, false: 252}[fine && c != 1], c)
			}
			m.telnetStep = 0
		case 3:
			if c == 255 {
				m.telnetStep = 4
			}
		case 4:
			if m.telnetStep = 3; c == 240 {
				m.telnetStep = 0
			}
		}
	}
	return o
}

// ------------------------------------------------ connections

// call is a connection that no one waits for: what's to go is in out, and what has come is asked for.
type call struct {
	c        net.Conn
	out      []byte
	to, from chan []byte
	left     []byte // some of what came, for next time
	ended    bool   // there's no more to come
	shut     bool
	failed   chan struct{}
	stop     chan struct{}
	wake     func()
}

func newCall(c net.Conn, wake func()) *call {
	k := &call{c: c, to: make(chan []byte, 4), from: make(chan []byte, 4), failed: make(chan struct{}, 2), stop: make(chan struct{}), wake: wake}
	go func() {
		for {
			b := make([]byte, 2048)
			n, err := c.Read(b)
			if n > 0 {
				select {
				case k.from <- b[:n]:
					wake()
				case <-k.stop:
					return
				}
			}
			if err != nil {
				if e, ok := err.(net.Error); ok && !e.Timeout() {
					k.failed <- struct{}{}
				}
				close(k.from)
				wake()
				return
			}
		}
	}()
	go func() {
		for {
			select {
			case b, ok := <-k.to:
				if !ok {
					if t, ok := c.(*net.TCPConn); ok {
						t.CloseWrite()
					}
					return
				}
				if _, err := c.Write(b); err != nil {
					k.failed <- struct{}{}
					wake()
					return
				}
				wake()
			case <-k.stop:
				return
			}
		}
	}()
	return k
}

// push hands over what there's room for.
func (k *call) push() {
	for len(k.out) > 0 && !k.shut {
		n := min(len(k.out), 2048)
		select {
		case k.to <- append([]byte{}, k.out[:n]...):
			k.out = k.out[n:]
		default:
			return
		}
	}
}

func (k *call) finish() {
	if !k.shut {
		k.shut = true
		close(k.to)
	}
}

func (k *call) pull() []byte {
	select {
	case b, ok := <-k.from:
		if !ok {
			k.ended = true
		}
		return b
	default:
		return nil
	}
}

func (k *call) broken() bool {
	select {
	case <-k.failed:
		return true
	default:
		return false
	}
}
func (k *call) gone() bool { return k.ended || k.broken() }
func (k *call) close()     { close(k.stop); k.c.Close() }

// lookup finds a name's address, without anyone waiting.
func lookup(name string, wake func()) chan uint32 {
	c := make(chan uint32, 1)
	go func() {
		ctx, stop := context.WithTimeout(context.Background(), 15*time.Second)
		defer stop()
		l, _ := net.DefaultResolver.LookupNetIP(ctx, "ip4", name)
		a := uint32(0)
		if len(l) > 0 {
			b := l[0].Unmap().As4()
			a = get32(b[:])
		}
		c <- a
		wake()
	}()
	return c
}

func addr(a uint32) netip.Addr {
	return netip.AddrFrom4([4]byte{byte(a >> 24), byte(a >> 16), byte(a >> 8), byte(a)})
}
