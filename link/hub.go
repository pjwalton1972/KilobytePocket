// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package main

import (
	"bytes"
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"go.bug.st/serial"

	"kilobyte.uk/pocketlink/mail"
	"kilobyte.uk/pocketlink/modem"
	"kilobyte.uk/pocketlink/organiser"
	"kilobyte.uk/pocketlink/phone"
	"kilobyte.uk/pocketlink/psion"
	"kilobyte.uk/pocketlink/tunnel"
	"kilobyte.uk/pocketlink/web"
	"kilobyte.uk/pocketlink/wire"
)

const (
	usualPort = 7755
	codeLasts = 15 * time.Minute
	mostWrong = 8
	keptOut   = 15 * time.Minute
)

type known struct {
	ID   string    `json:"id"`
	Key  string    `json:"key"`
	Seen time.Time `json:"seen"`
	Name string    `json:"name"`
	From string    `json:"from"`
}

type settings struct {
	Serial string  `json:"serial"` // the port with the cable
	WiFi   bool    `json:"wifi"`
	Stay   bool    `json:"stay"` // when the window's closed
	Psions []known `json:"psions"`
	// Internet: answer those that call from outside, too.
	Internet bool         `json:"internet"`
	Web      web.Settings `json:"web"`
	NoModem  bool         `json:"noModem"` // don't be one, for whatever's on the cable
}

// Hub is everything that goes on, whether or not anyone's looking.
type Hub struct {
	mu       sync.Mutex
	folder   string // for the settings
	set      settings
	code     string // for pairing, till when
	codeEnds time.Time
	wrong    map[string][]time.Time
	turned   *turned // the last to be turned away

	psion   *psion.Psion
	way     string // how it's connected
	info    psion.Info
	version int // changes with anything worth seeing
	open    io.ReadWriteCloser
	speaks  int // the version of this that the Psion does
	dates   *organiser.Organiser
	tidying bool         // the diary and contacts are being made the same
	online  string       // what the cable's modem is connected to, or ""
	name    string       // what this computer's called
	phone   *phone.Phone // or what it's inside, if it's a phone
	cable   string       // what's up with it
	net     net.Listener
	air     string // and with this
	port    int
	job     *job
	newest  newest
	copying bool           // the card's being backed up, or put back
	asking  []*wire.Stream // those that are
	web     *web.Server
	mail    *mail.Mail
	busy    map[string]int // how many are asking for something, by Psion
	calls   map[string]int // from each address
}

type job struct {
	Name string `json:"name"`
	Out  bool   `json:"out"` // to the Psion
	Done int64  `json:"done"`
	Size int64  `json:"size"`
	at   time.Time
	Rate int64 `json:"rate"`
}

func newHub(folder string, port int) *Hub {
	h := &Hub{folder: folder, set: settings{WiFi: true, Web: web.Usual()}, wrong: map[string][]time.Time{}, port: port, busy: map[string]int{}, calls: map[string]int{}}
	if b, err := os.ReadFile(filepath.Join(folder, "settings.json")); err == nil {
		json.Unmarshal(b, &h.set)
	}
	for i := range h.set.Psions {
		if h.set.Psions[i].Name == "" {
			h.set.Psions[i].Name = h.called()
		}
	}
	h.mail = mail.Open(folder)
	h.dates = organiser.Open(folder)
	h.dates.Changed = func() { h.mu.Lock(); h.changed(); h.mu.Unlock() }
	return h
}

func (h *Hub) changed() { h.version++ }

// save is with the lock held. It has keys in it, so no one else may read it.
func (h *Hub) save() {
	h.changed()
	b, _ := json.MarshalIndent(h.set, "", " ")
	f := filepath.Join(h.folder, "settings.json")
	if os.WriteFile(f+".new", b, 0o600) == nil {
		os.Rename(f+".new", f)
	}
}

func (h *Hub) keyOf(id string) []byte {
	for _, k := range h.set.Psions {
		if k.ID == hex.EncodeToString([]byte(id)) {
			b, _ := hex.DecodeString(k.Key)
			return b
		}
	}
	return nil
}

// called is a name for one that has none.
func (h *Hub) called() string {
	for n := 1; ; n++ {
		s := "Psion"
		if n > 1 {
			s = fmt.Sprintf("Psion %d", n)
		}
		used := false
		for _, k := range h.set.Psions {
			used = used || k.Name == s
		}
		if !used {
			return s
		}
	}
}

func (h *Hub) add(p tunnel.Pass) string {
	id := hex.EncodeToString(p.ID)
	h.set.Psions = append(h.set.Psions, known{ID: id, Key: hex.EncodeToString(p.Key), Seen: time.Now(), Name: h.called()})
	h.save()
	return id
}

// saw notes that one's been here, and has what it's called.
func (h *Hub) saw(id, from string) (name string) {
	for i := range h.set.Psions {
		if k := &h.set.Psions[i]; k.ID == id {
			if name = k.Name; time.Since(k.Seen) > time.Minute || k.From != from {
				k.Seen, k.From = time.Now(), from
				h.save()
			}
		}
	}
	return name
}

// remove is for one that isn't wanted any more: everything of its goes too.
func (h *Hub) remove(id string) {
	h.mu.Lock()
	l := []known{}
	for _, k := range h.set.Psions {
		if k.ID != id {
			l = append(l, k)
		}
	}
	h.set.Psions = l
	h.save()
	p, ps := h.psion, h.asking
	h.mu.Unlock()
	if p != nil && p.S.Who == id {
		p.S.Close()
	}
	for _, s := range ps {
		if s.Who == id {
			s.Close()
		}
	}
	h.mail.Forget(id)
	h.dates.Forget(id)
	h.web.Forget(id)
}

// atHome is whether someone's on this network, or one like it.
func atHome(who string) bool {
	a, err := netip.ParseAddr(who)
	if err != nil {
		return false
	}
	a = a.Unmap().WithZone("")
	if l, err := net.InterfaceAddrs(); err == nil {
		for _, x := range l {
			if n, ok := x.(*net.IPNet); ok && n.Contains(a.AsSlice()) {
				return true
			}
		}
	}
	return a.IsPrivate() || a.IsLoopback() || a.IsLinkLocalUnicast() || netip.MustParsePrefix("100.64.0.0/10").Contains(a)
}

// ask is a Psion wanting a page, or its email.
func (h *Hub) ask(from string) func(context.Context, *wire.Stream, []byte, func(byte, []byte)) {
	return func(ctx context.Context, s *wire.Stream, request []byte, add func(byte, []byte)) {
		h.mu.Lock()
		if s.Who == "" {
			switch s.ID {
			case tunnel.Cable:
				h.mu.Unlock()
				add('E', []byte("Connect with Link first, so that the computer knows this Psion"))
				return
			case tunnel.Pairing:
				if h.code == "" {
					h.mu.Unlock()
					s.Close()
					return
				}
				h.code = "" // it's for one
				s.Who = h.add(s.T.Own)
			default:
				s.Who = hex.EncodeToString([]byte(s.ID))
			}
			delete(h.wrong, from)
			h.turned = nil
			var l []*wire.Stream
			for _, x := range h.asking {
				select {
				case <-x.Gone():
				default:
					l = append(l, x)
				}
			}
			h.asking = append(l, s)
		}
		who := s.Who
		h.saw(who, from)
		h.busy[who]++
		h.changed()
		h.mu.Unlock()
		defer func() {
			h.mu.Lock()
			if h.busy[who]--; h.busy[who] == 0 {
				delete(h.busy, who)
			}
			h.changed()
			h.mu.Unlock()
		}()
		if err := h.answer(ctx, who, request, add); err != nil && ctx.Err() == nil {
			var t web.Trouble
			if !errors.As(err, &t) {
				log.Print("Trouble: ", err)
				t = "Something went wrong on the computer"
			}
			add('E', []byte(web.Short(web.Letters(string(t)), 200)))
		}
	}
}

func (h *Hub) answer(ctx context.Context, who string, request []byte, add func(byte, []byte)) error {
	l := bytes.SplitN(request, []byte("\n"), 5)
	if len(l) < 4 || string(l[0]) != "POCKET1" {
		return web.Trouble("The Psion and the computer have different versions")
	}
	wants, what := string(l[2]), string(l[3])
	var more []byte
	if len(l) > 4 {
		more = l[4]
	}
	if !strings.HasPrefix(what, "MU ") {
		add('S', nil)
	}
	switch {
	case what == "H": // just to see that it's all right
		add('D', nil)
		return nil
	case len(what) > 1 && what[0] == 'M' && what[1] >= 'A' && what[1] <= 'Z':
		return h.mail.Answer(ctx, who, what, more, add)
	}
	return h.web.Answer(ctx, who, strings.ToValidUTF8(wants, ""), strings.ToValidUTF8(what, ""), strings.Split(strings.ToValidUTF8(string(more), ""), "\n"), add)
}

func (h *Hub) webSettings() web.Settings { h.mu.Lock(); defer h.mu.Unlock(); return h.set.Web }

// ------------------------------------------------ the cable

func (h *Hub) ports() []string {
	if h.phone != nil {
		return []string{}
	}
	all, _ := serial.GetPortsList()
	l := []string{}
	for _, n := range all {
		if !strings.HasPrefix(n, "/dev/tty.") { // a Mac has two of each, and those are for answering a phone
			l = append(l, n)
		}
	}
	return l
}

func (h *Hub) useSerial(name string) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.open != nil {
		h.open.Close()
		h.open = nil
	}
	h.set.Serial = name
	h.cable = ""
	h.save()
}

// Keeps the port open for as long as it's there, as one that plugs in can come and go.
func (h *Hub) watchSerial() {
	for ; ; time.Sleep(time.Second) {
		h.mu.Lock()
		name := h.set.Serial
		h.mu.Unlock()
		var p io.ReadWriteCloser
		var err error
		if h.phone != nil { // whichever adapter's plugged in
			if h.phone.Now().USB == "" {
				h.mu.Lock()
				if h.cable != "" {
					h.cable = ""
					h.changed()
				}
				h.mu.Unlock()
				continue
			}
			p, err = h.phone.Serial()
		} else if name == "" {
			continue
		} else {
			p, err = openSerial(name)
		}
		h.mu.Lock()
		if h.set.Serial != name {
			h.mu.Unlock()
			if err == nil {
				p.Close()
			}
			continue
		}
		was := h.cable
		if err != nil {
			h.cable = trouble(err)
			if h.cable != was {
				h.changed()
			}
			h.mu.Unlock()
			continue
		}
		h.open, h.cable = p, "ready"
		h.changed()
		h.mu.Unlock()
		wire.Serve(h.shared(p), wire.Handlers{Key: func(id string) []byte {
			if id == tunnel.Cable {
				return tunnel.CableKey()
			}
			h.mu.Lock()
			defer h.mu.Unlock()
			return h.keyOf(id)
		}, Found: func(s *wire.Stream) { h.found(s, "cable") }, Ask: h.ask("the cable"), Bad: func() {}})
		p.Close()
		h.mu.Lock()
		if h.open == p {
			h.open, h.cable, h.online = nil, "It's been unplugged", ""
			h.changed()
		}
		h.mu.Unlock()
	}
}

// shared has the cable be a modem too, for Terminal and DOS.
func (h *Hub) shared(p io.ReadWriteCloser) io.ReadWriteCloser {
	o := modem.Options{On: func() bool { h.mu.Lock(); defer h.mu.Unlock(); return !h.set.NoModem }, Changed: func(where string) {
		h.mu.Lock()
		h.online = where
		h.changed()
		h.mu.Unlock()
	}}
	if s, ok := p.(serial.Port); ok {
		o.Speed = func(n int) { s.SetMode(&serial.Mode{BaudRate: n}) }
		o.There = func() (bool, bool) {
			b, err := s.GetModemStatusBits()
			if err != nil {
				return false, false
			}
			return b.DSR || b.DCD, true
		}
	} else if h.phone != nil {
		o.Speed = h.phone.Speed
		o.There = func() (bool, bool) { return !h.phone.Now().Away, true }
	}
	return modem.Share(p, o)
}

func openSerial(name string) (io.ReadWriteCloser, error) {
	p, err := serial.Open(name, &serial.Mode{BaudRate: 115200})
	if err != nil {
		return nil, err
	}
	p.SetDTR(true)
	p.SetRTS(true)
	return p, nil
}

func trouble(err error) string {
	var e *serial.PortError
	if errors.As(err, &e) {
		switch e.Code() {
		case serial.PortBusy:
			return "Something else is using it"
		case serial.PortNotFound:
			return "It isn't plugged in"
		case serial.PermissionDenied:
			return "This account isn't allowed to use it. On Linux, add yourself to the dialout group, then log out and in"
		}
	}
	if errors.Is(err, os.ErrNotExist) {
		return "It isn't plugged in"
	}
	return err.Error()
}

// ------------------------------------------------ WiFi

func (h *Hub) useWiFi(on bool) {
	h.mu.Lock()
	defer h.mu.Unlock()
	h.set.WiFi = on
	h.save()
	h.listen()
}

func (h *Hub) listen() {
	if h.net != nil {
		h.net.Close()
		h.net = nil
	}
	h.air = ""
	if !h.set.WiFi {
		return
	}
	l, err := net.Listen("tcp", fmt.Sprintf(":%d", h.port))
	if err != nil {
		h.air = fmt.Sprintf("Something else is using port %d. If the web server runs on this computer, that's it", h.port)
		return
	}
	h.net = l
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go h.call(c)
		}
	}()
}

func (h *Hub) call(c net.Conn) {
	defer c.Close()
	who, _, _ := net.SplitHostPort(c.RemoteAddr().String())
	h.mu.Lock()
	n := 0
	for _, t := range h.wrong[who] {
		if time.Since(t) < keptOut {
			n++
		}
	}
	h.calls[who]++
	many := h.calls[who]
	out := n >= mostWrong || many > 6 || !h.set.Internet && !atHome(who)
	h.mu.Unlock()
	defer func() {
		h.mu.Lock()
		if h.calls[who]--; h.calls[who] <= 0 {
			delete(h.calls, who)
		}
		h.mu.Unlock()
	}()
	if out {
		h.turnedAway(who, true)
		return
	}
	// Someone who's only looking doesn't get to stay.
	in := make(chan struct{})
	var once sync.Once
	go func() {
		select {
		case <-in:
		case <-time.After(20 * time.Second):
			c.Close()
		}
	}()
	defer once.Do(func() { close(in) })
	ask := h.ask(who)
	wire.Serve(c, wire.Handlers{Once: true, Key: func(id string) []byte {
		h.mu.Lock()
		defer h.mu.Unlock()
		if id == tunnel.Pairing {
			if h.code != "" && time.Now().Before(h.codeEnds) {
				return tunnel.CodeKey(h.code)
			}
			return nil
		}
		return h.keyOf(id)
	}, Found: func(s *wire.Stream) {
		once.Do(func() { close(in) })
		h.found(s, "WiFi")
	}, Ask: func(ctx context.Context, s *wire.Stream, request []byte, add func(byte, []byte)) {
		once.Do(func() { close(in) })
		ask(ctx, s, request, add)
	}, Bad: func() {
		h.mu.Lock()
		if len(h.wrong) > 1000 {
			h.wrong = map[string][]time.Time{}
		}
		h.wrong[who] = append(h.wrong[who], time.Now())
		h.mu.Unlock()
		h.turnedAway(who, false)
		c.Close()
	}})
}

type turned struct {
	From string
	When time.Time
	Out  bool // it's being kept out, for asking too often
}

func (h *Hub) turnedAway(who string, out bool) {
	h.mu.Lock()
	h.turned = &turned{who, time.Now(), out}
	h.changed()
	h.mu.Unlock()
}

func (h *Hub) newCode() string {
	h.mu.Lock()
	defer h.mu.Unlock()
	h.code, h.codeEnds = tunnel.NewCode(), time.Now().Add(codeLasts)
	h.wrong, h.turned = map[string][]time.Time{}, nil // whoever wants it is here, and may have been kept out for asking without
	h.changed()
	return h.code
}

// addresses are what this computer has on its networks, the likeliest first.
func (h *Hub) addresses() []string {
	if h.phone != nil {
		return h.phone.Now().Addresses
	}
	first := ""
	if c, err := net.Dial("udp4", "192.0.2.1:9"); err == nil { // which sends nothing
		first = c.LocalAddr().(*net.UDPAddr).IP.String()
		c.Close()
	}
	l := []string{}
	if first != "" {
		l = append(l, first)
	}
	a, _ := net.InterfaceAddrs()
	for _, x := range a {
		if n, ok := x.(*net.IPNet); ok && n.IP.To4() != nil && n.IP.IsPrivate() && n.IP.String() != first {
			l = append(l, n.IP.String())
		}
	}
	return l
}

func (h *Hub) address() string {
	a := h.addresses()
	if len(a) == 0 {
		return ""
	}
	if h.port != usualPort {
		return fmt.Sprintf("%s:%d", a[0], h.port)
	}
	return a[0]
}

// ------------------------------------------------ the Psion that's here

func (h *Hub) found(s *wire.Stream, way string) {
	p := &psion.Psion{S: s}
	speaks, ids, err := p.Hello()
	if err != nil {
		s.Close()
		return
	}
	h.mu.Lock()
	known := ""
	for _, id := range ids {
		if b, _ := hex.DecodeString(id); known == "" && s.ID != tunnel.Pairing && h.keyOf(string(b)) != nil {
			known = strings.ToLower(id)
		}
	}
	if s.Who = known; known == "" {
		s.Who = h.add(s.T.Own)
	}
	h.saw(s.Who, way)
	h.turned = nil
	if s.ID == tunnel.Pairing { // a code's for one
		h.code = ""
	}
	name := h.name
	if name == "" {
		name = "the computer"
	}
	address := ""
	if h.net != nil {
		address = h.address()
	}
	old := h.psion
	h.mu.Unlock()
	if old != nil {
		old.S.Close()
	}
	if p.Greet(name, address, known) != nil {
		return
	}
	p.Speaks = speaks
	info, err := p.Info()
	if err != nil {
		s.Close()
		return
	}
	h.mu.Lock()
	h.psion, h.way, h.info, h.speaks = p, way, info, speaks
	h.changed()
	h.mu.Unlock()
	if info.Pocket != "" {
		go h.lookForNewest()
	}
	if auto, _ := h.dates.Wanted(s.Who); auto {
		go h.organise(context.Background(), p, false)
	}
	<-s.Gone()
	h.mu.Lock()
	if h.psion == p {
		h.psion, h.job = nil, nil
		h.changed()
	}
	h.mu.Unlock()
}

// card is the Psion's, for the diary and contacts.
type card struct {
	h *Hub
	p *psion.Psion
}

func (c card) Read(ctx context.Context, folder, name string) (string, bool, error) {
	l, err := c.p.List("")
	for _, in := range []string{folder, name} {
		if err != nil {
			return "", false, err
		}
		there := false
		for _, e := range l {
			there = there || strings.EqualFold(e.Name, in) && e.Folder == (in == folder)
		}
		if !there {
			return "", false, nil
		}
		if in == folder {
			l, err = c.p.List(folder)
		}
	}
	var b bytes.Buffer
	progress, done := c.h.doing(name, true)
	defer done()
	err = c.p.Get(ctx, folder+"/"+name, &b, progress)
	return b.String(), true, err
}

func (c card) Write(ctx context.Context, folder, name, text string) error {
	l, err := c.p.List("")
	if err != nil {
		return err
	}
	there := false
	for _, e := range l {
		there = there || e.Folder && strings.EqualFold(e.Name, folder)
	}
	if !there {
		if err := c.p.MakeFolder(folder); err != nil {
			return err
		}
	}
	progress, done := c.h.doing(name, false)
	defer done()
	return c.p.Put(ctx, folder+"/"+name, strings.NewReader(text), int64(len(text)), time.Now(), progress)
}

// organise makes the diary and contacts the same as the calendars and address books that have been chosen. sure: a lot can go.
func (h *Hub) organise(ctx context.Context, p *psion.Psion, sure bool) (*organiser.Report, error) {
	h.mu.Lock()
	speaks, busy := h.speaks, h.tidying
	h.tidying = true
	h.changed()
	h.mu.Unlock()
	if busy {
		return nil, errors.New("It's doing that already")
	}
	defer func() { h.mu.Lock(); h.tidying = false; h.changed(); h.mu.Unlock() }()
	if speaks < 2 {
		return nil, errors.New("The Psion needs the newest Kilobyte Pocket for that")
	}
	ctx, stop := context.WithCancel(ctx)
	defer stop()
	go func() {
		select {
		case <-p.S.Gone():
			stop()
		case <-ctx.Done():
		}
	}()
	return h.dates.Run(ctx, p.S.Who, card{h, p}, sure)
}

func (h *Hub) here() (*psion.Psion, error) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.psion == nil {
		return nil, errors.New("The Psion isn't connected")
	}
	return h.psion, nil
}

func (h *Hub) look(p *psion.Psion) {
	if i, err := p.Info(); err == nil {
		h.mu.Lock()
		h.info = i
		h.changed()
		h.mu.Unlock()
	}
}

// doing says how a file is getting on.
func (h *Hub) doing(name string, out bool) (func(done, size int64), func()) {
	j := &job{Name: name, Out: out, at: time.Now()}
	h.mu.Lock()
	h.job = j
	h.changed()
	h.mu.Unlock()
	return func(done, size int64) {
			h.mu.Lock()
			j.Done, j.Size = done, size
			if s := time.Since(j.at).Seconds(); s > 0.5 {
				j.Rate = int64(float64(done) / s)
			}
			h.changed()
			h.mu.Unlock()
		}, func() {
			h.mu.Lock()
			if h.job == j {
				h.job = nil
			}
			h.changed()
			h.mu.Unlock()
		}
}
