// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

/** The part of every CompileInputsId that the ASDTool build itself decides. A tool with a different
 *  ToolCompileId makes every group's CompileInputsId stale; 'ASDTool version' reports it so the
 *  backend can tell without running setup. */
struct FToolCompileIdentity
{
	uint32  SchemeVersion = 0;
	uint32  FormatVersion = 0;
	FIoHash CompilerDllHash;  // D3D12StateObjectCompiler.dll of the Agility SDK this tool loads
};

/** Identity of this ASDTool build for a given compiler DLL hash. */
FToolCompileIdentity MakeToolCompileIdentity(const FIoHash& CompilerDllHash);

/** Identity of this ASDTool build, hashing the Agility SDK compiler DLL it loads. */
bool GetToolCompileIdentity(FToolCompileIdentity& OutIdentity, FString& OutError);

/** Hashed first into every CompileInputsId. */
FIoHash ComputeToolCompileId(const FToolCompileIdentity& Identity);

/** One output file of a group. */
struct FCompileInputsOutput
{
	FString Name;       // Output filename, e.g. "default.psdb"
	FString SODBName;   // Source SODB base name
	FIoHash SODBId;     // Hash of the uncompressed SODB
	FIoHash OnDemandInputsId; // Install-on-demand library: OnDemandExport::ComputeOnDemandInputsId; zero otherwise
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
