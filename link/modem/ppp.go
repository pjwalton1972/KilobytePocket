// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package modem

// ppp is how a computer sends internet packets down a serial line. This is the internet provider's end.
type ppp struct {
	in      []byte
	out     []byte
	escaped bool
	hide    uint32 // which control characters it needs hidden

	shortProtocol, shortAddress         bool
	over, open                          bool // it has said goodbye; packets can go
	lcpMine, lcpIts, ipMine, ipIts      bool
	hideSoon                            uint32
	shortProtocolSoon, shortAddressSoon bool
	id                                  byte
	now, asked                          int64
	asks                                int
	net                                 *internet
}

const (
	lcp  = 0xC021
	ipcp = 0x8021
	pap  = 0xC023
	ipv4 = 0x0021

	request = 1 + iota - 4
	agree
	suggest
	reject
	goodbye
	goodbyeToo
	badCode
	badProtocol
	echo
	echoed
)

func newPPP(wake func()) *ppp {
	return &ppp{hide: ^uint32(0), hideSoon: ^uint32(0), id: 1, net: &internet{wake: wake, id: 1}}
}

func check(c uint16, b byte) uint16 {
	c ^= uint16(b)
	for i := 0; i < 8; i++ {
		if c&1 != 0 {
			c = c>>1 ^ 0x8408
		} else {
			c >>= 1
		}
	}
	return c
}

func (p *ppp) take(b byte) {
	switch {
	case b == 0x7E:
		p.frame()
		p.in, p.escaped = p.in[:0], false
		return
	case b == 0x7D:
		p.escaped = true
		return
	case p.escaped:
		b, p.escaped = b^0x20, false
	}
	if len(p.in) < 1700 {
		p.in = append(p.in, b)
	}
}

func (p *ppp) send(protocol int, body []byte) {
	hide := p.hide
	if protocol == lcp {
		hide = ^uint32(0)
	}
	c := uint16(0xFFFF)
	raw := func(b byte) {
		if b == 0x7E || b == 0x7D || b < 32 && hide>>b&1 != 0 {
			p.out = append(p.out, 0x7D)
			b ^= 0x20
		}
		p.out = append(p.out, b)
	}
	put := func(b byte) { c = check(c, b); raw(b) }
	p.out = append(p.out, 0x7E)
	if protocol == lcp || !p.shortAddress {
		put(0xFF)
		put(3)
	}
	if protocol > 0xFF || !p.shortProtocol {
		put(byte(protocol >> 8))
	}
	put(byte(protocol))
	for _, b := range body {
		put(b)
	}
	c = ^c
	raw(byte(c))
	raw(byte(c >> 8))
	p.out = append(p.out, 0x7E)
}

func (p *ppp) control(protocol, code int, number byte, body []byte) {
	n := len(body) + 4
	p.send(protocol, append([]byte{byte(code), number, byte(n >> 8), byte(n)}, body...))
}

func (p *ppp) frame() {
	in := p.in
	if len(in) < 4 {
		return
	}
	c := uint16(0xFFFF)
	for _, b := range in {
		c = check(c, b)
	}
	if c != 0xF0B8 {
		return
	}
	in = in[:len(in)-2]
	if len(in) >= 2 && in[0] == 0xFF && in[1] == 3 {
		in = in[2:]
	}
	if len(in) == 0 {
		return
	}
	protocol := int(in[0])
	in = in[1:]
	if protocol&1 == 0 {
		if len(in) == 0 {
			return
		}
		protocol = protocol<<8 | int(in[0])
		in = in[1:]
	}
	p.packet(protocol, in)
}

func (p *ppp) ask(protocol int) {
	p.asked = p.now
	p.asks++
	if protocol == lcp { // nothing needs hiding, and it can use the short forms
		p.control(lcp, request, p.id, []byte{2, 6, 0, 0, 0, 0, 7, 2, 8, 2})
	} else {
		p.control(ipcp, request, p.id, put32([]byte{3, 6}, gateway))
	}
}

func (p *ppp) negotiate(protocol int, b []byte) {
	if len(b) < 4 {
		return
	}
	code, number, size := int(b[0]), b[1], int(b[2])<<8|int(b[3])
	if size < 4 || size > len(b) {
		return
	}
	body := append([]byte{}, b[4:size]...)
	mine, its := &p.lcpMine, &p.lcpIts
	if protocol != lcp {
		mine, its = &p.ipMine, &p.ipIts
	}
	switch code {
	case request:
		if *its && *mine { // it has started again
			*mine, *its, p.open = false, false, false
			if protocol == lcp {
				p.ipMine, p.ipIts, p.hide, p.shortAddress, p.shortProtocol = false, false, ^uint32(0), false, false
			}
			p.asks = 0
			p.id++
			p.ask(protocol)
		}
		var no, rather []byte
		for i := 0; i < len(body); {
			if i+1 >= len(body) {
				return
			}
			k := int(body[i+1])
			if k < 2 || i+k > len(body) {
				return
			}
			o := body[i : i+k]
			good := false
			if protocol == lcp {
				switch o[0] {
				case 1, 5: // its largest packet, which ours always fit, and its magic number
					good = true
				case 2:
					if good = k == 6; good {
						p.hideSoon = get32(o[2:])
					}
				case 7:
					good, p.shortProtocolSoon = true, true
				case 8:
					good, p.shortAddressSoon = true, true
				}
			} else if (o[0] == 3 || o[0] == 129 || o[0] == 131) && k == 6 {
				good = true
				if get32(o[2:]) == 0 { // it's asking what they are
					a := uint32(names)
					if o[0] == 3 {
						a = guest
					}
					rather = put32(append(rather, o[0], 6), a)
				}
			}
			if !good {
				no = append(no, o...)
			}
			i += k
		}
		if no != nil {
			p.control(protocol, reject, number, no)
			return
		}
		if rather != nil {
			p.control(protocol, suggest, number, rather)
			return
		}
		p.control(protocol, agree, number, body)
		*its = true
	case agree:
		if number == p.id {
			*mine = true
		}
	case suggest, reject: // we can do without all of them
		if number != p.id {
			return
		}
		p.id++
		p.asked = p.now
		p.asks++
		p.control(protocol, request, p.id, nil)
		return
	case goodbye:
		p.control(protocol, goodbyeToo, number, nil)
		if protocol == lcp {
			p.over = true
		} else {
			p.open, p.ipMine, p.ipIts = false, false, false
		}
		return
	case badProtocol, badCode, goodbyeToo, echoed, 11:
		return
	case echo:
		if protocol == lcp {
			for i := 0; i < 4 && i < len(body); i++ {
				body[i] = 0
			}
			p.control(lcp, echoed, number, body)
		}
		return
	default:
		p.control(protocol, badCode, p.id, b[:size])
		return
	}
	if !*mine || !*its {
		return
	}
	if protocol == lcp {
		p.hide, p.shortProtocol, p.shortAddress = p.hideSoon, p.shortProtocolSoon, p.shortAddressSoon
		p.asks = 0
		p.id++
		p.ask(ipcp)
	} else {
		p.open = true
	}
}

func (p *ppp) packet(protocol int, b []byte) {
	if protocol == lcp {
		if p.asks == 0 && !p.lcpMine {
			p.ask(lcp)
		}
		p.negotiate(lcp, b)
		return
	}
	if !p.lcpMine || !p.lcpIts {
		return
	}
	switch protocol {
	case ipcp:
		p.negotiate(ipcp, b)
	case ipv4:
		if p.open {
			p.net.send(b)
		}
	case pap: // any name and password will do
		if len(b) >= 4 && b[0] == 1 {
			p.control(pap, agree, b[1], []byte{0})
		}
	default:
		p.control(lcp, badProtocol, p.id, append([]byte{byte(protocol >> 8), byte(protocol)}, b...))
	}
}

func (p *ppp) poll(ms int64) {
	p.now = ms
	if p.asks > 0 && ms-p.asked > 3000 {
		if p.asks > 10 {
			p.over = true
			return
		}
		if !p.lcpMine {
			p.ask(lcp)
		} else if p.lcpIts && !p.ipMine {
			p.ask(ipcp)
		}
	}
	p.net.poll(ms)
	for len(p.out) < 3000 && len(p.net.packets) > 0 {
		b := p.net.packets[0]
		p.net.packets = p.net.packets[1:]
		if p.open {
			p.send(ipv4, b)
		}
	}
}
