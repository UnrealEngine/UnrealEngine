// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Package term holds the small amount of terminal handling shared by the
// EpicClang command-line tools: the ANSI escape sequences used for coloured
// output, detection of whether stdout is a real console, and enabling
// Windows virtual-terminal processing so the escapes are honoured.
package term

// ANSI escape sequences. CSI is the control sequence introducer; the remaining
// values are complete sequences built on top of it.
const (
	CSI        = "\x1b["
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
var StdoutIsTerminal = stdoutIsTerminal()

// Paint wraps s in the given ANSI colour sequence, returning s unchanged when
// stdout is not a console (so redirected output stays clean).
func Paint(color, s string) string {
	if !StdoutIsTerminal {
		return s
	}
	return color + s + Normal
}
