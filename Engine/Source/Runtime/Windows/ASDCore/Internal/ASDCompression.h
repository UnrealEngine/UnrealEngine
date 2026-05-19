// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// ASD file compression
//
// ASD compressed files (.psdb.oodle, future .sodb.oodle) carry an FCompressedHeader followed by
// Kraken-Optimal2 compressed payload. The magic identifies the payload type so consumers can
// reject mismatched files (e.g. attempting to decompress an SODB as a PSDB).
//--------------------------------------------------------------------------------------------------

/** Header written at the start of every ASD-compressed file. */
struct FCompressedHeader
{
	uint32 Magic;
	uint32 Version;
	int64  UncompressedSize;
	int64  CompressedSize;
};

/** Current header format version. Bump on incompatible header layout changes. */
inline constexpr uint32 ASDCompressedVersion = 1;

// Magic constants use explicit byte shifts rather than multi-character literals to guarantee
// stable on-disk values regardless of compiler or endianness (multi-char literals are
// implementation-defined in C++ and should not be used for persisted file format identifiers).
inline constexpr uint32 PSDBCompressedMagic = (uint32('C') << 24) | (uint32('P') << 16) | (uint32('D') << 8) | uint32('B');
inline constexpr uint32 SODBCompressedMagic = (uint32('C') << 24) | (uint32('S') << 16) | (uint32('D') << 8) | uint32('B');  // Reserved for future SODB compression

/** Compress a file with Kraken Optimal2, writing to FilePath + ".oodle". The output file is
 *  prefixed with FCompressedHeader carrying the given Magic. Deletes the original file on
 *  success. Logs errors via LogASDCore. Returns true on success.
 *  Magic should be one of PSDBCompressedMagic / SODBCompressedMagic. */
ASDCORE_API bool CompressFile(const FString& FilePath, uint32 Magic);

/** Decompress an ASD-compressed file with Kraken. Creates the output directory if needed.
 *  Validates the header magic against ExpectedMagic and rejects on mismatch. Logs errors via
 *  LogASDCore. Returns true on success. */
ASDCORE_API bool DecompressFile(const FString& CompressedPath,
                                const FString& OutputPath,
                                uint32 ExpectedMagic);

} // namespace ASDCore
