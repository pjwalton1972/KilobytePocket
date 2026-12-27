// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package web opens pages in a browser that no one sees, and boils them down for a Psion Series 5mx.
package web

import (
	"bufio"
	"context"
	"io"
	"net"
	"net/http"
	"net/netip"
	"strconv"
	"strings"
	"sync"
	"time"
)

// Fence is what everything that the browser opens goes through, so that nothing on the web can use it to get at what's on the network
// at home: the router, say. It looks at the address that a name really turns out to be, each time.
type Fence struct {
	mu    sync.Mutex
	home  map[string]bool   // names on the home network that a Psion has asked for itself, if that's allowed
	why   map[string]string // what went wrong with the last try at each
	last  string            // and with any of them
	Ports func() []int      // our own, which it's kept from
	l     net.Listener
}

func prefixes(s ...string) (l []netip.Prefix) {
	for _, x := range s {
		l = append(l, netip.MustParsePrefix(x))
	}
	return l
}

var (
	// IPv4 addresses in disguise, and those that mean something odd.
	never = prefixes("64:ff9b::/96", "64:ff9b:1::/48", "2002::/16", "2001::/32", "0.0.0.0/8", "240.0.0.0/4", "192.0.0.0/24", "192.0.2.0/24", "198.51.100.0/24", "203.0.113.0/24", "198.18.0.0/15", "100::/64", "2001:db8::/32", "fec0::/10")
	homes = prefixes("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "100.64.0.0/10", "fc00::/7")
)

// kind is "web" for the internet, "home" for a private network, or "no" for what's never to be opened.
func kind(a netip.Addr) string {
	a = a.Unmap().WithZone("")
	if !a.IsValid() || a.IsLoopback() || a.IsLinkLocalUnicast() || a.IsMulticast() || a.IsUnspecified() {
		return "no"
	}
	for _, p := range never {
		if p.Contains(a) {
			return "no"
		}
	}
	for _, p := range homes {
		if p.Contains(a) {
			return "home"
		}
	}
	return "web"
}

func (f *Fence) start() (err error) {
	f.home, f.why = map[string]bool{}, map[string]string{}
	f.l, err = net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return err
	}
	go func() {
		for {
			c, err := f.l.Accept()
			if err != nil {
				return
			}
			go f.call(c)
		}
	}()
	return nil
}

func (f *Fence) address() string { return f.l.Addr().String() }

func find(host string) ([]netip.Addr, error) {
	ctx, stop := context.WithTimeout(context.Background(), 15*time.Second)
	defer stop()
	return net.DefaultResolver.LookupNetIP(ctx, "ip", host)
}

func (f *Fence) isHome(host string) bool {
	l, _ := find(host)
	for _, a := range l {
		if kind(a) == "home" {
			return true
		}
	}
	return false
}

func (f *Fence) allow(host string) { f.mu.Lock(); f.home[host] = true; f.mu.Unlock() }

// forget is for before a try: what went wrong before doesn't matter.
func (f *Fence) forget(host string) { f.mu.Lock(); delete(f.why, host); f.last = ""; f.mu.Unlock() }
func (f *Fence) reason(host string) string {
	f.mu.Lock()
	defer f.mu.Unlock()
	if w := f.why[host]; w != "" {
		return w
	}
	return f.last
}

func (f *Fence) connect(hostport, usual string) net.Conn {
	host, port, err := net.SplitHostPort(hostport)
	if err != nil {
		host, port = strings.Trim(hostport, "[]"), usual
	}
	host = strings.ToLower(strings.TrimSuffix(host, "."))
	say := func(s string) net.Conn {
		f.mu.Lock()
		if len(f.why) > 1000 {
			f.why = map[string]string{}
		}
		f.why[host], f.last = s, s
		f.mu.Unlock()
		return nil
	}
	n, err := strconv.Atoi(port)
	if err != nil {
		return say("no")
	}
	there, err := find(host)
	if err != nil || len(there) == 0 {
		return say("name")
	}
	f.mu.Lock()
	allowed := f.home[host]
	f.mu.Unlock()
	fine, why := []netip.Addr{}, "no"
	for _, a := range there {
		switch k := kind(a); {
		case k == "web" || k == "home" && allowed:
			fine = append(fine, a)
		case k == "home":
			why = "home"
		}
	}
	if len(fine) == 0 {
		return say(why)
	}
	why = "refused"
	for _, a := range fine[:min(len(fine), 4)] {
		c, err := net.DialTimeout("tcp", net.JoinHostPort(a.String(), port), 12*time.Second)
		if err != nil {
			if e, ok := err.(net.Error); ok && e.Timeout() {
				why = "late"
			}
			continue
		}
		us := c.LocalAddr().(*net.TCPAddr).IP.Equal(c.RemoteAddr().(*net.TCPAddr).IP)
		for _, p := range f.Ports() {
			if us && p == n {
				c.Close()
				return say("no")
			}
		}
		f.mu.Lock()
		delete(f.why, host)
		f.mu.Unlock()
		return c
	}
	return say(why)
}

const no = "HTTP/1.1 502 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"

func (f *Fence) call(c net.Conn) {
	defer c.Close()
	c.SetReadDeadline(time.Now().Add(time.Minute))
	r := bufio.NewReader(c)
	q, err := http.ReadRequest(r)
	if err != nil {
		return
	}
	c.SetReadDeadline(time.Time{})
	if q.Method == http.MethodConnect {
		o := f.connect(q.Host, "443")
		if o == nil {
			io.WriteString(c, no)
			return
		}
		defer o.Close()
		io.WriteString(c, "HTTP/1.1 200 OK\r\n\r\n")
		done := make(chan struct{})
		go func() { io.Copy(o, r); half(o); close(done) }()
		io.Copy(c, o)
		half(c)
		<-done
		return
	}
	if q.URL.Scheme != "http" || q.URL.Host == "" {
		io.WriteString(c, no)
		return
	}
	o := f.connect(q.URL.Host, "80")
	if o == nil {
		io.WriteString(c, no)
		return
	}
	defer o.Close()
	// One question to a call, so that the next can't go to the wrong place.
	for _, h := range []string{"Proxy-Connection", "Proxy-Authorization", "Connection", "Keep-Alive", "Upgrade"} {
		q.Header.Del(h)
	}
	q.Close = true
	if q.Write(o) != nil {
		return
	}
	a, err := http.ReadResponse(bufio.NewReader(o), q)
	if err != nil {
		return
	}
	defer a.Body.Close()
	a.Close = true
	a.Write(c)
}

func half(c net.Conn) {
	if t, ok := c.(*net.TCPConn); ok {
		t.CloseWrite()
	}
}
