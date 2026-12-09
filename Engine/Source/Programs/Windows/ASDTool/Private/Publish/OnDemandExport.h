// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ASDOnDemandBlob.h"
#include "ASDFiles/PSDBFile.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoBuffer.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoChunkId.h"
#include "IO/IoHash.h"
#include "Templates/UniquePtr.h"
#include "Utils/ASDShaderIndex.h"

namespace ASDTool::OnDemandExport
{

//--------------------------------------------------------------------------------------------------
// On-demand export: compilepsdbs splits the merged entries of each install-on-demand library job into one blob per
// IoStore shader group and writes the blobs, with the dictionary they are compressed against, as one
// install-on-demand container per library and (family, ABI), so the client installs a group's compiled PSOs in the
// same request as its shader code. The container replaces the library's PSDB file in the manifest.
//--------------------------------------------------------------------------------------------------

struct FLibraryExportStats
{
	int32 NumEntries = 0;
	int32 NumComputeEntries = 0;  // Group key is a shader hash of a group
	int32 NumPartialEntries = 0;  // Group key is a partial program key of a group's shader
	int32 NumUnmappedEntries = 0; // Graphics PSOs and anything else the groups do not account for
	int32 NumGroups = 0;
	int32 NumBlobs = 0;
	int64 PayloadBytes = 0;       // Raw payloads of the blobs
	int64 BlobBytes = 0;          // Blobs as stored: header and compressed payload
	int32 DictionaryBytes = 0;
	double BlobsSeconds = 0.0;      // Map the entries to groups, serialize and read back the payloads
	double DictionarySeconds = 0.0; // Train the dictionary
	double CompressSeconds = 0.0;   // Compress, read back and chunk-encode the blobs and the dictionary
	double WriteSeconds = 0.0;      // Write the partitions and the TOC
};

/** The raw payload of one blob of a library, for one of its shader groups. */
struct FLibraryBlob
{
	FIoChunkId BlobChunkId;
	TArray64<uint8> Payload;
};

/**
 * Maps one library's PSDB entries to its shader groups and serializes a payload per group with entries, in the
 * library's group order (the order IoStore lays the group chunks out in). Each payload is read back to check it.
 * Fails when the library has no groups (a version 1 assignment).
 */
bool BuildLibraryBlobs(
	const ShaderIndex::FLibraryAssignment& Library,
	TConstArrayView<FPSDBEntry> Entries,
	TArray<FLibraryBlob>& OutBlobs,
	FLibraryExportStats& OutStats);

/**
 * Compresses the blob payloads of one container. The export only goes through this interface, so another codec or
 * dictionary scheme is one more implementation; the runtime side of a codec is ASDCore::DecompressOnDemandBlobPayload.
 */
class IBlobCompressor
{
public:
	virtual ~IBlobCompressor() = default;

	/** How Compress stores a payload; goes into the blob header. */
	virtual ASDCore::EOnDemandBlobCompression GetCompression() const = 0;

	/**
	 * Called once with every payload of the container before the first Compress. OutDictionary receives the
	 * dictionary the payloads are compressed against, which the container ships as a chunk; empty when there is none.
	 */
	virtual bool Prepare(TConstArrayView<TConstArrayView64<uint8>> Payloads, TArray<uint8>& OutDictionary) = 0;

	/** Compresses one payload. Thread-safe. */
	virtual bool Compress(TConstArrayView64<uint8> Payload, TArray64<uint8>& OutStored) const = 0;
};

/** Measured on the install-on-demand libraries: 2 to 2.5 points smaller than level 9 against the same dictionary, at
 *  10 to 14 times the compression time, which is still of the order of the dictionary training. Decoding costs the same. */
inline constexpr int32 DefaultZstdLevel = 19;
inline constexpr int32 DefaultZstdDictionarySize = 4 << 20;

/**
 * zstd at Level against a dictionary of up to DictionarySize bytes that Prepare trains on the container's own payloads.
 * Prepare is not thread-safe across compressors: zstd's trainer writes a static, so the caller runs one at a time.
 */
TUniquePtr<IBlobCompressor> MakeZstdBlobCompressor(int32 Level = DefaultZstdLevel, int32 DictionarySize = DefaultZstdDictionarySize);

/** A chunk encoded the way the on-demand TOC stores it. */
struct FEncodedChunk
{
	FIoChunkId ChunkId;
	uint64 RawSize = 0;
	FIoBuffer EncodedBlocks;          // AES-aligned blocks, back to back
	TArray<uint32> BlockSizes;        // Unaligned encoded sizes
	TArray<FIoBlockHash> BlockHashes; // Of the aligned blocks
};

/** Block size the chunks are encoded with and the container's TOC declares. IoStore's default. */
inline constexpr uint32 CompressionBlockSize = 64u << 10;

/**
 * Encodes Raw in CompressionBlockSize blocks as IoStore encodes container chunks. The encoder has no uncompressed
 * mode: it stores a block raw when Oodle does not shrink it, which is what happens to a blob's compressed payload.
 */
bool EncodeChunk(const FIoChunkId& ChunkId, TConstArrayView64<uint8> Raw, FEncodedChunk& OutChunk);

/** IasTool Upload's default partition size, which the install-on-demand shader containers are uploaded with. */
inline constexpr int32 DefaultMaxPartitionSize = 2 << 20;

/**
 * Name of the ASD container that goes with the install-on-demand container IADContainer (the library's
 * CodeContainer) for one (family, ABI), e.g. pakchunk100iad-WindowsClient-asd-amd_navi48_gfx1201-9007201352888044.
 */
FString GetOnDemandContainerName(const FString& IADContainer, const FString& AdapterFamily, uint64 ABI);

/**
 * Identity of everything the export of an install-on-demand library depends on besides the compiled entries: the
 * library's shader groups and code container, the blob format and the export's settings. setupcompilejobs folds it
 * into the library's CompileInputsId, so a regrouped library, a library that becomes install-on-demand and an export
 * that changes are compiled again instead of keeping a published container that no longer matches.
 */
FIoHash ComputeOnDemandInputsId(const ShaderIndex::FLibraryAssignment& Library);

/** File name of a library's TOC: the library's PSDB file name with the TOC extension, which the manifest keys on. */
FString GetOnDemandTocFileName(const FString& PSDBFileName);

struct FContainerConfig
{
	// Receives TocFileName and chunks/<xx>/<hash>.iopart. The runtime resolves the partitions of a TOC it mounts by
	// URL in the chunks folder next to that TOC.
	FString OutputDir;
	FString TocFileName;
	FString ContainerName;
	FString BuildVersion;
	FString TargetPlatform;
	FString HostGroupName;
	int32 MaxPartitionSize = DefaultMaxPartitionSize; // 0: one partition per chunk
};

struct FContainerResult
{
	FString TocPath;
	FIoHash TocId;
	int64 TocSize = 0;
	int32 NumChunks = 0;
	int32 NumPartitions = 0;
	int64 EncodedBytes = 0;
};

/**
 * Writes Chunks as one install-on-demand container, packed into partitions of up to MaxPartitionSize in the order
 * given, as IasTool Upload packs a container. Not encrypted. Reads the TOC back to check it.
 */
bool WriteContainer(TConstArrayView<FEncodedChunk> Chunks, const FContainerConfig& Config, FContainerResult& OutResult);

/** A partition file a TOC names, with the hash and size the TOC records for it. */
struct FContainerPartition
{
	FString Path;
	FIoHash Hash;
	int64 Size = 0;
};

/** The partitions the TOC at TocPath names, in the chunks folder next to it. Fails when the TOC does not read. */
bool ListContainerPartitions(const FString& TocPath, TArray<FContainerPartition>& OutPartitions);

/**
 * The export of one library job, in three steps so the caller can run the dictionary training apart from the rest:
 * BuildContainerBlobs, then TrainContainerDictionary, then WriteContainerExport. The container holds one blob per
 * shader group, compressed by the compressor, and its dictionary as the first chunk.
 */
struct FContainerExport
{
	TArray<FLibraryBlob> Blobs;
	TArray<uint8> Dictionary;
	FLibraryExportStats Stats;
};

/**
 * The blob payloads of a job's entries. Fails when the library has entries but none of them is in a shader group: the
 * assignment is not the one the SODB was made from. No blobs (a job without entries) means there is nothing to write.
 */
bool BuildContainerBlobs(const ShaderIndex::FLibraryAssignment& Library, TConstArrayView<FPSDBEntry> Entries, FContainerExport& OutExport);

/** Prepares Compressor on the blobs, which trains the dictionary. Call only with blobs, one training at a time. */
bool TrainContainerDictionary(IBlobCompressor& Compressor, FContainerExport& InOutExport);

/**
 * Compresses the blobs, reads each back through the runtime's reader and writes the container. Releases the payloads
 * as it goes. Writes nothing for a job without blobs and leaves OutResult.TocPath empty: such a container would not mount.
 */
bool WriteContainerExport(
	const ShaderIndex::FLibraryAssignment& Library,
	FContainerExport& InOutExport,
	const FString& AdapterFamily,
	uint64 ABI,
	const IBlobCompressor& Compressor,
	const FContainerConfig& Config,
	FContainerResult& OutResult);

} // namespace ASDTool::OnDemandExport
