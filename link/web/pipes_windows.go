// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton

package web

import (
	"fmt"
	"os"
	"os/exec"
	"syscall"
)

// wires gives the browser the ends that it reads and writes, and says which they are.
func wires(c *exec.Cmd, in, out *os.File) {
	i, o := syscall.Handle(in.Fd()), syscall.Handle(out.Fd())
	syscall.SetHandleInformation(i, syscall.HANDLE_FLAG_INHERIT, syscall.HANDLE_FLAG_INHERIT)
	syscall.SetHandleInformation(o, syscall.HANDLE_FLAG_INHERIT, syscall.HANDLE_FLAG_INHERIT)
	c.SysProcAttr = &syscall.SysProcAttr{AdditionalInheritedHandles: []syscall.Handle{i, o}, HideWindow: true}
	c.Args = append(c.Args, "--remote-debugging-pipe", fmt.Sprintf("--remote-debugging-io-pipes=%d,%d", i, o))
}
