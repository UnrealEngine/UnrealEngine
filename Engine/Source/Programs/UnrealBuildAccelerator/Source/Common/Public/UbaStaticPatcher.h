// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if PLATFORM_LINUX

#include "UbaStringBuffer.h"
#include "UbaVector.h"

namespace uba
{
	class Logger;

	// Go can retain the required function names in .gopclntab after stripping;
	// static glibc binaries require .symtab for their libc hooks.
	bool BinaryRequiresPatching(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);

	bool ReadStaticStub(Logger& logger, StringView path, Vector<u8>& out);

	// Filter with BinaryRequiresPatching first.
	bool PatchStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize, StringView outputPath, const Vector<u8>& blob);

	// Exposed for focused tests; production callers should use the unified entry points above.
	bool IsGoStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);
	bool IsGlibcStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize);
	bool PatchGlibcStaticBinary(Logger& logger, StringView inputPath, const u8* inputData, u32 inputSize, StringView outputPath, const Vector<u8>& blob);
	bool LooksAlreadyPatched(const u8* data, u32 size);
}

#endif
