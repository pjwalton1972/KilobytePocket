// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"bufio"
	"encoding/json"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"sync"
	"time"
)

// Trouble is something to tell the person, in words.
type Trouble string

func (t Trouble) Error() string { return string(t) }

// refused is the browser itself saying no to something.
type refused string

func (r refused) Error() string { return string(r) }

type obj = map[string]any

const fetchMost = 20 << 20 // the biggest file that's worth fetching, as a zip may have small things in it

type download struct {
	guid, frame, url, name, state string
	size                          int64
}

// Chromium is Chrome, Edge or Chromium, by its own debugging messages down a pipe.
type Chromium struct {
	Program func() (program, folder string) // folder: somewhere that it can keep things
	Extra   []string
	fence   *Fence
	folder  string // for cookies

	starting sync.Mutex
	mu       sync.Mutex
	run      *run
}

// run is one time that it's been started.
type run struct {
	c        *Chromium
	cmd      *exec.Cmd
	out      *os.File
	files    string
	mu       sync.Mutex
	next     int
	asked    map[int]chan answer
	listen   map[string]*chromiumPage
	fetching map[string]*download
	dead     chan struct{}
}

type answer struct {
	Result json.RawMessage
	Error  *struct{ Message string }
}

func (c *Chromium) running() *run {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.run != nil {
		select {
		case <-c.run.dead:
			c.run = nil
		default:
		}
	}
	return c.run
}

func (c *Chromium) ready() (*run, error) {
	c.starting.Lock()
	defer c.starting.Unlock()
	if r := c.running(); r != nil {
		return r, nil
	}
	program, folder := c.Program()
	if program == "" {
		return nil, Trouble("The computer needs Chrome, Edge or Chromium to open pages with")
	}
	in, toBrowser, err := os.Pipe()
	if err != nil {
		return nil, err
	}
	fromBrowser, out, err := os.Pipe()
	if err != nil {
		return nil, err
	}
	r := &run{c: c, out: toBrowser, files: filepath.Join(folder, "pocket-files"), next: 1, asked: map[int]chan answer{}, listen: map[string]*chromiumPage{}, fetching: map[string]*download{}, dead: make(chan struct{})}
	r.cmd = exec.Command(program, append([]string{"--headless=new", "--user-data-dir=" + folder, "--no-first-run", "--no-default-browser-check", "--mute-audio", "--disable-extensions", "--disable-sync",
		"--disable-background-networking", "--disable-component-update", "--hide-scrollbars", "--window-size=800,1200", "--password-store=basic", "--use-mock-keychain",
		"--proxy-server=http://" + c.fence.address(), "--proxy-bypass-list=<-loopback>", "--force-webrtc-ip-handling-policy=disable_non_proxied_udp"}, c.Extra...)...)
	wires(r.cmd, in, out)
	r.cmd.Args = append(r.cmd.Args, "about:blank")
	os.RemoveAll(r.files)
	os.MkdirAll(r.files, 0o700)
	err = r.cmd.Start()
	in.Close()
	out.Close()
	if err != nil {
		toBrowser.Close()
		fromBrowser.Close()
		return nil, Trouble("The browser on the computer won't start")
	}
	go r.read(fromBrowser)
	if _, err := r.say("Browser.setDownloadBehavior", "", 20, obj{"behavior": "allowAndName", "downloadPath": r.files, "eventsEnabled": true}); err != nil {
		r.stop()
		return nil, Trouble("The browser on the computer won't start")
	}
	c.mu.Lock()
	c.run = r
	c.mu.Unlock()
	return r, nil
}

func (r *run) stop() {
	r.say("Browser.close", "", 5, nil)
	select {
	case <-r.dead:
	case <-time.After(5 * time.Second):
		r.cmd.Process.Kill()
		<-r.dead
	}
}

// Stop is for when there's no one to open pages for: it needn't sit there.
func (c *Chromium) Stop() {
	c.starting.Lock()
	defer c.starting.Unlock()
	if r := c.running(); r != nil {
		r.stop()
	}
}

func (r *run) read(f *os.File) {
	b := bufio.NewReaderSize(f, 1<<16)
	for {
		m, err := b.ReadBytes(0)
		if err != nil {
			break
		}
		var v struct {
			ID        int
			SessionID string
			Method    string
			Params    json.RawMessage
			answer
		}
		if json.Unmarshal(m[:len(m)-1], &v) != nil {
			continue
		}
		r.mu.Lock()
		if v.ID != 0 {
			if a := r.asked[v.ID]; a != nil {
				delete(r.asked, v.ID)
				a <- v.answer
			}
			r.mu.Unlock()
			continue
		}
		t := r.listen[v.SessionID]
		r.mu.Unlock()
		if v.SessionID == "" {
			r.event(v.Method, v.Params)
		} else if t != nil {
			t.event(v.Method, v.Params)
		}
	}
	f.Close()
	r.out.Close()
	r.cmd.Wait()
	r.mu.Lock()
	close(r.dead)
	r.mu.Unlock()
}

func (r *run) say(method, session string, wait int, params obj) (json.RawMessage, error) {
	a := make(chan answer, 1)
	r.mu.Lock()
	n := r.next
	r.next++
	r.asked[n] = a
	m := obj{"id": n, "method": method}
	if params != nil {
		m["params"] = params
	}
	if session != "" {
		m["sessionId"] = session
	}
	b, _ := json.Marshal(m)
	_, err := r.out.Write(append(b, 0))
	r.mu.Unlock()
	quiet := Trouble("The browser on the computer isn't answering")
	if err != nil {
		return nil, quiet
	}
	t := time.NewTimer(time.Duration(wait) * time.Second)
	defer t.Stop()
	select {
	case v := <-a:
		if v.Error != nil {
			return nil, refused(v.Error.Message)
		}
		return v.Result, nil
	case <-r.dead:
	case <-t.C:
	}
	r.mu.Lock()
	delete(r.asked, n)
	r.mu.Unlock()
	return nil, quiet
}

func (r *run) event(method string, params json.RawMessage) {
	var p struct {
		GUID, FrameID, URL, SuggestedFilename, State string
		ReceivedBytes, TotalBytes                    float64
	}
	json.Unmarshal(params, &p)
	r.mu.Lock()
	defer r.mu.Unlock()
	switch method {
	case "Browser.downloadWillBegin":
		if r.fetching[p.GUID] != nil {
			return
		}
		f := &download{guid: p.GUID, frame: p.FrameID, url: p.URL, name: p.SuggestedFilename, state: "inProgress"}
		r.fetching[p.GUID] = f
		for _, t := range r.listen {
			t.downloading(f)
		}
	case "Browser.downloadProgress":
		f := r.fetching[p.GUID]
		if f == nil {
			return
		}
		f.size = int64(max(p.ReceivedBytes, p.TotalBytes))
		if f.state != "tooBig" {
			f.state = p.State
		}
		if f.size > fetchMost && f.state == "inProgress" {
			f.state = "tooBig"
			go r.say("Browser.cancelDownload", "", 5, obj{"guid": f.guid})
		}
	}
}

// fetched waits for a download, and has its bytes: none if it's too big.
func (r *run) fetched(f *download) ([]byte, error) {
	state := func() string { r.mu.Lock(); defer r.mu.Unlock(); return f.state }
	for i := 0; i < 1200 && state() == "inProgress"; i++ {
		time.Sleep(100 * time.Millisecond)
	}
	s := state()
	if s == "inProgress" {
		r.say("Browser.cancelDownload", "", 5, obj{"guid": f.guid})
	}
	r.mu.Lock()
	delete(r.fetching, f.guid)
	r.mu.Unlock()
	path := filepath.Join(r.files, f.guid)
	defer os.Remove(path)
	if s == "tooBig" {
		return nil, nil
	}
	if s != "completed" {
		return nil, Trouble("That file wouldn't download")
	}
	i, err := os.Stat(path)
	if err != nil {
		return nil, Trouble("That file wouldn't download")
	}
	if i.Size() > fetchMost {
		return nil, nil
	}
	b, err := os.ReadFile(path)
	if err != nil {
		return nil, Trouble("That file wouldn't download")
	}
	if b == nil {
		b = []byte{}
	}
	return b, nil
}

func isRefused(err error) bool { var r refused; return errors.As(err, &r) }

func (c *Chromium) jar(id string) string { return filepath.Join(c.folder, "cookies-"+id+".json") }
func (c *Chromium) page(id string) surface {
	return &chromiumPage{c: c, jar: c.jar(id), frames: map[string]bool{}}
}
func (c *Chromium) forget(id string) { os.Remove(c.jar(id)) }
