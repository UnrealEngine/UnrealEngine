// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc

namespace ASDCore
{

// Setup-to-compile contract; only the current schema is accepted.
// Compile verifies SODB/DLL hashes and profile version. Upload checks CompileInputsId against the plan.
inline constexpr int32 ASDCompileJobListVersion = 7;

/** How a run publishes its payloads; one value per job list. Maps onto the manifest's per-entry
 *  ASDCore::EASDPSDBArtifactKind. */
enum class EPSDBDelivery : uint8
{
	File,  // Whole .psdb file per payload (manifest kind "psdb")
	Bpt    // BuildPatchServices package per payload (manifest kind "bpt")
};

/** Parses "File" or "BPT" (case-insensitive). Returns false for anything else. */
bool ParsePSDBDelivery(const FString& Text, EPSDBDelivery& OutDelivery);

/** "File" or "BPT"; the job list and the -PSDBDelivery= flag use the same spelling. */
const TCHAR* GetPSDBDeliveryName(EPSDBDelivery Delivery);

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

	FIoHash SODBId;                 // Hash of the uncompressed SODB
	uint64  AppProfileVersion = 0;  // Resolved at setup; zero is a valid value. Decimal string in JSON
	FIoHash PluginDllHash;          // Bytes of PluginDLL
	FIoHash CompilerDllHash;        // Bytes of D3D12StateObjectCompiler.dll
	FIoHash CompileInputsId;        // Same for every job of one (AdapterFamily, ABI) group
};

/** One planned library of a per-library job list. */
struct FASDCompileJobLibrary
{
	FString Name;  // SODB base filename (FASDCompileJobItem::SODBName)
	// Publish directory relative to the output root and the CDN base path (ShaderIndex::GetLibraryPublishDir): empty
	// for the default group, otherwise the name. Stored so UAT uploads without knowing the default group.
	FString Dir;
	// Install-on-demand library: the OnDemandInputsId of the assignment setup planned with, which compilepsdbs must
	// export with. Zero otherwise.
	FIoHash OnDemandInputsId;
};

/** Top-level job list. */
struct FASDCompileJobList
{
	FApplicationDesc              AppDesc;
	EPSDBDelivery                 Delivery = EPSDBDelivery::File;
	TArray<FASDCompileJobItem>    Jobs;
	// Per library only: every library setup planned, including NoOp libraries without jobs. Compile and upload
	// handle exactly these <OutputDir>/<Dir> folders. Empty for a single-manifest job list.
	TArray<FASDCompileJobLibrary> Libraries;
};

/** Returns true on success. On failure, populates OutError. */
ASDCORE_API bool WriteASDCompileJobList(const FString& FilePath, const FASDCompileJobList& List, FString& OutError);
ASDCORE_API bool ReadASDCompileJobList(const FString& FilePath, FASDCompileJobList& OutList, FString& OutError);

} // namespace ASDCore
