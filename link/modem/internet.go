// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package modem

import (
	"net"
	"strings"
)

// internet is the internet, for a computer that can only send and receive IP packets. Each of its connections becomes one of ours, made
// in the ordinary way, so it needs no special permission.
type internet struct {
	wake      func()
	tcps      []*tcp
	udps      []*udp
	questions []*question
	packets   [][]byte
	now       int64
	id        uint16
}

const (
	gateway = 0x0A000202 // 10.0.2.2, .3 and .15
	names   = 0x0A000203
	guest   = 0x0A00020F

	fin = 1
	syn = 2
	rst = 4
	psh = 8
	ack = 16

	room = 16384
)

type tcp struct {
	me, there         uint32
	port, to          uint16
	dialling          chan *call
	c                 *call // in c.out is what's from the computer
	state             int
	next, first, sent uint32 // what's expected of it; the oldest not acknowledged; the next to send
	window, offered   uint32 // offered: the room it was last told about
	most              int
	out               []byte // for the computer, from "first"

	ended, finSent, itEnded, tell, dead bool
	since, wait                         int64
	tries                               int
}

const (
	connecting = iota
	answered
	opened
)

type udp struct {
	me, there uint32
	port, to  uint16
	c         net.Conn
	from      chan []byte
	used      int64
}

type question struct {
	me, there uint32
	port      uint16
	asked     []byte
	answer    chan uint32
}

func get16(b []byte) uint16              { return uint16(b[0])<<8 | uint16(b[1]) }
func get32(b []byte) uint32              { return uint32(get16(b))<<16 | uint32(get16(b[2:])) }
func put16(b []byte, x uint32) []byte    { return append(b, byte(x>>8), byte(x)) }
func put32(b []byte, x uint32) []byte    { return put16(put16(b, x>>16), x) }
func write16(b []byte, at int, x uint16) { b[at], b[at+1] = byte(x>>8), byte(x) }

func sum(b []byte, s uint32) uint32 {
	for ; len(b) > 1; b = b[2:] {
		s += uint32(get16(b))
	}
	if len(b) > 0 {
		s += uint32(b[0]) << 8
	}
	return s
}
func fold(s uint32) uint16 {
	for s>>16 != 0 {
		s = s&0xFFFF + s>>16
	}
	return ^uint16(s)
}
func withAddresses(from, to uint32, protocol int, b []byte) uint32 {
	return sum(b, from>>16+from&0xFFFF+to>>16+to&0xFFFF+uint32(protocol)+uint32(len(b)))
}

// allowed: not this computer's own services, nor everyone's at once.
func allowed(a uint32) bool { return a>>24 != 0 && a>>24 != 127 && a>>28 < 14 }

func (n *internet) close() {
	for _, t := range n.tcps {
		t.close()
	}
	for _, u := range n.udps {
		u.c.Close()
	}
	n.tcps, n.udps = nil, nil
}

func (n *internet) ip(protocol int, from, to uint32, body []byte) {
	b := put16([]byte{0x45, 0}, uint32(20+len(body)))
	b = put16(put16(b, uint32(n.id)), 0x4000)
	n.id++
	b = put32(put32(append(b, 64, byte(protocol), 0, 0), from), to)
	write16(b, 10, fold(sum(b, 0)))
	n.packets = append(n.packets, append(b, body...))
}

func (n *internet) send(p []byte) {
	if len(p) < 20 || p[0]>>4 != 4 {
		return
	}
	head, all := int(p[0]&15)*4, int(get16(p[2:]))
	if head < 20 || all < head || all > len(p) || get16(p[6:])&0x3FFF != 0 || fold(sum(p[:head], 0)) != 0 { // and no pieces of packets
		return
	}
	me, there := get32(p[12:]), get32(p[16:])
	b := p[head:all]
	switch p[9] {
	case 1: // a ping, which only goes as far as us
		if len(b) >= 8 && b[0] == 8 && (there == gateway || there == names) {
			r := append([]byte{}, b...)
			r[0], r[2], r[3] = 0, 0, 0
			write16(r, 2, fold(sum(r, 0)))
			n.ip(1, there, me, r)
		}
	case 6:
		n.tcp(me, there, b)
	case 17:
		n.udp(me, there, b)
	}
}

// ------------------------------------------------ UDP, and names

func (n *internet) reply(me, there uint32, port, from uint16, p []byte) {
	if len(p) > 1472 {
		return
	}
	b := put16(put16(put16(put16(nil, uint32(from)), uint32(port)), uint32(8+len(p))), 0)
	b = append(b, p...)
	c := fold(withAddresses(there, me, 17, b))
	if c == 0 {
		c = 0xFFFF
	}
	write16(b, 6, c)
	n.ip(17, there, me, b)
}

func (n *internet) udp(me, there uint32, p []byte) {
	if len(p) < 8 || get16(p[4:]) < 8 || int(get16(p[4:])) > len(p) {
		return
	}
	port, to := get16(p), get16(p[2:])
	p = p[8:get16(p[4:])]
	if to == 53 { // whoever it asks, this computer answers
		if len(p) < 17 || get16(p[4:]) != 1 || p[2]&0x80 != 0 || len(n.questions) > 30 {
			return
		}
		var name []string
		at := 12
		for at < len(p) && p[at] != 0 && p[at] < 64 && at+int(p[at]) < len(p) {
			name = append(name, string(p[at+1:at+1+int(p[at])]))
			at += int(p[at]) + 1
		}
		s := strings.Join(name, ".")
		if at+5 > len(p) || p[at] != 0 || s == "" || len(s) > 253 || strings.Contains(s, "\x00") {
			return
		}
		for _, q := range n.questions {
			if q.port == port && q.asked[0] == p[0] && q.asked[1] == p[1] { // asked again
				return
			}
		}
		n.questions = append(n.questions, &question{me, there, port, append([]byte{}, p[:at+5]...), lookup(s, n.wake)})
		return
	}
	if !allowed(there) {
		return
	}
	var u *udp
	for _, x := range n.udps {
		if x.me == me && x.there == there && x.port == port && x.to == to {
			u = x
		}
	}
	if u == nil {
		if len(n.udps) > 60 {
			n.udps[0].c.Close()
			n.udps = n.udps[1:]
		}
		c, err := net.DialUDP("udp4", nil, &net.UDPAddr{IP: addr(there).AsSlice(), Port: int(to)})
		if err != nil {
			return
		}
		u = &udp{me: me, there: there, port: port, to: to, c: c, from: make(chan []byte, 8)}
		go func() {
			for bad := 0; bad < 20; {
				b := make([]byte, 2048)
				k, err := c.Read(b)
				if err != nil {
					if e, ok := err.(net.Error); !ok || e.Timeout() || strings.Contains(err.Error(), "closed") {
						return
					}
					bad++ // no one's there, perhaps
					continue
				}
				select {
				case u.from <- b[:k]:
					n.wake()
				default: // they can go missing
				}
			}
		}()
		n.udps = append(n.udps, u)
	}
	u.used = n.now
	u.c.Write(p)
}

func (n *internet) answer(q *question, a uint32) {
	r := append([]byte{}, q.asked...)
	r[2], r[3] = 0x80|r[2]&1, 0x80
	r[6], r[7], r[8], r[9], r[10], r[11] = 0, 0, 0, 0, 0, 0
	if a == 0 {
		r[3] |= 3
	} else if get16(r[len(r)-4:]) == 1 {
		r[7] = 1
		r = put32(put16(put32(put16(put16(put16(r, 0xC00C), 1), 1), 300), 4), a)
	}
	n.reply(q.me, q.there, q.port, 53, r)
}

// ------------------------------------------------ TCP

func (t *tcp) close() {
	if t.c != nil {
		t.c.close()
	} else if t.dialling != nil { // it may yet get there
		d := t.dialling
		go func() {
			if c := <-d; c != nil {
				c.close()
			}
		}()
	}
}

func (t *tcp) in() int {
	if t.c == nil {
		return 0
	}
	return len(t.c.out)
}

func (n *internet) segment(t *tcp, flags int, seq uint32, data []byte) {
	b := put32(put32(put16(put16(nil, uint32(t.to)), uint32(t.port)), seq), t.next)
	if flags&syn != 0 {
		b = append(b, 0x60, byte(flags))
	} else {
		b = append(b, 0x50, byte(flags))
	}
	t.offered = uint32(max(0, room-t.in()))
	b = put32(put16(b, t.offered), 0)
	if flags&syn != 0 {
		b = put16(append(b, 2, 4), 1460)
	}
	b = append(b, data...)
	write16(b, 16, fold(withAddresses(t.there, t.me, 6, b)))
	t.tell = false
	n.ip(6, t.there, t.me, b)
}

func (n *internet) refuse(me, there uint32, port, to uint16, seq, acks uint32, acked bool) {
	b := put32(put32(put16(put16(nil, uint32(to)), uint32(port)), seq), acks)
	f := byte(rst)
	if acked {
		f |= ack
	}
	b = put32(put16(append(b, 0x50, f), 0), 0)
	write16(b, 16, fold(withAddresses(there, me, 6, b)))
	n.ip(6, there, me, b)
}

func (n *internet) tcp(me, there uint32, p []byte) {
	if len(p) < 20 {
		return
	}
	port, to := get16(p), get16(p[2:])
	seq, acks, window := get32(p[4:]), get32(p[8:]), uint32(get16(p[14:]))
	head, flags := int(p[12]>>4)*4, int(p[13])
	if head < 20 || head > len(p) {
		return
	}
	data := p[head:]
	one := func(f int) uint32 {
		if flags&f != 0 {
			return 1
		}
		return 0
	}
	var t *tcp
	for _, x := range n.tcps {
		if x.me == me && x.there == there && x.port == port && x.to == to {
			t = x
		}
	}
	if t == nil {
		if flags&rst != 0 {
			return
		}
		if flags&(syn|ack) != syn || !allowed(there) || len(n.tcps) >= 60 {
			if flags&ack != 0 {
				n.refuse(me, there, port, to, acks, 0, false)
			} else {
				n.refuse(me, there, port, to, 0, seq+uint32(len(data))+one(syn)+one(fin), true)
			}
			return
		}
		t = &tcp{me: me, there: there, port: port, to: to, next: seq + 1, window: window, most: 536, since: n.now, wait: 3000}
		t.first = uint32(n.now*250) + uint32(n.id)*64007
		t.sent = t.first
		for i := 20; i < head && p[i] != 0; { // how much it can take at once
			if p[i] == 1 {
				i++
				continue
			}
			if i+1 >= head || p[i+1] < 2 || i+int(p[i+1]) > head {
				break
			}
			if p[i] == 2 && p[i+1] == 4 {
				t.most = min(max(int(get16(p[i+2:])), 64), 1460)
			}
			i += int(p[i+1])
		}
		d := make(chan *call, 1)
		t.dialling = d
		go func() {
			c, err := (&net.Dialer{Timeout: 60e9}).Dial("tcp4", net.JoinHostPort(addr(there).String(), itoa(to)))
			if err != nil {
				d <- nil
			} else {
				d <- newCall(c, n.wake)
			}
			n.wake()
		}()
		n.tcps = append(n.tcps, t)
		return
	}
	if flags&rst != 0 {
		if seq-t.next < room || t.state == connecting {
			t.dead = true
		}
		return
	}
	if t.state == connecting {
		return
	}
	if flags&syn != 0 {
		t.tell = true
		if t.state == answered {
			n.segment(t, syn|ack, t.first, nil)
		}
		return
	}
	if flags&ack == 0 {
		return
	}

	// What it has had from us: perhaps more than "sent", if we thought some was lost and went back.
	had := acks - t.first
	could := uint32(1)
	if t.state != answered {
		if could = uint32(len(t.out)); t.ended {
			could++
		}
	}
	if had <= could {
		t.window = window
		if had > 0 {
			t.since, t.wait, t.tries = n.now, 3000, 0
			if had > t.sent-t.first {
				t.sent = acks
			}
			if t.state == opened && had > uint32(len(t.out)) {
				t.finSent = true
			}
			t.first = acks
			if t.state == answered {
				t.state = opened
				had--
			}
			t.out = t.out[min(int(had), len(t.out)):]
		}
	}
	if t.state != opened {
		return
	}

	// What it's sending.
	if len(data) > 0 || flags&fin != 0 {
		t.tell = true
	}
	if old := t.next - seq; old != 0 && old <= uint32(len(data))+one(fin) {
		skip := min(int(old), len(data))
		data = data[skip:]
		seq += uint32(skip)
		if int(old) > skip {
			return
		}
	}
	if seq != t.next || t.itEnded {
		return
	}
	fits := min(len(data), max(0, room-t.in()))
	t.c.out = append(t.c.out, data[:fits]...)
	t.next += uint32(fits)
	if flags&fin != 0 && fits == len(data) {
		t.next++
		t.itEnded = true
	}
}

func itoa(n uint16) string {
	b := []byte{}
	for ; n > 0 || len(b) == 0; n /= 10 {
		b = append([]byte{byte('0' + n%10)}, b...)
	}
	return string(b)
}

func (n *internet) work(t *tcp) {
	if t.dead {
		return
	}
	if t.state == connecting {
		select {
		case t.c = <-t.dialling:
		default:
			return
		}
		t.dialling = nil
		if t.c == nil {
			n.refuse(t.me, t.there, t.port, t.to, 0, t.next, true)
			t.dead = true
			return
		}
		t.state, t.since = answered, n.now
		n.segment(t, syn|ack, t.first, nil)
		t.sent = t.first + 1
		return
	}
	if t.state == answered {
		if n.now-t.since < t.wait {
			return
		}
		if t.tries++; t.tries > 5 {
			t.dead = true
			return
		}
		t.since, t.wait = n.now, t.wait*2
		n.segment(t, syn|ack, t.first, nil)
		return
	}
	t.c.push()
	if t.c.broken() {
		t.dead = true
		n.refuse(t.me, t.there, t.port, t.to, t.sent, t.next, true)
		return
	}
	if t.itEnded && t.in() == 0 {
		t.c.finish()
	}
	if uint32(room-t.in()) >= t.offered+4096 || t.offered == 0 && t.in() == 0 {
		t.tell = true
	}
	for !t.ended && len(t.out) < room {
		b := t.c.pull()
		if t.c.ended {
			t.ended = true
		}
		if b == nil {
			break
		}
		t.out = append(t.out, b...)
	}
	flying := t.sent - t.first
	if flying > 0 && n.now-t.since >= t.wait { // lost: from the oldest again
		if t.tries++; t.tries > 8 {
			t.dead = true
			return
		}
		t.sent, t.finSent, t.since, t.wait = t.first, false, n.now, min(t.wait*2, 60000)
	}
	for len(n.packets) < 4 {
		at := int(t.sent - t.first)
		if at >= len(t.out) {
			break
		}
		space := max(0, int(t.window)-at)
		if space == 0 { // it's full: try a byte now and then
			if at > 0 || n.now-t.since < t.wait {
				break
			}
			space, t.wait = 1, min(t.wait*2, 60000)
		}
		k := min(space, t.most, len(t.out)-at)
		if k < t.most && at > 0 && k < len(t.out)-at { // not in crumbs
			break
		}
		if at == 0 {
			t.since = n.now
		}
		f := ack
		if at+k == len(t.out) {
			f |= psh
		}
		n.segment(t, f, t.sent, t.out[at:at+k])
		t.sent += uint32(k)
	}
	if t.ended && !t.finSent && int(t.sent-t.first) == len(t.out) {
		n.segment(t, fin|ack, t.sent, nil)
		if t.sent == t.first {
			t.since = n.now
		}
		t.sent++
		t.finSent = true
	}
	if t.tell {
		n.segment(t, ack, t.sent, nil)
	}
	if t.finSent && t.first == t.sent && t.itEnded && t.in() == 0 {
		t.dead = true
	}
}

func (n *internet) poll(ms int64) {
	n.now = ms
	q := n.questions[:0]
	for _, x := range n.questions {
		select {
		case a := <-x.answer:
			n.answer(x, a)
		default:
			q = append(q, x)
		}
	}
	n.questions = q
	us := n.udps[:0]
	for _, u := range n.udps {
		for i := 0; i < 8; i++ {
			select {
			case b := <-u.from:
				u.used = ms
				n.reply(u.me, u.there, u.port, u.to, b)
				continue
			default:
			}
			break
		}
		if ms-u.used > 60000 {
			u.c.Close()
		} else {
			us = append(us, u)
		}
	}
	n.udps = us
	var ts []*tcp
	for _, t := range n.tcps {
		n.work(t)
	}
	for _, t := range n.tcps {
		if t.dead {
			t.close()
		} else {
			ts = append(ts, t)
		}
	}
	if len(ts) > 1 { // take turns
		ts = append(ts[1:], ts[0])
	}
	n.tcps = ts
}
