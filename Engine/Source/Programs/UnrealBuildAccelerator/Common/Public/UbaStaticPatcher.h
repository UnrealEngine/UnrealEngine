// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if PLATFORM_LINUX

#include "UbaStringBuffer.h"

namespace uba
{
	class Logger;

	// Returns true if the file at `path` is an ELF with no PT_INTERP,
	// i.e. a statically-linked executable that cannot be LD_PRELOAD'd
	// and needs the static-detour rewrite instead.
	//
	// Returns false for dynamic ELFs, non-ELFs, missing files, or any
	// parse error. Errors are logged at Info level (not Error) so this
	// can be called speculatively on every launch.
	bool IsStaticallyLinkedElf(Logger& logger, const tchar* path);

	// Produces a patched copy of a statically-linked ELF binary with the
	// UBA static-detour stub embedded. The patched binary, when run,
	// executes the stub at process entry and then jumps to the target's
	// original entry.
	//
	// Intended for the UbaCli -patchbinary=<in> -out=<out> path and the
	// UbaCli `local`/`remote` paths when they see a statically-linked
	// Go or C/C++ target. Dynamic binaries use the LD_PRELOAD path
	// instead and don't touch this code.
	//
	// The stub blob is loaded from disk (UbaStaticStub.bin,
	// shipped alongside UbaCli / UbaAgent).
	bool PatchStaticBinary(Logger& logger, const tchar* inputPath, const tchar* outputPath, const tchar* stubBlobPath);
}

#endif
