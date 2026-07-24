// Copyright Epic Games, Inc. All Rights Reserved.

// Package term holds the small amount of terminal handling shared by the
// EpicClang command-line tools: the ANSI escape sequences used for coloured
// output, detection of whether stdout is a real console, and enabling
// Windows virtual-terminal processing so the escapes are honoured.
package term

import (
	"os"
	"syscall"
)

// ANSI escape sequences. CSI is the control sequence introducer; the remaining
// values are complete sequences built on top of it.
const (
	CSI        = "["
	EraseLine  = CSI + "2K"
	CursorLeft = CSI + "G"
	Normal     = CSI + "0m"
	Faint      = CSI + "2m"
	Red        = CSI + "31m"
	Green      = CSI + "32m"
	Blue       = CSI + "34m"
)

// StdoutIsTerminal is true if stdout is connected to a console (not a pipe or
// file). It is evaluated once at package initialisation.
var StdoutIsTerminal = func() bool {
	var mode uint32
	err := syscall.GetConsoleMode(syscall.Handle(os.Stdout.Fd()), &mode)
	return err == nil
}()

// EnableColors turns on virtual-terminal processing for stdout so ANSI escape
// sequences are interpreted rather than printed literally. It is a no-op when
// stdout is not a console.
func EnableColors() {
	if !StdoutIsTerminal {
		return
	}
	const enableVirtualTerminalProcessing = 0x0004
	stdout := syscall.Handle(os.Stdout.Fd())
	var mode uint32
	syscall.GetConsoleMode(stdout, &mode)
	syscall.MustLoadDLL("kernel32").
		MustFindProc("SetConsoleMode").
		Call(uintptr(stdout), uintptr(mode|enableVirtualTerminalProcessing))
}

// Paint wraps s in the given ANSI colour sequence, returning s unchanged when
// stdout is not a console (so redirected output stays clean).
func Paint(color, s string) string {
	if !StdoutIsTerminal {
		return s
	}
	return color + s + Normal
}
