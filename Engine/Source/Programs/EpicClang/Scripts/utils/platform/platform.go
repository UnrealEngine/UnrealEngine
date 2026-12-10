// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Package platform names the operating systems and architectures that the
// EpicClang toolchain is built on and built for. The build script and the tools
// that read its output back share these values so that both spell a platform
// the same way.
package platform

// OS is an operating system. It describes both the host that a toolchain runs
// on and the target that a runtime is compiled for. It is a named type rather
// than a bare string so that the compiler rejects an arbitrary string where an
// operating system is expected, and so that every place that switches on one
// can be found and extended when a new operating system is added.
//
// The value doubles as the lowercase token used in build flavors such as
// "windows-x64" and in the deployed directory layout.
type OS string

const (
	Windows OS = "windows"
	Linux   OS = "linux"
	Mac     OS = "mac"
)

// Arch is a processor architecture. It describes both the host that a toolchain
// runs on and the target that a runtime is compiled for, and is a named type
// for the same reasons as OS.
//
// The value doubles as the lowercase token used in build flavors such as
// "windows-x64" and as the deployed bin/<arch> and lib/<arch> directory names.
type Arch string

const (
	X64   Arch = "x64"
	Arm64 Arch = "arm64"
)
