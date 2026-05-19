// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// ASD compile job list
//
// Shared contract between `ASDTool setupcompilejobs` (producer), the ASDCompileCoordinator
// commandlet (dispatches each entry distributedly), and `ASDTool compilepsdbs` (worker, picks one
// entry by -JobIndex). Adding/renaming fields here is the only edit required for new arguments;
// workers don't need command-line plumbing for them. Bump ASDCompileJobListVersion when the JSON
// shape changes incompatibly.
//--------------------------------------------------------------------------------------------------

/** Current on-disk schema version. Bump whenever the JSON shape changes incompatibly. */
inline constexpr int32 ASDCompileJobListVersion = 1;

/** Args shared by every job in the list. Application descriptor strings forwarded to the
 *  compiler at compile time. */
struct FASDCompileJobCommon
{
	FString AppName;
	FString ExeFilename;
	FString EngineName;
};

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
	FASDCompileJobCommon       Common;
	TArray<FASDCompileJobItem> Jobs;
};

/** Serialize a compile-job list to a JSON file.
 *  Returns true on success. On failure, populates OutError with a human-readable message. */
ASDCORE_API bool WriteASDCompileJobList(const FString& FilePath, const FASDCompileJobList& List, FString& OutError);

/** Load and validate a compile-job list from a JSON file.
 *  Rejects lists with a different schema version than ASDCompileJobListVersion.
 *  Returns true on success. On failure, populates OutError with a human-readable message. */
ASDCORE_API bool ReadASDCompileJobList(const FString& FilePath, FASDCompileJobList& OutList, FString& OutError);

} // namespace ASDCore
