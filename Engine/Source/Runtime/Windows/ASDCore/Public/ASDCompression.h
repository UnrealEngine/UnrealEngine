// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// ASD file compression
//--------------------------------------------------------------------------------------------------

// Explicit byte shifts (not multi-char literals) so the on-disk value is stable across
// compilers -- multi-char literals are implementation-defined in C++.
inline constexpr uint32 PSDBCompressedMagic = (uint32('C') << 24) | (uint32('P') << 16) | (uint32('D') << 8) | uint32('B');
inline constexpr uint32 SODBCompressedMagic = (uint32('C') << 24) | (uint32('S') << 16) | (uint32('D') << 8) | uint32('B');

// MinChunkSize (in MB) bounds for the Optimal2Parallel recipe. Normal single-threaded
// compression ignores this value.
inline constexpr int32 DefaultCompressChunkSizeMB = 32;
inline constexpr int32 MinCompressChunkSizeMB     = 1;
inline constexpr int32 MaxCompressChunkSizeMB     = 1024;

enum class ECompressRecipe : uint8
{
	NormalSingleThreaded,
	Optimal2Parallel
};

/** Compress an in-memory buffer into the ASD file format. Supports 1 byte through 4 GiB
 *  uncompressed, matching the decoder's allocation cap. Input remains caller-owned. */
ASDCORE_API bool CompressBuffer(
	TArrayView64<const uint8> UncompressedBytes,
	uint32 Magic,
	int64 MinChunkSize,
	ECompressRecipe Recipe,
	TArray64<uint8>& OutCompressedFile);

/** Decompress an ASD-compressed buffer with a 4 GiB uncompressed allocation cap.
 *  The input remains caller-owned. */
ASDCORE_API bool DecompressBuffer(
	TArrayView64<const uint8> CompressedFile,
	uint32 ExpectedMagic,
	TArray64<uint8>& OutBytes);

/** Compress FilePath through an atomic sibling-file replacement.
 *  Callers must serialize all temp-file operations on the same FilePath.
 *  Recipe selects the Oodle level and plain versus parallel encode. MinChunkSize applies only to
 *  the Optimal2Parallel recipe. Callers must provide the recipe explicitly. */
ASDCORE_API bool CompressFileInPlace(
	const FString& FilePath,
	uint32 Magic,
	int64 MinChunkSize,
	ECompressRecipe Recipe);

/** Decompress FilePath through a sibling temp file. Returns true without writing if already
 *  uncompressed; otherwise uses atomic sibling-file replacement.
 *  Callers must serialize all temp-file operations on the same FilePath. */
ASDCORE_API bool DecompressFileInPlace(const FString& FilePath, uint32 ExpectedMagic);

} // namespace ASDCore
