// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "ASDUtils.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// ASD PSDB manifest -- the contract between the build (compilepsdbs, producer) and the client
// downloader (consumer). Published alongside the PSDBs it describes. The client fetches it first,
// selects the entry matching the local adapter family and driver ABI range, then downloads that
// one PSDB.
//
// Reader treats missing fields as their C++ defaults, so additive changes stay backward
// compatible. Bump ASDPSDBManifestVersion only on real incompatibilities.
//--------------------------------------------------------------------------------------------------

inline constexpr int32 ASDPSDBManifestVersion = 2;

/** One published PSDB. Two identities because published and installed bytes differ under
 *  compression: ArtifactId verifies the download, PSDBId is the installed file. Equal when
 *  compression is off. */
struct FASDPSDBManifestEntry
{
	FString AdapterFamily;      // Raw runtime form, e.g. "AMD_NAVI31:gfx1100"
	uint64  ABI = 0;            // Serialized as a decimal string -- exceeds JSON number precision
	FString Path;               // Relative to the manifest's own directory, forward slashes

	int64   ArtifactSize = 0;   // Published byte count (compressed when compression is enabled)
	FIoHash ArtifactId;         // Hash of the published bytes

	int64   PSDBSize = 0;       // Byte count after decompression; lets the client check free space
	FIoHash PSDBId;             // Hash after decompression -- the installed identity

};

/** Top-level manifest. */
struct FASDPSDBManifest
{
	FString SourceBuild;
	FApplicationDesc Identity;
	FIoHash SODBId;
	TArray<FASDPSDBManifestEntry> Files;
};

/** Return true only for a normalized relative artifact path. */
ASDCORE_API bool IsSafePSDBManifestPath(const FString& Path);

/** All of the below return true on success and populate OutError on failure. */
ASDCORE_API bool WriteASDPSDBManifest(const FString& FilePath, const FASDPSDBManifest& Manifest, FString& OutError);
ASDCORE_API bool ParseASDPSDBManifest(TConstArrayView<uint8> Utf8Json, FASDPSDBManifest& OutManifest, FString& OutError);

} // namespace ASDCore
