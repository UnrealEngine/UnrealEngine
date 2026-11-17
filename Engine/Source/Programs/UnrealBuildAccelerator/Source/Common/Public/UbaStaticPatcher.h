// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if PLATFORM_LINUX

#include "UbaStringBuffer.h"

namespace uba
{
	class Logger;

	// Go can retain the required function names in .gopclntab after stripping;
	// static glibc binaries require .symtab for their libc hooks.
	bool BinaryRequiresPatching(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);

	// Filter with BinaryRequiresPatching first.
	bool PatchStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize, StringView outputPath, StringView stubBlobPath);

	// Exposed for focused tests; production callers should use the unified entry points above.
	bool IsGoStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);
	bool IsGlibcStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);
	bool PatchGlibcStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize, StringView outputPath, StringView stubBlobPath);
	bool LooksAlreadyPatched(const u8* data, u32 size);
}

#endif
