// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// ASD compile job list -- shared contract between setupcompilejobs (producer), the
// ASDCompileCoordinator commandlet (distributed dispatch), and compilepsdbs (worker). Adding
// fields here is the only edit needed for new args; workers don't need CLI plumbing.
//
// Reader treats missing fields as their C++ defaults, so additive changes are backward
// compatible. Bump ASDCompileJobListVersion only on real incompatibilities (renames, removed
// fields, semantic changes).
//--------------------------------------------------------------------------------------------------

// v2: Common is now ASDCore::FApplicationDesc directly (FASDCompileJobCommon wrapper was
// collapsed). CompressChunkSizeMB / bUseDDCCache compile knobs moved out of the job list (they
// are compile-time config, not part of "what to compile").
inline constexpr int32 ASDCompileJobListVersion = 2;

/** A single PSDB compile job. OutputPath is the absolute path where the worker writes its PSDB. */
struct FASDCompileJobItem
{
	FString AdapterFamily;    // e.g. "AMD_NAVI31:gfx1100"
	uint64  ABI = 0;          // ABI version; serialized as a decimal string for JSON legibility
	FString SODBPath;         // Absolute path to the input SODB
	FString SODBName;         // SODB base filename (no extension), for logging/metadata
	FString OutputPath;       // Absolute path where the worker writes the output PSDB
	FString PluginDLL;        // Absolute path to the IHV compiler plugin DLL
	FString IHV;              // IHV name (e.g. "AMD")
	FString CompilerVersion;  // Driver/compiler version string
};

/** Top-level job list. */
struct FASDCompileJobList
{
	FApplicationDesc           AppDesc;
	TArray<FASDCompileJobItem> Jobs;
};

/** Returns true on success. On failure, populates OutError. */
ASDCORE_API bool WriteASDCompileJobList(const FString& FilePath, const FASDCompileJobList& List, FString& OutError);
ASDCORE_API bool ReadASDCompileJobList(const FString& FilePath, FASDCompileJobList& OutList, FString& OutError);

} // namespace ASDCore
