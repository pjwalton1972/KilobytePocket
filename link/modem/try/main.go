// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

// Command try lets tests/modem.cpp try Link's modem as it does the emulator's: B and a byte for it, F and the time for its turn, which
// is answered with whether it has a carrier, how much it has to say, and that; or H to hang up.
package main

import (
	"bufio"
	"encoding/binary"
	"io"
	"os"

	"kilobyte.uk/pocketlink/modem"
)

func main() {
	in, out := bufio.NewReader(os.Stdin), bufio.NewWriter(os.Stdout)
	m := modem.New(func() {})
	for {
		b := make([]byte, 9)
		if _, err := io.ReadFull(in, b[:2]); err != nil {
			return
		}
		switch b[0] {
		case 'B':
			m.Take(b[1])
		case 'H':
			m.HangUp()
		case 'F':
			io.ReadFull(in, b[2:])
			m.Frame(int64(binary.LittleEndian.Uint64(b[1:])))
			c := byte(0)
			if m.Where() != "" {
				c = 1
			}
			out.WriteByte(c)
			binary.Write(out, binary.LittleEndian, uint32(len(m.Out)))
			out.Write(m.Out)
			m.Out = nil
			out.Flush()
		}
	}
}
