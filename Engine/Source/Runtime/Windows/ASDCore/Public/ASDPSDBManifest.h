// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "ASDUtils.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// Shared by compilepsdbs and the downloader. The downloader selects the highest compatible
// ABI per filename for the local adapter family.
//
// Optional fields may use defaults; incompatible changes require a manifest-version bump.
//--------------------------------------------------------------------------------------------------

inline constexpr int32 ASDPSDBManifestVersion = 4;

/** How one entry's PSDB is fetched. Serialized as "psdb", "bpt" or "ondemand". Set per entry. */
enum class EASDPSDBArtifactKind : uint8
{
	// Path is the (optionally compressed) PSDB file itself.
	Psdb,
	// Path is a BuildPatchServices manifest ('<name>.psdb.manifest') whose single file is the
	// published PSDB file (optionally compressed, as for Psdb); its chunks live next to it.
	Bpt,
	// Path is the TOC of an install-on-demand container ('<name>.psdb.uondemandtoc') whose chunks are the
	// on-demand PSDB blobs of the library's shader groups (ASDOnDemandBlob.h); its partitions live in the
	// chunks folder next to it. The entries are installed per shader group, there is no PSDB file to fetch:
	// PSDBId and PSDBSize describe the PSDB the same entries serialize to.
	OnDemand,
};

/** One published PSDB. Two identities because published and installed bytes can differ: ArtifactId
 *  verifies the fetched object (the PSDB file or the BPT manifest), PSDBId is the installed file. */
struct FASDPSDBManifestEntry
{
	FString AdapterFamily;      // Raw runtime form, e.g. "AMD_NAVI31:gfx1100"
	uint64  ABI = 0;            // Serialized as a decimal string -- exceeds JSON number precision
	FString Path;               // Relative to the manifest's own directory, forward slashes
	EASDPSDBArtifactKind Kind = EASDPSDBArtifactKind::Psdb;

	int64   ArtifactSize = 0;   // Byte count of the fetched object at Path
	FIoHash ArtifactId;         // Hash of the fetched object at Path

	int64   PSDBSize = 0;       // Byte count after decompression; lets the client check free space
	FIoHash PSDBId;             // Hash after decompression -- the installed identity

	// Producer-side provenance, ignored by the downloader. Optional: omitted when unset.
	FIoHash CompileInputsId;    // Hash of every input that affects compiling this entry's (family, ABI) group
	FString CompilerVersion;    // Compiler (driver) version that produced the entry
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

/** Installed PSDB filename for an entry, e.g. "default.psdb" for "x/default.psdb", "x/default.psdb.manifest"
 *  and "x/default.psdb.uondemandtoc". Selection and duplicate checks key on this, not on Path. */
ASDCORE_API FString GetASDPSDBLogicalFilename(const FASDPSDBManifestEntry& Entry);

/** All of the below return true on success and populate OutError on failure. */
ASDCORE_API bool WriteASDPSDBManifest(const FString& FilePath, const FASDPSDBManifest& Manifest, FString& OutError);
/** Accepts only the current version. */
ASDCORE_API bool ParseASDPSDBManifest(TConstArrayView<uint8> Utf8Json, FASDPSDBManifest& OutManifest, FString& OutError);

/** (AdapterFamily, ABI) group key; FString comparison is case-insensitive. */
using FASDPSDBGroupKey = TTuple<FString, uint64>;

/** Build the final manifest from a delta.
 *  - No baseline (initial publish, or a new SODB replacing everything): final = delta.
 *  - Baseline: same SODB required; final = baseline minus every entry in ReplacedGroups, plus the
 *    delta, keeping the baseline's identity and source build. Every delta entry must belong to
 *    ReplacedGroups.
 *  The final set is checked for unsafe paths and adapter-family/ABI/logical-filename or full-path
 *  duplicates (case-insensitive), then sorted by family, ABI and path. */
ASDCORE_API bool ApplyASDPSDBManifestDelta(
	const FASDPSDBManifest* Baseline,
	const FASDPSDBManifest& Delta,
	const TSet<FASDPSDBGroupKey>& ReplacedGroups,
	FASDPSDBManifest& OutFinal,
	FString& OutError);

} // namespace ASDCore
