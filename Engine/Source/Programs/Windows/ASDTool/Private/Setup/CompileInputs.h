// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc
#include "ASDFiles/PSDBFile.h"

namespace ASDTool
{

// Group-level compile identity used by setup to decide whether to rebuild.
// ArtifactId identifies output bytes; per-PSO DDC keys have separate versioning.

/** Bump when an ASDTool change alters the produced PSDB content for identical inputs. */
inline constexpr uint32 ASDCompileFormatVersion = 1;

/** One output file of a group. Generated outputs (empty.psdb) have no SODB. */
struct FCompileInputsOutput
{
	FString Name;       // Output filename, e.g. "default.psdb"
	FString SODBName;   // Source SODB base name; empty for generated outputs
	FIoHash SODBId;     // Hash of the uncompressed SODB; zero for generated outputs
};

struct FCompileInputsDesc
{
	FString IHV;
	FString AdapterFamily;          // Raw runtime form, e.g. "AMD_NAVI31:gfx1100"
	uint64  ABI = 0;
	FString CompilerVersion;
	FIoHash PluginDllHash;
	FIoHash CompilerDllHash;        // D3D12StateObjectCompiler.dll
	uint64  AppProfileVersion = 0;  // Zero is a valid resolved value
	ASDCore::FApplicationDesc Identity;  // ExePath is machine-local and excluded
	EPSDBBackend PSDBBackend = EPSDBBackend::Sql;
	TArray<FCompileInputsOutput> Outputs;  // Order does not matter; hashed sorted by Name
};

/** Compute the CompileInputsId. Output names must be unique (case-insensitive); callers validate. */
FIoHash ComputeCompileInputsId(const FCompileInputsDesc& Desc);

/** Folder id for one published file: Blake3(CompileInputsId, ArtifactId). */
FIoHash ComputePublishFolderId(const FIoHash& CompileInputsId, const FIoHash& ArtifactId);

/** Manifest-relative published path: "PSDBData/<PublishFolderId>/<Name>". */
FString MakePublishedPSDBPath(const FIoHash& CompileInputsId, const FIoHash& ArtifactId, const FString& Name);

} // namespace ASDTool
