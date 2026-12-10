// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/CompressionFlags.h"
#include "Misc/Optional.h"

/** zstd support for FCompression, which handles NAME_Zstd. These functions are thread-safe. */
namespace UE::Compression::Private::Zstd
{
	/** Returns the buffer size that compressing UncompressedSize bytes needs, or nothing if zstd cannot compress that much. */
	[[nodiscard]] TOptional<int64> GetCompressedBufferSize(int64 UncompressedSize);

	/**
	 * Compresses into CompressedBuffer, whose capacity CompressedSize gives on entry; on success, CompressedSize is the compressed size.
	 * A CompressionData that is a dictionary ID selects that registered dictionary; any other value means none.
	 */
	[[nodiscard]] bool Compress(void* CompressedBuffer, int64& CompressedSize, const void* UncompressedBuffer, int64 UncompressedSize,
		ECompressionFlags Flags, uintptr_t CompressionData);

	/** Decompresses into UncompressedBuffer. Succeeds only if the data is one frame that decompresses to exactly UncompressedSize bytes. */
	[[nodiscard]] bool Uncompress(void* UncompressedBuffer, int64 UncompressedSize, const void* CompressedBuffer, int64 CompressedSize);
}
