// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Package tunnel is the end that answers of what pocket5mx/tunnel.cpp starts: Noise_NNpsk0_25519_ChaChaPoly_SHA256.
package tunnel

import (
	"crypto/cipher"
	"crypto/ecdh"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"strings"

	"golang.org/x/crypto/chacha20poly1305"
)

// Pass is what a Psion is known by: 8 bytes that say which it is, and 32 that prove it.
type Pass struct{ ID, Key []byte }

// Letters are what codes are made of: none that look like others.
const Letters = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"

var (
	Pairing = "pairing\x00"
	Cable   = "cable\x00\x00\x00"
	errBad  = errors.New("it doesn't have the same key")
)

// NewCode makes a pairing code, for a person to type.
func NewCode() string {
	b := make([]byte, 12)
	rand.Read(b)
	var s strings.Builder
	for i, c := range b {
		if i > 0 && i%4 == 0 {
			s.WriteByte('-')
		}
		s.WriteByte(Letters[c%32])
	}
	return s.String()
}

func hash(s string) []byte { h := sha256.Sum256([]byte(s)); return h[:] }

// CodeKey is the key that a pairing code stands for.
func CodeKey(code string) []byte {
	return hash("Kilobyte Pocket pairing " + strings.ReplaceAll(code, "-", ""))
}

// CableKey is for whoever's on the other end of the cable, who needs no code.
func CableKey() []byte { return hash("Kilobyte Pocket cable") }

type Tunnel struct {
	Reply     []byte // to be sent back
	Own       Pass   // what pairing makes, to be kept for next time
	h, ck, k  []byte
	ins, outs cipher.AEAD
	sent, had uint32
}

func derive(ck, data []byte, n int) [][]byte {
	mac := func(k, d []byte) []byte { m := hmac.New(sha256.New, k); m.Write(d); return m.Sum(nil) }
	t := mac(ck, data)
	out := [][]byte{mac(t, []byte{1})}
	for len(out) < n {
		out = append(out, mac(t, append(append([]byte{}, out[len(out)-1]...), byte(len(out)+1))))
	}
	return out
}

func nonce(n uint64) []byte {
	b := make([]byte, 12)
	binary.LittleEndian.PutUint64(b[4:], n)
	return b
}

func aead(k []byte) cipher.AEAD { a, _ := chacha20poly1305.New(k); return a }

func (t *Tunnel) mix(b []byte) { t.h = hash(string(t.h) + string(b)) }
func (t *Tunnel) mixKey(b []byte) {
	r := derive(t.ck, b, 2)
	t.ck, t.k = r[0], r[1]
}

// Answer is for what a Psion starts with, if key's the one that it should have.
func Answer(start, key []byte) (*Tunnel, error) {
	if len(start) != 56 {
		return nil, errBad
	}
	id, theirs, tag := start[:8], start[8:40], start[40:]
	t := &Tunnel{}
	t.h = hash("Noise_NNpsk0_25519_ChaChaPoly_SHA256")
	t.ck = t.h
	t.mix(append([]byte("POCKET2"), id...))
	r := derive(t.ck, key, 3)
	t.ck, t.k = r[0], r[2]
	t.mix(r[1])
	t.mix(theirs)
	t.mixKey(theirs)
	if _, err := aead(t.k).Open(nil, nonce(0), tag, t.h); err != nil {
		return nil, errBad
	}
	t.mix(tag)
	mine, err := ecdh.X25519().GenerateKey(rand.Reader)
	if err != nil {
		return nil, err
	}
	e := mine.PublicKey().Bytes()
	t.mix(e)
	t.mixKey(e)
	p, err := ecdh.X25519().NewPublicKey(theirs)
	if err != nil {
		return nil, errBad
	}
	shared, err := mine.ECDH(p)
	if err != nil {
		return nil, errBad
	}
	t.mixKey(shared)
	t.Reply = append(append([]byte{}, e...), aead(t.k).Seal(nil, nonce(0), nil, t.h)...)
	ways := derive(t.ck, nil, 2)
	own := derive(t.ck, []byte("Kilobyte Pocket's own"), 2)
	t.Own = Pass{ID: own[1][:8], Key: own[0]}
	t.ins, t.outs = aead(ways[0]), aead(ways[1])
	t.ck, t.k = nil, nil
	return t, nil
}

func (t *Tunnel) Seal(b []byte) []byte {
	o := make([]byte, 4, len(b)+20)
	binary.LittleEndian.PutUint32(o, t.sent)
	o = t.outs.Seal(o, nonce(uint64(t.sent)), b, nil)
	t.sent++
	return o
}

// Open is false if it isn't right, or it has come before.
func (t *Tunnel) Open(b []byte) ([]byte, bool) {
	if len(b) < 20 {
		return nil, false
	}
	n := binary.LittleEndian.Uint32(b)
	if n < t.had || n == ^uint32(0) {
		return nil, false
	}
	r, err := t.ins.Open(nil, nonce(uint64(n)), b[4:], nil)
	if err != nil {
		return nil, false
	}
	t.had = n + 1
	return r, true
}
