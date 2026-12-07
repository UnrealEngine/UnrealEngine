// Copyright Epic Games, Inc. All Rights Reserved.

package term

import (
	"os"
	"syscall"
)

// stdoutIsTerminal reports whether stdout is a Windows console.
func stdoutIsTerminal() bool {
	var mode uint32
	err := syscall.GetConsoleMode(syscall.Handle(os.Stdout.Fd()), &mode)
	return err == nil
}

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
