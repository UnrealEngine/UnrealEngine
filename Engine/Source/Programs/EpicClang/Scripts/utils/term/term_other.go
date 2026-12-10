// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

//go:build !windows

package term

import "os"

// stdoutIsTerminal reports whether stdout is a character device, which is how a
// terminal appears on a Unix host.
func stdoutIsTerminal() bool {
	info, err := os.Stdout.Stat()
	return err == nil && info.Mode()&os.ModeCharDevice != 0
}

// EnableColors does nothing, because Unix terminals interpret ANSI escape
// sequences without being asked to.
func EnableColors() {}
