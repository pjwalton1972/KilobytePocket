// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

//go:build !windows

package web

import (
	"os"
	"os/exec"
)

// wires gives the browser the ends that it reads and writes, which it expects to be 3 and 4.
func wires(c *exec.Cmd, in, out *os.File) {
	c.ExtraFiles = []*os.File{in, out}
	c.Args = append(c.Args, "--remote-debugging-pipe")
}
