// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package web

import (
	"bytes"
	"encoding/binary"
	"image"
	"image/color"
	_ "image/gif"
	_ "image/jpeg"
	_ "image/png"

	_ "golang.org/x/image/bmp"
	"golang.org/x/image/draw"
	_ "golang.org/x/image/webp"
)

// Grey is a picture as the Psion shows it: four greys, four dots to a byte.
type Grey struct {
	W, H int
	Dots []byte
}

// Message is what's sent, as number n of the page's.
func (g *Grey) Message(n int) []byte {
	b := binary.LittleEndian.AppendUint16(nil, uint16(n))
	b = binary.LittleEndian.AppendUint16(b, uint16(g.W))
	return append(binary.LittleEndian.AppendUint16(b, uint16(g.H)), Deflate(g.Dots)...)
}

// NewGrey is none if it's too small to be worth having.
func NewGrey(b []byte) (*Grey, error) {
	c, _, err := image.DecodeConfig(bytes.NewReader(b))
	if err != nil {
		return nil, err
	}
	if c.Width*c.Height > 60_000_000 || c.Width < 1 || c.Height < 1 {
		return nil, Trouble("It's too big")
	}
	im, _, err := image.Decode(bytes.NewReader(b))
	if err != nil {
		return nil, err
	}
	k := min(1, picW/float64(c.Width), picH/float64(c.Height))
	w, h := max(1, int(float64(c.Width)*k+.5)), max(1, int(float64(c.Height)*k+.5))
	if w*h < 600 {
		return nil, nil
	}
	small := image.NewRGBA(image.Rect(0, 0, w, h))
	draw.Draw(small, small.Rect, image.NewUniform(color.White), image.Point{}, draw.Src)
	draw.CatmullRom.Scale(small, small.Rect, im, im.Bounds(), draw.Over, nil)
	dots := make([]int, w*h)
	var many [256]int
	for i := range dots {
		p := small.Pix[i*4:]
		dots[i] = (int(p[0])*299 + int(p[1])*587 + int(p[2])*114) / 1000
		many[dots[i]]++
	}
	// The darkest is black and the lightest white, but for a few odd ones.
	low, high := 0, 255
	for n := many[0]; n <= w*h/100 && low < 255; n += many[low] {
		low++
	}
	for n := many[255]; n <= w*h/100 && high > 0; n += many[high] {
		high--
	}
	g := &Grey{w, h, make([]byte, 0, (w+3)/4*h)}
	// Spreading what's left over from each dot to those round it, but not all of it: it's crisper, and packs smaller.
	left := make([]int, w+2)
	for y := 0; y < h; y++ {
		next, carry, row := make([]int, w+2), 0, make([]byte, (w+3)/4)
		for x := 0; x < w; x++ {
			d := dots[y*w+x]
			if high > low {
				d = max(0, min(255, (d-low)*255/(high-low)))
			}
			v := 255 - d + (left[x+1]+carry)>>4
			q := 0
			for _, s := range []int{43, 128, 213} {
				if v >= s {
					q++
				}
			}
			e := (v - q*85) * 7 >> 3
			carry = e * 7
			next[x] += e * 3
			next[x+1] += e * 5
			next[x+2] += e
			row[x>>2] |= byte(q << ((x & 3) * 2))
		}
		left = next
		g.Dots = append(g.Dots, row...)
	}
	return g, nil
}
