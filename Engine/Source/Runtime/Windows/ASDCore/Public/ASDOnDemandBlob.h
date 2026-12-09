// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoChunkId.h"
#include "IO/IoHash.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// On-demand PSDB blobs
//
// The compiled PSDB entries of one IoStore shader group for one (adapter family, ABI), delivered as a chunk
// of an install-on-demand container next to the group's shader code. The blob compresses its own payload,
// against a dictionary that is one more chunk of the same container; the container's Oodle encoding stores
// those blocks raw because they do not shrink further.
//
// Layout (little endian):
//   Header:  uint32 Magic, uint32 Version, uint32 HeaderSize, uint32 Compression, uint64 RawPayloadSize,
//            uint64 ABI, 12 bytes dictionary chunk id (zero: none), uint32 Size, UTF-8 adapter family.
//            The payload starts at HeaderSize, so a later writer can append header fields.
//   Payload: uint32 NumEntries, per entry: uint32 Size, group key, uint32 GroupVersion, uint32 NumValues,
//            per value: uint32 Size, value key, uint32 Type, uint32 Size, value.
//--------------------------------------------------------------------------------------------------

inline constexpr uint32 OnDemandBlobMagic = (uint32('B') << 24) | (uint32('D') << 16) | (uint32('S') << 8) | uint32('A');
inline constexpr uint32 OnDemandBlobVersion = 2;
/** Hard cap on one shader group's uncompressed payload, enforced by both writer and reader. */
inline constexpr uint64 MaxOnDemandBlobPayloadSize = 64ull << 20;

/** How a blob's payload is stored. Serialized by value. */
enum class EOnDemandBlobCompression : uint32
{
	None = 0,
	// One zstd frame. With a dictionary, the frame names the dictionary's zstd ID and the header names its chunk.
	Zstd = 1,
};

struct FOnDemandBlobHeader
{
	FString AdapterFamily; // Raw runtime form, e.g. "AMD_NAVI31:gfx1100"
	uint64 ABI = 0;
	EOnDemandBlobCompression Compression = EOnDemandBlobCompression::None;
	/** Chunk of the same container that holds the dictionary the payload needs; invalid when it needs none. */
	FIoChunkId DictionaryChunkId = FIoChunkId::InvalidChunkId;
	uint64 RawPayloadSize = 0;
};

/** One PSDB value: a D3D12_COMPILER_VALUE_TYPE and its bytes, stored under ValueKey. */
struct FOnDemandBlobValue
{
	TArray<uint8> ValueKey;
	uint32 Type = 0;
	TArray<uint8> Value;
};

/** One PSDB group key (the PSO's lookup key) with the values the driver stores for it. */
struct FOnDemandBlobEntry
{
	TArray<uint8> GroupKey;
	uint32 GroupVersion = 0;
	TArray<FOnDemandBlobValue> Values;
};

/** Serializes Entries as a raw payload. Fails when a size does not fit in 32 bits. */
ASDCORE_API bool WriteOnDemandBlobPayload(TConstArrayView<FOnDemandBlobEntry> Entries, TArray64<uint8>& OutPayload);

/** Parses a raw payload. Fails on a truncated buffer or trailing bytes. */
ASDCORE_API bool ReadOnDemandBlobPayload(TConstArrayView64<uint8> Payload, TArray<FOnDemandBlobEntry>& OutEntries, FString& OutError);

/** Writes Header followed by StoredPayload, the payload as Header.Compression stores it. */
ASDCORE_API bool WriteOnDemandBlob(const FOnDemandBlobHeader& Header, TConstArrayView64<uint8> StoredPayload, TArray64<uint8>& OutBytes);

/** Parses the header of a blob; OutStoredPayload views the rest of Bytes. Fails on a wrong magic or version or an unknown compression. */
ASDCORE_API bool ReadOnDemandBlobHeader(TConstArrayView64<uint8> Bytes, FOnDemandBlobHeader& OutHeader, TConstArrayView64<uint8>& OutStoredPayload, FString& OutError);

/**
 * Returns the raw payload of a blob. A zstd payload that names a dictionary needs that dictionary registered
 * (UE::Compression::Zstd::RegisterDictionary on the bytes of the chunk Header.DictionaryChunkId) for the call.
 */
ASDCORE_API bool DecompressOnDemandBlobPayload(const FOnDemandBlobHeader& Header, TConstArrayView64<uint8> StoredPayload, TArray64<uint8>& OutPayload, FString& OutError);

/**
 * Chunk id of the on-demand PSDB blob of a shader group: the 11 hash bytes of the group's chunk id with the
 * PrecompiledShaderCache type. The installer derives it from the group chunk it resolves for a package.
 */
ASDCORE_API FIoChunkId GetOnDemandBlobChunkId(const FIoChunkId& ShaderGroupChunkId);

/** Chunk id of a dictionary: the leading 11 bytes of the hash of its bytes with the PrecompiledShaderCache type. */
ASDCORE_API FIoChunkId GetOnDemandDictionaryChunkId(const FIoHash& DictionaryHash);

} // namespace ASDCore
