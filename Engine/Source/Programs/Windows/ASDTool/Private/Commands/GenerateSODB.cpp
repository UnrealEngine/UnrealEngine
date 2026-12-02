// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ASDToolCommands.h"
#include "Utils/ASDToolUtil.h"

#include "ASDCompression.h"
#include "ASDUtils.h"

#include "ASDFiles/SODBFile.h"
#include "Utils/ASDToolShaderUtils.h"
#include "Utils/ASDShaderIndex.h"
#include "Utils/ASDD3D12Utils.h"
#include "Utils/ASDSqlUtils.h"
#include "D3D12ShaderUtils.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeRWLock.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformAtomics.h"
#include "PipelineCacheUtilities.h"
#include "PipelineFileCache.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "ZenShaderLibraryInput.h"
#include "Async/ParallelFor.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "ShaderCompilerCore.h"
#include <atomic>

#include "ShaderCore.h"
#include "Serialization/BufferReader.h"

#include "IncludeSQLite.h"

namespace ASDTool
{


//--------------------------------------------------------------------------------------------------
// Command-line arguments
//--------------------------------------------------------------------------------------------------

struct FGenerateSODBArgs
{
	// Application identity (set from the pre-parsed AppDesc, not parsed locally).
	ASDCore::FApplicationDesc AppDesc;

	FString ShaderCodeDir;
	FString ProjectStore;
	FString ShkDir;
	FString LibraryAssignment;  // -LibraryAssignment: one group per shader library plus the default group; shaders route into every library containing them
	FString BundleDir;      // Directory of .upipelinecache files (enables graphics PSO support)
	FString OutputDir;
	FString ShaderTypeFilterStr;
	// -PartialRootSignatureMode=1|2: runtime partial programs always use the static graphics root
	// signature, so this must match the client's r.D3D12.StaticRootSignatureMode.
	ED3D12StaticRootSignatureMode PartialRootSignatureMode = ED3D12StaticRootSignatureMode::StaticRootCBVPerStage;
	bool bAllCompute     = false;  // Include all compute shaders from bytecode archives (no SHK required)
	bool bAllPartial     = false;  // -AllPartial: emit every eligible vertex, mesh and pixel partial program
	bool bSingleThreaded = false;
	bool bCleanOutput    = false;
	bool bSplitSODB      = false;
	bool bDirectWrite    = true;   // Direct SQLite write for pipeline-only groups; groups with partial programs always use the D3D12 API.
	bool bValidatePSOs   = false;  // -ValidatePSOs: compile all collected PSOs via D3D12 debug device to validate streams
	bool  bNoCompress         = false;  // -NoCompress: skip Kraken compression (local debug)
	int32 CompressChunkSizeMB = ASDCore::DefaultCompressChunkSizeMB; // -CompressChunkSize=<MB>
};

//--------------------------------------------------------------------------------------------------
// FCachedShaderEntry / FShaderCacheMap
// Populated by PreloadShaderCache. Maps every SM6 shader hash to its raw DXBC and full
// uncompressed blob so that CollectComputePSOs and CollectPipelineFileCachePSOs can resolve
// shaders without re-reading archives.
//--------------------------------------------------------------------------------------------------

struct FCachedShaderEntry
{
	EShaderFrequency Frequency = SF_NumFrequencies;
	TArray<uint8> DXBCData;    // Raw DXBC (ShaderCode view -- after SRT)
	TArray<uint8> FullBlob;    // Full uncompressed UE shader blob (for root sig extraction)
	EShaderCodeFeatures CodeFeatures = EShaderCodeFeatures::None;
	EShaderPipelineUsageFlags PipelineUsage = EShaderPipelineUsageFlags::None;

	// DXIL entry point, read from the EntryPoint optional-data record the shader compiler writes for
	// the frequencies that can back a partial program. Empty when the record is absent (older cooked
	// data); partial-program collection skips those shaders rather than assuming a name.
	FString EntryPointName;
};

using FShaderCacheMap = TMap<FShaderHash, FCachedShaderEntry>;

//--------------------------------------------------------------------------------------------------
// FGenerateSODBStats
// Accumulated across CollectComputePSOs and CollectPipelineFileCachePSOs.
// ElapsedSeconds covers total wall time and is set in GenerateSODBs().
//--------------------------------------------------------------------------------------------------

struct FGenerateSODBStats
{
	int32  ComputePSOsWritten  = 0;
	int32  ComputePSOsFailed   = 0;
	int32  PartialProgramsWritten = 0;
	int32  PartialProgramsVertexWritten = 0;	// Subset of PartialProgramsWritten.
	int32  PartialProgramsExcludePSWritten = 0;	// Subset of PartialProgramsVertexWritten.
	int32  PartialProgramsPixelWritten = 0;		// Subset of PartialProgramsWritten.
	int32  PartialProgramsMeshWritten = 0;		// Subset of PartialProgramsWritten.
	int32  PartialProgramsSkippedUnsupportedInputs = 0;
	int32  PartialProgramsFailed  = 0;
	int32  GraphicsPSOsWritten = 0;
	int32  GraphicsPSOsFailed  = 0;
	double ElapsedSeconds      = 0.0;  // Total wall time, set in GenerateSODBs()
};

//--------------------------------------------------------------------------------------------------
// Usage / arg parsing
//--------------------------------------------------------------------------------------------------

static void PrintGenerateSODBUsage()
{
	UE_LOGF(LogASDTool, Display, "GenerateSODB: generate State Object Database (.sodb) files for compute and graphics shaders");
	UE_LOGF(LogASDTool, Display, "  Extracts shader DXBC bytecode from cooked shader archives and writes");
	UE_LOGF(LogASDTool, Display, "  them into SODB files for DirectX Advanced Shader Delivery.");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required flags:");
	UE_LOGF(LogASDTool, Display, "    -ShaderCodeDir=<dir> OR -ProjectStore=<ue.projectstore>: selected shader source");
	UE_LOGF(LogASDTool, Display, "    -OutputDir=<dir>: directory where the .sodb files will be created");
	UE_LOGF(LogASDTool, Display, "    -Name=<string>: application name (e.g. MyGame)");
	UE_LOGF(LogASDTool, Display, "    -ExeFilename=<string>: application exe filename (e.g. MyGame-Win64-Test.exe)");
	UE_LOGF(LogASDTool, Display, "At least one collection source (required):");
	UE_LOGF(LogASDTool, Display, "    -AllCompute: collect all compute shaders from bytecode archives");
	UE_LOGF(LogASDTool, Display, "    -AllPartial: collect all eligible vertex, mesh and pixel partial programs");
	UE_LOGF(LogASDTool, Display, "    -BundleDir=<dir>: directory of .upipelinecache files (graphics + compute PSOs)");
	UE_LOGF(LogASDTool, Display, "Optional grouping:");
	UE_LOGF(LogASDTool, Display, "    -ShkDir=<dir>: directory of SHK files -- routes compute shaders into named groups");
	UE_LOGF(LogASDTool, Display, "    -LibraryAssignment=<file>: PCD3D SM6 ShaderLibraryAssignment-<FormatAndPlatform>.json from IoStore staging. Writes one SODB");
	UE_LOGF(LogASDTool, Display, "        per shader library plus %ls.sodb (Global and shaders in no library);", ShaderIndex::DefaultGroupName);
	UE_LOGF(LogASDTool, Display, "        shaders go into every SODB whose libraries contain them");
	UE_LOGF(LogASDTool, Display, "Optional filtering flags:");
	UE_LOGF(LogASDTool, Display, "    -ShaderType=<type1,type2,...>: only include specific shader types (e.g. FLumenCardCS,Global)");
	UE_LOGF(LogASDTool, Display, "Optional partial program flags:");
	UE_LOGF(LogASDTool, Display, "    -PartialRootSignatureMode=<1|2>: static root signature mode of the client (r.D3D12.StaticRootSignatureMode, default 2)");
	UE_LOGF(LogASDTool, Display, "Optional misc flags:");
	UE_LOGF(LogASDTool, Display, "    -OneThread: don't parallelize extraction");
	UE_LOGF(LogASDTool, Display, "    -Clean: delete existing .sodb files in the output directory before generating");
	UE_LOGF(LogASDTool, Display, "    -D3D12Write: write SODB via D3D12 API instead of direct SQLite");
	UE_LOGF(LogASDTool, Display, "    -SplitSODB: create separate SODB files per shader type (default: single file)");
	UE_LOGF(LogASDTool, Display, "    -ValidatePSOs: compile all collected PSOs via D3D12 debug device (detailed error messages)");
	UE_LOGF(LogASDTool, Display, "    -Engine=<string>: engine name override (default: derived from current engine version, e.g. UnrealEngine5.9)");
	UE_LOGF(LogASDTool, Display, "    -NoCompress: do not Kraken-compress the output SODB(s); compression is on by default and writes the compressed payload back to the .sodb file in place");
	UE_LOGF(LogASDTool, Display, "    -CompressChunkSize=<MB>: MinChunkSize forwarded to FOodleDataCompression::CompressParallel (default %d, range [%d, %d]). Bigger = better ratio + less parallelism.",
		ASDCore::DefaultCompressChunkSizeMB, ASDCore::MinCompressChunkSizeMB, ASDCore::MaxCompressChunkSizeMB);
	UE_LOGF(LogASDTool, Display, "    -Help: print this help message");
}

static bool ParseGenerateSODBArgs(FGenerateSODBArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	OutArgs.bAllCompute     = FParse::Param(CmdLine, TEXT("AllCompute"));
	OutArgs.bAllPartial     = FParse::Param(CmdLine, TEXT("AllPartial"));
	OutArgs.bSingleThreaded = FParse::Param(CmdLine, TEXT("OneThread"));
	OutArgs.bCleanOutput    = FParse::Param(CmdLine, TEXT("Clean"));
	OutArgs.bSplitSODB      = FParse::Param(CmdLine, TEXT("SplitSODB"));
	OutArgs.bDirectWrite    = !FParse::Param(CmdLine, TEXT("D3D12Write"));
	OutArgs.bValidatePSOs   = FParse::Param(CmdLine, TEXT("ValidatePSOs"));
	OutArgs.bNoCompress     = FParse::Param(CmdLine, TEXT("NoCompress"));

	FString ChunkSizeStr;
	if (FParse::Value(CmdLine, TEXT("-CompressChunkSize="), ChunkSizeStr))
	{
		const int32 ChunkSize = FCString::Atoi(*ChunkSizeStr);
		if (ChunkSize < ASDCore::MinCompressChunkSizeMB || ChunkSize > ASDCore::MaxCompressChunkSizeMB)
		{
			UE_LOGF(LogASDTool, Error, "-CompressChunkSize=%d is out of range [%d, %d] MB",
				ChunkSize, ASDCore::MinCompressChunkSizeMB, ASDCore::MaxCompressChunkSizeMB);
			return false;
		}
		OutArgs.CompressChunkSizeMB = ChunkSize;
	}

	FParse::Value(CmdLine, TEXT("-ShaderCodeDir="), OutArgs.ShaderCodeDir);
	FParse::Value(CmdLine, TEXT("-ProjectStore="), OutArgs.ProjectStore);
	FParse::Value(CmdLine, TEXT("-ShkDir="),        OutArgs.ShkDir);
	FParse::Value(CmdLine, TEXT("-LibraryAssignment="), OutArgs.LibraryAssignment);
	FParse::Value(CmdLine, TEXT("-BundleDir="),      OutArgs.BundleDir);
	FParse::Value(CmdLine, TEXT("-OutputDir="),      OutArgs.OutputDir);
	FParse::Value(CmdLine, TEXT("-ShaderType="),     OutArgs.ShaderTypeFilterStr, false);

	int32 PartialRootSignatureMode = 0;
	if (FParse::Value(CmdLine, TEXT("-PartialRootSignatureMode="), PartialRootSignatureMode))
	{
		if (PartialRootSignatureMode < 1 || PartialRootSignatureMode > 2)
		{
			UE_LOGF(LogASDTool, Error, "-PartialRootSignatureMode=%d is invalid; partial programs require a static mode (1 or 2)", PartialRootSignatureMode);
			return false;
		}
		OutArgs.PartialRootSignatureMode = static_cast<ED3D12StaticRootSignatureMode>(PartialRootSignatureMode);
	}

#if !D3D12_SUPPORTS_PARTIAL_PROGRAMS
	if (OutArgs.bAllPartial)
	{
		UE_LOGF(LogASDTool, Error, "-AllPartial: ASDTool was built without D3D12_SUPPORTS_PARTIAL_PROGRAMS (needs Agility SDK 1.620.1 or newer)");
		return false;
	}
#endif

	// At least one collection source is required -- ShkDir alone only sets up group routing
	// but does not collect anything without -AllCompute, -AllPartial or -BundleDir.
	bool bHasCollectionSource = OutArgs.bAllCompute || !OutArgs.BundleDir.IsEmpty() || OutArgs.bAllPartial;

	const bool bValidShaderSource = OutArgs.ShaderCodeDir.IsEmpty() != OutArgs.ProjectStore.IsEmpty();
	if (OutArgs.OutputDir.IsEmpty() || !bValidShaderSource || !bHasCollectionSource ||
		OutArgs.AppDesc.AppName.IsEmpty() || OutArgs.AppDesc.ExeFilename.IsEmpty())
	{
		PrintGenerateSODBUsage();
		if (OutArgs.OutputDir.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "No output directory specified.");
		}
		if (!bValidShaderSource)
		{
			UE_LOGF(LogASDTool, Error, "Specify exactly one of -ShaderCodeDir and -ProjectStore.");
		}
		if (!bHasCollectionSource)
		{
			UE_LOGF(LogASDTool, Error, "Specify at least one of: -AllCompute, -AllPartial, -BundleDir (-ShkDir alone only sets up group routing)");
		}
		if (OutArgs.AppDesc.AppName.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Missing -Name");
		}
		if (OutArgs.AppDesc.ExeFilename.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Missing -ExeFilename");
		}
		return false;
	}

	if ((OutArgs.bSplitSODB || !OutArgs.ShaderTypeFilterStr.IsEmpty()) && OutArgs.ShkDir.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "-SplitSODB and -ShaderType require -ShkDir");
		return false;
	}

	if (!OutArgs.LibraryAssignment.IsEmpty() && (!OutArgs.ShkDir.IsEmpty() || !OutArgs.BundleDir.IsEmpty()))
	{
		UE_LOGF(LogASDTool, Error, "-LibraryAssignment cannot be combined with -ShkDir or -BundleDir");
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// PrepareOutputDirectory
// With -Clean, remove .sodb outputs, stale .sodb.keys manifests, and .sodb.atomic.tmp files left
// by interrupted writes.
//--------------------------------------------------------------------------------------------------

static int32 PrepareOutputDirectory(const FGenerateSODBArgs& Args)
{
	if (Args.bCleanOutput)
	{
		// Returns false if a file could not be deleted
		auto DeleteByExtension = [&](const TCHAR* Extension, const TCHAR* Label, int32& OutCount) -> bool
		{
			bool bDeletedAll = true;
			TArray<FString> Existing;
			IFileManager::Get().FindFiles(Existing, *Args.OutputDir, Extension);
			OutCount = Existing.Num();
			for (const FString& Name : Existing)
			{
				const FString Path = Args.OutputDir / Name;
				if (!IFileManager::Get().Delete(*Path))
				{
					UE_LOGF(LogASDTool, Warning, "Failed to delete %ls: %ls", Label, *Path);
					bDeletedAll = false;
				}
			}
			return bDeletedAll;
		};

		int32 NumSODBs = 0;
		int32 NumKeys  = 0;
		int32 NumTmps  = 0;
		// Empty library groups write no SODB, so a leftover one would be taken for this run's output
		if (!DeleteByExtension(TEXT(".sodb"),          TEXT(".sodb"),              NumSODBs))
		{
			UE_LOGF(LogASDTool, Error, "-Clean could not delete every existing .sodb in '%ls'.", *Args.OutputDir);
			return 1;
		}
		DeleteByExtension(TEXT(".sodb.keys"),         TEXT(".sodb.keys"),         NumKeys);
		DeleteByExtension(TEXT(".sodb.atomic.tmp"),   TEXT(".sodb.atomic.tmp"),   NumTmps);

		if (NumSODBs > 0 || NumKeys > 0 || NumTmps > 0)
		{
			UE_LOGF(LogASDTool, Display, "Cleaned %d existing .sodb file(s), %d .sodb.keys file(s), %d stale tmp file(s).",
				NumSODBs, NumKeys, NumTmps);
		}
	}

	if (!IFileManager::Get().MakeDirectory(*Args.OutputDir, true))
	{
		UE_LOGF(LogASDTool, Error, "Cannot create directory '%ls'.", *Args.OutputDir);
		return 2;
	}

	return 0;
}

//--------------------------------------------------------------------------------------------------
// SetupGroups
// If -ShkDir is provided, loads SHK files to build named groups with their wanted compute shader
// hash sets (and optionally a shader type filter / split-by-type). Otherwise creates a single
// "default" group that will accept all compute shaders (-AllCompute) or graphics PSOs (-BundleDir).
//--------------------------------------------------------------------------------------------------

static int32 SetupGroups(
	const FGenerateSODBArgs& Args,
	TMap<FString, TUniquePtr<FSODBGroup>>& OutGroups)
{
	if (!Args.LibraryAssignment.IsEmpty())
	{
		FString FormatAndPlatform;
		TArray<ShaderIndex::FLibraryAssignment> Libraries;
		FString Error;
		if (!ShaderIndex::LoadLibraryAssignment(Args.LibraryAssignment, FormatAndPlatform, Libraries, Error))
		{
			UE_LOGF(LogASDTool, Error, "-LibraryAssignment: %ls", *Error);
			return 5;
		}
		// Same filter as PreloadShaderCache: hashes of another format would match nothing and all land in the default group
		if (!FormatAndPlatform.Contains(TEXT("SM6")) || !FormatAndPlatform.Contains(TEXT("PCD3D")))
		{
			UE_LOGF(LogASDTool, Error, "-LibraryAssignment: format '%ls' is not a PCD3D SM6 format", *FormatAndPlatform);
			return 5;
		}

		TMap<FString, TSet<FShaderHash>> LibraryGroups;
		ShaderIndex::BuildLibraryGroups(Libraries, LibraryGroups);
		int32 NumInDefault = 0;
		for (const ShaderIndex::FLibraryAssignment& Library : Libraries)
		{
			NumInDefault += ShaderIndex::IsDefaultGroupLibrary(Library) ? 1 : 0;
		}
		for (TPair<FString, TSet<FShaderHash>>& Pair : LibraryGroups)
		{
			TUniquePtr<FSODBGroup>& Group = OutGroups.Add(Pair.Key, MakeUnique<FSODBGroup>());
			Group->Name = Pair.Key;
			Group->WantedHashes = MoveTemp(Pair.Value);
		}

		UE_LOGF(LogASDTool, Display, "Set up %d library group(s) plus '%ls' (%d libraries in it) from %ls (%ls)",
			Libraries.Num() - NumInDefault, ShaderIndex::DefaultGroupName, NumInDefault, *Args.LibraryAssignment, *FormatAndPlatform);
	}
	else if (!Args.ShkDir.IsEmpty())
	{
		// Parse shader type filter
		TSet<FString> ShaderTypeFilter;
		bool bFilterGlobals = false;
		if (!Args.ShaderTypeFilterStr.IsEmpty())
		{
			TArray<FString> TypeParts;
			Args.ShaderTypeFilterStr.ParseIntoArray(TypeParts, TEXT(","));
			for (const FString& Part : TypeParts)
			{
				FString Trimmed = Part.TrimStartAndEnd();
				if (Trimmed.Equals(TEXT("Global"), ESearchCase::IgnoreCase))
				{
					bFilterGlobals = true;
				}
				else
				{
					ShaderTypeFilter.Add(Trimmed);
				}
			}
			UE_LOGF(LogASDTool, Display, "Shader type filter: %ls (globals: %ls)", *Args.ShaderTypeFilterStr, bFilterGlobals ? TEXT("yes") : TEXT("no"));
		}
		bool bHasShaderTypeFilter = !ShaderTypeFilter.IsEmpty() || bFilterGlobals;

		// Auto-enable SplitSODB when ShaderType filter is specified - otherwise filtered types
		// all end up in a single "default.sodb" which defeats the purpose of the filter.
		bool bSplitSODB = Args.bSplitSODB || bHasShaderTypeFilter;

		static const FName NAME_SF_Compute(TEXT("SF_Compute"));

		TArray<FString> AllShkFiles;
		IFileManager::Get().FindFiles(AllShkFiles, *Args.ShkDir, TEXT(".shk"));

		for (const FString& File : AllShkFiles)
		{
			if (!File.Contains(TEXT("SM6")) || !File.Contains(TEXT("PCD3D")))
			{
				continue;
			}

			const FString ShkFilePath = Args.ShkDir / File;
			bool bIsGlobal = File.Contains(TEXT("Global"));

			TArray<FStableShaderKeyAndValue> Entries;
			if (!UE::PipelineCacheUtilities::LoadStableKeysFile(ShkFilePath, Entries))
			{
				UE_LOGF(LogASDTool, Warning, "Failed to load SHK '%ls'.", *ShkFilePath);
				continue;
			}

			for (const FStableShaderKeyAndValue& Entry : Entries)
			{
				if (Entry.TargetFrequency != NAME_SF_Compute)
				{
					continue;
				}

				// Apply shader type filter
				if (bHasShaderTypeFilter)
				{
					if (bIsGlobal)
					{
						if (!bFilterGlobals)
						{
							continue;
						}
					}
					else
					{
						if (!ShaderTypeFilter.Contains(Entry.ShaderType.ToString()))
						{
							continue;
						}
					}
				}

				FString GroupName = bSplitSODB
					? (bIsGlobal ? TEXT("Global") : Entry.ShaderType.ToString())
					: ShaderIndex::DefaultGroupName;

				TUniquePtr<FSODBGroup>& Group = OutGroups.FindOrAdd(GroupName);
				if (!Group.IsValid())
				{
					Group = MakeUnique<FSODBGroup>();
					Group->Name = GroupName;
				}

				Group->WantedHashes.Add(Entry.OutputHash);
			}
		}

		if (OutGroups.IsEmpty())
		{
			// SHK dir was specified but yielded no compute entries. -AllCompute and -AllPartial
			// still collect without SHK routing, so fall back to a single "default" group
			// (mirrors the -ShkDir-not-specified path below).
			if (Args.bAllCompute || Args.bAllPartial)
			{
				UE_LOGF(LogASDTool, Warning, "No SM6 compute shader entries found in SHK files; falling back to a single \"default\" group for -AllCompute/-AllPartial.");
				TUniquePtr<FSODBGroup>& DefaultGroup = OutGroups.FindOrAdd(ShaderIndex::DefaultGroupName);
				DefaultGroup = MakeUnique<FSODBGroup>();
				DefaultGroup->Name = ShaderIndex::DefaultGroupName;
				return 0;
			}

			UE_LOGF(LogASDTool, Error, "No SM6 compute shader entries found in SHK files.");
			return 5;
		}

		int32 TotalWanted = 0;
		for (auto& Pair : OutGroups)
		{
			TotalWanted += Pair.Value->WantedHashes.Num();
		}
		UE_LOGF(LogASDTool, Display, "Set up %d SODB group(s), %d wanted compute shaders", OutGroups.Num(), TotalWanted);
	}
	else
	{
		// No SHK data -- create a single "default" group that accepts all compute shaders
		// (used by -AllCompute) and/or all graphics PSOs (used by -BundleDir).
		TUniquePtr<FSODBGroup>& DefaultGroup = OutGroups.FindOrAdd(ShaderIndex::DefaultGroupName);
		if (!DefaultGroup.IsValid())
		{
			DefaultGroup = MakeUnique<FSODBGroup>();
			DefaultGroup->Name = ShaderIndex::DefaultGroupName;
		}
	}

	return 0;
}

//--------------------------------------------------------------------------------------------------
// PreloadShaderCache
// Each ordinary file or selected Zen Stage view supplies the same resident metadata and prepared
// stored code. Visit sources in reverse order so the last source wins without reading shaders
// that it already supplied. No worker initiates source I/O.
//--------------------------------------------------------------------------------------------------

static bool PreloadShaderCache(
	const FGenerateSODBArgs& Args,
	const TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>>* ZenInputs,
	FShaderCacheMap& OutCache)
{
	const uint64 StartCycles = FPlatformTime::Cycles64();
	FCriticalSection CacheLock;
	TAtomic<int32> TotalCached{0};
	int32 ViewsProcessed = 0;

	auto ProcessInput = [&](const FString& SourceName, IShaderLibraryInput& Input) -> bool
	{
		const FSerializedShaderArchive& Metadata = Input.GetMetadata();
		const TConstArrayView<FShaderHash> Hashes = Metadata.GetShaderHashes();
		const TConstArrayView<FShaderCodeEntry> Entries = Metadata.GetShaderEntries();
		if (Hashes.Num() != Entries.Num())
		{
			UE_LOGF(LogASDTool, Error, "Invalid shader metadata for %ls", *SourceName);
			return false;
		}

		// Keep the last source's bytecode while unioning pipeline usage from every archive.
		TArray<int32> SelectedIndices;
		SelectedIndices.Reserve(Hashes.Num());
		for (int32 Index = 0; Index < Hashes.Num(); ++Index)
		{
			SelectedIndices.Add(Index);
		}
		Algo::Sort(SelectedIndices, [Hashes](int32 A, int32 B)
		{
			return Hashes[A] < Hashes[B];
		});
		SelectedIndices.SetNum(Algo::UniqueBy(SelectedIndices, [Hashes](int32 Index) -> const FShaderHash&
		{
			return Hashes[Index];
		}), EAllowShrinking::No);
		SelectedIndices.RemoveAll([&](int32 Index)
		{
			FCachedShaderEntry* ExistingEntry = OutCache.Find(Hashes[Index]);
			if (ExistingEntry == nullptr)
			{
				return false;
			}
			EnumAddFlags(ExistingEntry->PipelineUsage, Entries[Index].GetPipelineUsage());
			return true;
		});
		if (SelectedIndices.IsEmpty())
		{
			++ViewsProcessed;
			return true;
		}

		TArray<FSharedBuffer> StoredCode;
		FString Error;
		if (!Input.ReadShaderCode(SelectedIndices, StoredCode, Error))
		{
			UE_LOGF(LogASDTool, Error, "Cannot read shader code from %ls: %ls", *SourceName, *Error);
			return false;
		}
		if (StoredCode.Num() != SelectedIndices.Num())
		{
			UE_LOGF(LogASDTool, Error, "Incomplete shader code from %ls", *SourceName);
			return false;
		}

		std::atomic<bool> bValid{true};
		ParallelFor(SelectedIndices.Num(), [&](int32 JobIndex)
		{
			const FShaderCodeEntry& Entry = Entries[SelectedIndices[JobIndex]];
			FSharedBuffer& Stored = StoredCode[JobIndex];
			if (Stored.GetSize() != Entry.Size)
			{
				UE_LOGF(LogASDTool, Error, "Shader code size mismatch in %ls", *SourceName);
				bValid.store(false, std::memory_order_relaxed);
				return;
			}
			FCachedShaderEntry Cached;
			Cached.Frequency = Entry.GetFrequency();
			Cached.PipelineUsage = Entry.GetPipelineUsage();
			TArrayView64<const uint8> ShaderCode, SRTData;
			DecompressAndExtract(Entry, static_cast<const uint8*>(Stored.GetData()),
				Cached.FullBlob, ShaderCode, SRTData);
			Stored = FSharedBuffer(); // Release selected code as each CPU job finishes.
			if (ShaderCode.GetData() == nullptr)
			{
				UE_LOGF(LogASDTool, Error, "Malformed SRT in %ls", *SourceName);
				bValid.store(false, std::memory_order_relaxed);
				return;
			}
			Cached.DXBCData.Append(ShaderCode.GetData(), static_cast<int32>(ShaderCode.Num()));
			FShaderCodeReader CodeReader(Cached.FullBlob);
			if (const FShaderCodeFeatures* Features = CodeReader.FindOptionalData<FShaderCodeFeatures>())
			{
				Cached.CodeFeatures = Features->CodeFeatures;
			}
			int32 NameSize = 0;
			const uint8* NameData = CodeReader.FindOptionalDataAndSize(EShaderOptionalDataKey::EntryPoint, NameSize);
			if (NameData && NameSize > 0)
			{
				FBufferReader NameReader((void*)NameData, NameSize, false);
				NameReader << Cached.EntryPointName;
			}
			{
				FScopeLock Lock(&CacheLock);
				OutCache.Emplace(Hashes[SelectedIndices[JobIndex]], MoveTemp(Cached));
			}
			++TotalCached;
		}, Args.bSingleThreaded);
		++ViewsProcessed;
		return bValid.load(std::memory_order_relaxed);
	};

	if (ZenInputs)
	{
		for (int32 SourceIndex = ZenInputs->Num() - 1; SourceIndex >= 0; --SourceIndex)
		{
			const auto& Pair = (*ZenInputs)[SourceIndex];
			if (Pair.Key.Contains(TEXT("SM6")) && Pair.Key.Contains(TEXT("PCD3D")))
			{
				if (!ProcessInput(Pair.Key, *Pair.Value))
				{
					return false;
				}
			}
		}
	}
	else
	{
		TArray<FString> AllFiles;
		IFileManager::Get().FindFiles(AllFiles, *Args.ShaderCodeDir, TEXT(".ushaderbytecode"));
		for (int32 SourceIndex = AllFiles.Num() - 1; SourceIndex >= 0; --SourceIndex)
		{
			const FString& File = AllFiles[SourceIndex];
			if (File.Contains(TEXT("SM6")) && File.Contains(TEXT("PCD3D")))
			{
				const FString FilePath = Args.ShaderCodeDir / File;
				FString Error;
				TUniquePtr<IShaderLibraryInput> Input = OpenOrdinaryShaderLibraryInputWhole(FilePath, Error);
				if (!Input)
				{
					UE_LOGF(LogASDTool, Error, "Cannot open shader archive %ls: %ls", *FilePath, *Error);
					return false;
				}
				if (!ProcessInput(FilePath, *Input))
				{
					return false;
				}
			}
		}
	}

	const double Seconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
	UE_LOGF(LogASDTool, Display, "  Cached %d shaders from %d SM6 sources (%.2f s)",
		(int32)TotalCached, ViewsProcessed, Seconds);
	return true;
}

//--------------------------------------------------------------------------------------------------
// SelectTargetGroups
// Picks the groups that receive the entries built from one source shader. With -LibraryAssignment
// that is every group containing the shader (libraries may overlap), else FallbackGroup (the default group).
// The default group also wants the Global library's shaders, so it is matched like any other group.
// Otherwise it is the first group wanting the shader, else FallbackGroup when one is given.
//--------------------------------------------------------------------------------------------------

using FTargetGroups = TArray<FSODBGroup*, TInlineAllocator<4>>;

// -LibraryAssignment writes one SODB per library and routes each shader into every library containing it
static bool HasLibraryGroups(const FGenerateSODBArgs& Args)
{
	return !Args.LibraryAssignment.IsEmpty();
}

static void SelectTargetGroups(
	const FGenerateSODBArgs& Args,
	const FShaderHash& SourceHash,
	TConstArrayView<FSODBGroup*> GroupPtrs,
	FSODBGroup* FallbackGroup,
	FTargetGroups& OutTargets)
{
	const bool bAllMatches = HasLibraryGroups(Args);
	OutTargets.Reset();
	for (FSODBGroup* Group : GroupPtrs)
	{
		if ((Group != FallbackGroup || bAllMatches) && Group->Contains(SourceHash))
		{
			OutTargets.Add(Group);
			if (!bAllMatches)
			{
				break;
			}
		}
	}
	if (OutTargets.IsEmpty() && FallbackGroup)
	{
		OutTargets.Add(FallbackGroup);
	}
}

static FSODBGroup* FindGroup(const TMap<FString, TUniquePtr<FSODBGroup>>& Groups, const TCHAR* Name)
{
	const TUniquePtr<FSODBGroup>* Group = Groups.Find(Name);
	return Group ? Group->Get() : nullptr;
}

//--------------------------------------------------------------------------------------------------
// CollectComputePSOs
// Iterates the pre-loaded shader cache and routes each SM6 compute shader into the correct SODB
// group. Groups with a wanted hash set (from -ShkDir) match by hash. With -AllCompute (no SHK)
// all compute shaders go into the single "default" group.
//--------------------------------------------------------------------------------------------------

static int32 CollectComputePSOs(
	const FGenerateSODBArgs& Args,
	const FShaderCacheMap& ShaderCache,
	TMap<FString, TUniquePtr<FSODBGroup>>& Groups,
	FGenerateSODBStats& OutStats)
{
	if (ShaderCache.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "Shader cache is empty -- nothing to collect compute PSOs from.");
		return 4;
	}

	// Collect group pointers for fast iteration
	TArray<FSODBGroup*> GroupPtrs;
	for (auto& Pair : Groups)
	{
		GroupPtrs.Add(Pair.Value.Get());
	}

	// Unmatched shaders go to the "default" group with -LibraryAssignment, and otherwise when one exists:
	// SetupGroups creates it either when -ShkDir is not specified, or when -ShkDir yielded no entries and
	// -AllCompute is on. Named SHK groups have no "default", so unmatched shaders are skipped.
	FSODBGroup* FallbackGroup = (HasLibraryGroups(Args) || Args.bAllCompute)
		? FindGroup(Groups, ShaderIndex::DefaultGroupName)
		: nullptr;
	FTargetGroups Targets;
	uint64 StartCycles = FPlatformTime::Cycles64();

	for (auto& CachePair : ShaderCache)
	{
		const FShaderHash&        Hash   = CachePair.Key;
		const FCachedShaderEntry& Cached = CachePair.Value;

		if (Cached.Frequency != SF_Compute)
		{
			continue;
		}

		// Verify DXBC container magic
		uint32 DXBCMagic = 0;
		if (Cached.DXBCData.Num() >= 4)
		{
			FMemory::Memcpy(&DXBCMagic, Cached.DXBCData.GetData(), sizeof(uint32));
		}
		constexpr uint32 DXBCFourCC = 'CBXD'; // 'DXBC' reversed; MSVC 4-char literal = 0x43425844 (Windows-only code)
		if (Cached.DXBCData.Num() < 4 || DXBCMagic != DXBCFourCC)
		{
			++OutStats.ComputePSOsFailed;
			continue;
		}

		// Build root signature from the full shader blob
		TRefCountPtr<ID3DBlob> RootSigBlob;
		{
			TConstArrayView<uint8> FullBlob(Cached.FullBlob.GetData(), Cached.FullBlob.Num());
			int32 NativeBytecodeOffset = 0;
			if (!BuildComputeShaderRootSignature(FullBlob, D3D12_RESOURCE_BINDING_TIER_3, RootSigBlob, NativeBytecodeOffset))
			{
				UE_LOGF(LogASDTool, Warning, "Failed to build root signature for compute shader %ls", *Hash.ToString());
				++OutStats.ComputePSOsFailed;
				continue;
			}
		}

		// Each target gets its own entry: the stream holds pointers into the entry's own StageDXBC,
		// so a copied entry would point at the original's buffers.
		SelectTargetGroups(Args, Hash, GroupPtrs, FallbackGroup, Targets);
		bool bWritten = false;
		for (FSODBGroup* Target : Targets)
		{
			FSODBEntry Entry(Hash);
			Entry.StageDXBC[SF_Compute] = Cached.DXBCData;
			BuildComputeEntryStream(Entry, RootSigBlob);
			bWritten |= Target->AddEntry(MoveTemp(Entry));
		}
		if (bWritten)
		{
			++OutStats.ComputePSOsWritten;
		}
	}

	UE_LOGF(LogASDTool, Display, "  Compute PSOs: %d written, %d failed (%.2f s)",
		OutStats.ComputePSOsWritten, OutStats.ComputePSOsFailed,
		FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles));

	return 0;
}

//--------------------------------------------------------------------------------------------------
// LookupShaderDXBC
// Look up a shader hash in the pre-loaded cache and return its DXBC + full UE blob.
// Returns false if the hash is zero, not found, or has invalid DXBC magic.
//--------------------------------------------------------------------------------------------------

static bool LookupShaderDXBC(
	const FShaderCacheMap& ShaderCache,
	const FShaderHash& Hash,
	TArray<uint8>& OutDXBC,
	TArray<uint8>& OutFullBlob)
{
	if (Hash.IsZero())
	{
		return false;
	}
	const FCachedShaderEntry* Entry = ShaderCache.Find(Hash);
	if (!Entry || Entry->DXBCData.IsEmpty())
	{
		UE_LOGF(LogASDTool, Verbose, "  Shader not found in cache: %ls", *Hash.ToString());
		return false;
	}
	uint32 EntryDXBCMagic = 0;
	if (Entry->DXBCData.Num() >= 4)
	{
		FMemory::Memcpy(&EntryDXBCMagic, Entry->DXBCData.GetData(), sizeof(uint32));
	}
	// 0x43425844 == 'DXBC' FourCC (little-endian)
	if (Entry->DXBCData.Num() >= 4 && EntryDXBCMagic != 0x43425844)
	{
		UE_LOGF(LogASDTool, Warning, "  Shader has invalid DXBC magic: %ls", *Hash.ToString());
		return false;
	}
	OutDXBC     = Entry->DXBCData;
	OutFullBlob = Entry->FullBlob;
	return true;
}

//--------------------------------------------------------------------------------------------------
// ProcessGraphicsPSO
// Resolves per-stage DXBC from the shader cache, translates the graphics descriptor to D3D12 state,
// builds the root signature and pipeline state stream, and stores the result in the group.
// Returns: 1 = stored, 0 = duplicate, -1 = failed.
//--------------------------------------------------------------------------------------------------

static int32 ProcessGraphicsPSO(
	const FPipelineCacheFileFormatPSO& PSO,
	const FShaderCacheMap& ShaderCache,
	FSODBGroup* Group)
{
	const FPipelineCacheFileFormatPSO::GraphicsDescriptor& GD = PSO.GraphicsDesc;

	// Hash the full PSO descriptor for the entry key.
	const uint32 PSOHash32 = GetTypeHash(PSO);
	const FShaderHash PSOKeyHash = FXxHash64::HashBuffer(&PSOHash32, sizeof(PSOHash32));

	FSODBEntry Entry(PSOKeyHash);

	// Resolve per-stage DXBC straight into the entry. StageBlob (full UE blob) stays local --
	// it is only needed for root-sig extraction and is not stored on the entry.
	TArray<uint8> StageBlob[SF_NumGraphicsFrequencies];
	const bool bHasVS                    = LookupShaderDXBC(ShaderCache, GD.VertexShader,        Entry.StageDXBC[SF_Vertex],        StageBlob[SF_Vertex]);
	[[maybe_unused]] const bool bHasPS   = LookupShaderDXBC(ShaderCache, GD.FragmentShader,      Entry.StageDXBC[SF_Pixel],         StageBlob[SF_Pixel]);
	[[maybe_unused]] const bool bHasGS   = LookupShaderDXBC(ShaderCache, GD.GeometryShader,      Entry.StageDXBC[SF_Geometry],      StageBlob[SF_Geometry]);
	const bool bHasMS                    = LookupShaderDXBC(ShaderCache, GD.MeshShader,          Entry.StageDXBC[SF_Mesh],          StageBlob[SF_Mesh]);
	[[maybe_unused]] const bool bHasAS   = LookupShaderDXBC(ShaderCache, GD.AmplificationShader, Entry.StageDXBC[SF_Amplification], StageBlob[SF_Amplification]);

	if (!bHasVS && !bHasMS)
	{
		return -1; // failed
	}

	// Translate RHI state directly into the entry.
	if (!TranslateGraphicsDescToD3D12(GD, Entry.GraphicsState, Entry.InputElements))
	{
		UE_LOGF(LogASDTool, Warning, "  Failed to translate graphics PSO state (key=%ls)", *PSOKeyHash.ToString());
		return -1;
	}

	// Build root signature (uses StageBlob, not StageDXBC).
	TRefCountPtr<ID3DBlob> RootSigBlob;
	if (!BuildGraphicsShaderRootSignature(StageBlob, D3D12_RESOURCE_BINDING_TIER_3, !Entry.InputElements.IsEmpty(), ED3D12StaticRootSignatureMode::Dynamic, RootSigBlob))
	{
		UE_LOGF(LogASDTool, Warning, "  Root sig build failed for graphics PSO (key=%ls)", *PSOKeyHash.ToString());
		return -1;
	}

	if (!BuildGraphicsEntryStream(Entry, RootSigBlob.GetReference()))
	{
		UE_LOGF(LogASDTool, Warning, "  Failed to build pipeline state stream for graphics PSO (key=%ls)", *PSOKeyHash.ToString());
		return -1;
	}

	return Group->AddEntry(MoveTemp(Entry)) ? 1 : 0;
}

//--------------------------------------------------------------------------------------------------
// CollectPipelineFileCachePSOs
// Loads each .upipelinecache file from -BundleDir and processes all PSO types:
//   - Graphics: resolves per-stage shader hashes from the cache map, builds a merged root
//     signature across all active stages, and stores a graphics FSODBEntry.
//   - Compute: if compute collection is active (-AllCompute or -ShkDir), warns if a compute PSO
//     from the cache was not already collected. Otherwise collects it directly from the cache map.
//   - RayTracing: ignored for now (no RT SODB support yet).
// All PSO types go into the "default" group; per-type grouping for graphics is deferred.
//--------------------------------------------------------------------------------------------------

static int32 CollectPipelineFileCachePSOs(
	const FGenerateSODBArgs& Args,
	const FShaderCacheMap& ShaderCache,
	TMap<FString, TUniquePtr<FSODBGroup>>& Groups,
	FGenerateSODBStats& OutStats)
{
	// Initialize GPixelFormats platform format fields so that TranslateGraphicsDescToD3D12
	// can correctly map EPixelFormat -> DXGI format for RT formats and DSV format.
	// bUseD24=false matches r.D3D12.Depth24Bit default (PF_DepthStencil -> D32_FLOAT_S8X24).
	InitializeD3D12PixelFormats(/*bUseD24=*/false);

	TArray<FString> CacheFiles;
	IFileManager::Get().FindFiles(CacheFiles, *Args.BundleDir, TEXT(".upipelinecache"));

	if (CacheFiles.IsEmpty())
	{
		UE_LOGF(LogASDTool, Warning, "No .upipelinecache files found in '%ls'", *Args.BundleDir);
		return 0;
	}

	TUniquePtr<FSODBGroup>& DefaultGroup = Groups.FindOrAdd(ShaderIndex::DefaultGroupName);
	if (!DefaultGroup.IsValid())
	{
		DefaultGroup = MakeUnique<FSODBGroup>();
		DefaultGroup->Name = ShaderIndex::DefaultGroupName;
	}
	FSODBGroup* Group = DefaultGroup.Get();

	// Whether compute PSOs are already being collected via CollectComputePSOs.
	// ShkDir only sets up group routing -- AllCompute is the actual compute collection signal.
	const bool bComputeAlreadyCollected = Args.bAllCompute;

	uint64 StartCycles = FPlatformTime::Cycles64();
	int32 TotalGraphicsProcessed = 0;
	int32 GraphicsWritten      = 0;
	int32 GraphicsFailed       = 0;
	int32 GraphicsDuplicates   = 0;
	int32 ComputeVerified      = 0;
	int32 ComputeMissing       = 0;
	int32 ComputeDirectWritten = 0;
	int32 ComputeDirectFailed  = 0;

	for (const FString& File : CacheFiles)
	{
		const FString CachePath = Args.BundleDir / File;

		TSet<FPipelineCacheFileFormatPSO> PSOs;
		if (!FPipelineFileCacheManager::LoadPipelineFileCacheInto(CachePath, PSOs))
		{
			UE_LOGF(LogASDTool, Warning, "Failed to load pipeline cache '%ls'", *File);
			continue;
		}

		for (const FPipelineCacheFileFormatPSO& PSO : PSOs)
		{
			switch (PSO.Type)
			{
				case FPipelineCacheFileFormatPSO::DescriptorType::Graphics:
				{
					++TotalGraphicsProcessed;
					const int32 Result = ProcessGraphicsPSO(PSO, ShaderCache, Group);
					if (Result > 0)
					{
						++GraphicsWritten;
					}
					else if (Result < 0)
					{
						++GraphicsFailed;
					}
					else
					{
						++GraphicsDuplicates;
					}
					break;
				}

				case FPipelineCacheFileFormatPSO::DescriptorType::Compute:
				{
					const FShaderHash& ComputeHash = PSO.ComputeDesc.ComputeShader;
					if (ComputeHash.IsZero())
					{
						break;
					}

					if (bComputeAlreadyCollected)
					{
						// Compute PSOs should already have been collected by CollectComputePSOs.
						// Track verified vs missing so coverage gaps are visible in the summary.
						if (Group->WrittenHashes.Contains(ComputeHash))
						{
							++ComputeVerified;
						}
						else
						{
							++ComputeMissing;
							UE_LOGF(LogASDTool, Verbose, "  Bundle compute PSO not in Step 4a: %ls", *ComputeHash.ToString());
						}
					}
					else
					{
						// Compute collection not active -- collect this PSO directly from the cache map.
						FSODBEntry Entry(ComputeHash);

						TArray<uint8> FullBlob;
						if (LookupShaderDXBC(ShaderCache, ComputeHash, Entry.StageDXBC[SF_Compute], FullBlob))
						{
							TRefCountPtr<ID3DBlob> RootSigBlob;
							TConstArrayView<uint8> BlobView(FullBlob.GetData(), FullBlob.Num());
							int32 NativeBytecodeOffset = 0;
							if (BuildComputeShaderRootSignature(BlobView, D3D12_RESOURCE_BINDING_TIER_3, RootSigBlob, NativeBytecodeOffset))
							{
								BuildComputeEntryStream(Entry, RootSigBlob.GetReference());
								if (Group->AddEntry(MoveTemp(Entry)))
								{
									++ComputeDirectWritten;
								}
							}
							else
							{
								UE_LOGF(LogASDTool, Warning, "  Bundle compute root sig failed: %ls", *ComputeHash.ToString());
								++ComputeDirectFailed;
							}
						}
					}
					break;
				}

				case FPipelineCacheFileFormatPSO::DescriptorType::RayTracing:
				{
					break;
				}
			}
		}
	}

	// Update total stats
	OutStats.GraphicsPSOsWritten += GraphicsWritten;
	OutStats.GraphicsPSOsFailed += GraphicsFailed;
	OutStats.ComputePSOsWritten += ComputeDirectWritten;
	OutStats.ComputePSOsFailed += ComputeDirectFailed;

	double BundleSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
	int32 TotalBundleCompute = ComputeVerified + ComputeMissing + ComputeDirectWritten + ComputeDirectFailed;
	UE_LOGF(LogASDTool, Display, "  Bundle PSOs (%.2f s):", BundleSeconds);
	UE_LOGF(LogASDTool, Display, "    Graphics:  %d processed  ->  %d written, %d duplicates, %d failed",
		TotalGraphicsProcessed, GraphicsWritten, GraphicsDuplicates, GraphicsFailed);
	if (TotalBundleCompute > 0)
	{
		if (bComputeAlreadyCollected)
		{
			UE_LOGF(LogASDTool, Display, "    Compute:   %d processed  ->  %d already collected, %d missing from ComputeCollection step",
				TotalBundleCompute, ComputeVerified, ComputeMissing);
		}
		else
		{
			UE_LOGF(LogASDTool, Display, "    Compute:   %d processed  ->  %d written directly, %d failed",
				TotalBundleCompute, ComputeDirectWritten, ComputeDirectFailed);
		}
	}

	return 0;
}

//--------------------------------------------------------------------------------------------------
// CollectPartialPrograms
// Collects partial programs for each eligible vertex, mesh and pixel shader in the cache into the
// default group, including usage-selected variants. Candidates are sorted by hash for deterministic output.
// With -LibraryAssignment, each partial goes into every library group containing the source shader;
// shaders in no library go to the default group.
// The DXIL entry point (ExportToRename) comes from the EntryPoint optional-data record; shaders
// lacking it are skipped, since a guessed name yields a state object that fails deep inside the
// compiler with no useful diagnostic.
//--------------------------------------------------------------------------------------------------

static int32 CollectPartialPrograms(
	const FGenerateSODBArgs& Args,
	const FShaderCacheMap& ShaderCache,
	TMap<FString, TUniquePtr<FSODBGroup>>& Groups,
	FGenerateSODBStats& OutStats)
{
	const ED3D12StaticRootSignatureMode RootSignatureMode = Args.PartialRootSignatureMode;
	TArray<FSODBGroup*> GroupPtrs;
	FSODBGroup* FallbackGroup = nullptr;
	if (HasLibraryGroups(Args))
	{
		for (TPair<FString, TUniquePtr<FSODBGroup>>& Pair : Groups)
		{
			GroupPtrs.Add(Pair.Value.Get());
		}
		FallbackGroup = FindGroup(Groups, ShaderIndex::DefaultGroupName);
	}
	else
	{
		TUniquePtr<FSODBGroup>& DefaultGroup = Groups.FindOrAdd(ShaderIndex::DefaultGroupName);
		if (!DefaultGroup.IsValid())
		{
			DefaultGroup = MakeUnique<FSODBGroup>();
			DefaultGroup->Name = ShaderIndex::DefaultGroupName;
		}
		FallbackGroup = DefaultGroup.Get();
	}
	FTargetGroups Targets;

	// Salt the shader hash with the partial type and variant so entries cannot collide on the 8-byte
	// group key, even when derived from the same shader (for example VS and VS ExcludePS).
	auto MakePartialKeyHash = [](const FShaderHash& Hash, ESODBPartialProgramType PartialType, EShaderPipelineUsageFlags Variant) -> FShaderHash
	{
		const uint64 KeySource[3] = { Hash.Hash, static_cast<uint64>(PartialType), static_cast<uint64>(Variant) };
		return FXxHash64::HashBuffer(KeySource, sizeof(KeySource));
	};

	auto AddPartialEntry = [&](FSODBGroup* Group, const FShaderHash& Hash, const FCachedShaderEntry& Cached, ESODBPartialProgramType PartialType, EShaderPipelineUsageFlags Variant) -> bool
	{
		const EShaderFrequency Frequency = GetPartialProgramFrequency(PartialType);
		check(IsValidPartialProgramVariant(Frequency, Variant));

		FSODBEntry Entry(MakePartialKeyHash(Hash, PartialType, Variant));

		Entry.EntryType             = ESODBEntryType::Partial;
		Entry.PartialProgramType    = PartialType;
		Entry.PartialProgramVariant = Variant;
		// The program name is part of the state-object description the PSDB matches, so derive it
		// from the DXIL exactly like the runtime collection does.
		const uint64 NameHash = GetPartialProgramNameHash(Cached.DXBCData.GetData(), Cached.DXBCData.Num());
		if (NameHash == 0)
		{
			UE_LOGF(LogASDTool, Error, "  Partial: %ls shader %ls has no DXBC checksum to name it",
				GetPartialProgramTypeName(PartialType), *Hash.ToString());
			return false;
		}
		wchar_t ProgramName[32];
		BuildPartialProgramName(ProgramName, NameHash, Variant);

		Entry.PartialExportName  = Cached.EntryPointName;
		Entry.PartialProgramName = ProgramName;
		Entry.StageDXBC[Frequency] = Cached.DXBCData;

		// The runtime picks the static graphics root signature per shader (with root constants when
		// the shader uses them); passing only this shader's blob applies the same rule, so the stored
		// programs match what the client looks up in the PSDB.
		TArray<uint8> StageBlob[SF_NumGraphicsFrequencies];
		StageBlob[Frequency] = Cached.FullBlob;
		TRefCountPtr<ID3DBlob> RootSigBlob;
		if (!BuildGraphicsShaderRootSignature(StageBlob, D3D12_RESOURCE_BINDING_TIER_3, /*bHasInputLayout=*/true, RootSignatureMode, RootSigBlob))
		{
			UE_LOGF(LogASDTool, Error, "  Partial: root signature build failed for %ls shader %ls",
				GetPartialProgramTypeName(PartialType), *Hash.ToString());
			return false;
		}
		Entry.RootSigBlob = RootSigBlob;

		return Group->AddEntry(MoveTemp(Entry));
	};

	TArray<FShaderHash> CandidateHashes;
	CandidateHashes.Reserve(ShaderCache.Num());
	int32 MissingEntryPointCount = 0;
	int32 UnsupportedPixelSemanticCount = 0;
	for (const TPair<FShaderHash, FCachedShaderEntry>& Pair : ShaderCache)
	{
		const FCachedShaderEntry& Cached = Pair.Value;
		const bool bIsPartialFrequency = Cached.Frequency == SF_Vertex || Cached.Frequency == SF_Pixel
			|| (D3D12_PARTIAL_PROGRAMS_SUPPORT_MESH_SHADERS && Cached.Frequency == SF_Mesh);
		if (!bIsPartialFrequency || Cached.DXBCData.IsEmpty() || Cached.FullBlob.IsEmpty())
		{
			continue;
		}
		if (Cached.Frequency == SF_Pixel && EnumHasAnyFlags(Cached.CodeFeatures, FShaderCodeFeatures::PartialProgramUnsupportedInputSemantics))
		{
			++UnsupportedPixelSemanticCount;
			continue;
		}
		if (Cached.EntryPointName.IsEmpty())
		{
			++MissingEntryPointCount;
			continue;
		}
		CandidateHashes.Add(Pair.Key);
	}
	CandidateHashes.Sort([](const FShaderHash& A, const FShaderHash& B) { return A.Hash < B.Hash; });

	for (const FShaderHash& Hash : CandidateHashes)
	{
		const FCachedShaderEntry& Cached = ShaderCache.FindChecked(Hash);
		ESODBPartialProgramType PartialType = ESODBPartialProgramType::Vertex;
		if (Cached.Frequency == SF_Pixel)
		{
			PartialType = ESODBPartialProgramType::Pixel;
		}
		else if (Cached.Frequency == SF_Mesh)
		{
			PartialType = ESODBPartialProgramType::Mesh;
		}
		SelectTargetGroups(Args, Hash, GroupPtrs, FallbackGroup, Targets);
		// Match the variants created at runtime for this shader's pipeline usages.
		ForEachPartialProgramVariant(Cached.Frequency, Cached.PipelineUsage, [&](EShaderPipelineUsageFlags Variant)
		{
			bool bWritten = false;
			for (FSODBGroup* Target : Targets)
			{
				bWritten |= AddPartialEntry(Target, Hash, Cached, PartialType, Variant);
			}
			if (bWritten)
			{
				++OutStats.PartialProgramsWritten;
				switch (PartialType)
				{
				case ESODBPartialProgramType::Vertex:
					++OutStats.PartialProgramsVertexWritten;
					if (EnumHasAnyFlags(Variant, EShaderPipelineUsageFlags::SupportsNullPixelShader))
					{
						++OutStats.PartialProgramsExcludePSWritten;
					}
					break;
				case ESODBPartialProgramType::Pixel:
					++OutStats.PartialProgramsPixelWritten;
					break;
				case ESODBPartialProgramType::Mesh:
					++OutStats.PartialProgramsMeshWritten;
					break;
				}
			}
			else
			{
				++OutStats.PartialProgramsFailed;
			}
		});
	}

	if (MissingEntryPointCount > 0)
	{
		UE_LOGF(LogASDTool, Warning, "  Partial collection: skipped %d vertex/mesh/pixel shader(s) without EntryPoint optional data.", MissingEntryPointCount);
	}
	if (UnsupportedPixelSemanticCount > 0)
	{
		UE_LOGF(LogASDTool, Display, "  Partial collection: skipped %d pixel shader(s) with unsupported input semantics.", UnsupportedPixelSemanticCount);
		OutStats.PartialProgramsSkippedUnsupportedInputs += UnsupportedPixelSemanticCount;
	}
	UE_LOGF(LogASDTool, Display, "  Partial collection: collected %d partial program(s) (%d vertex incl. %d ExcludePS, %d pixel, %d mesh).",
		OutStats.PartialProgramsWritten, OutStats.PartialProgramsVertexWritten, OutStats.PartialProgramsExcludePSWritten,
		OutStats.PartialProgramsPixelWritten, OutStats.PartialProgramsMeshWritten);
	return OutStats.PartialProgramsWritten > 0 || (CandidateHashes.IsEmpty() && MissingEntryPointCount == 0 && UnsupportedPixelSemanticCount > 0) ? 0 : 6;
}

//--------------------------------------------------------------------------------------------------
// ValidateCollectedPSOs
// Compiles all collected PSO streams and partial-program state objects via a D3D12 debug device to
// surface detailed error messages that the IHV compiler DLL/EXE does not provide. Optional --
// triggered by -ValidatePSOs.
//--------------------------------------------------------------------------------------------------

static void ValidateCollectedPSOs(const TMap<FString, TUniquePtr<FSODBGroup>>& Groups)
{
	FPSODebugCompiler Compiler;
	if (!Compiler.Init())
	{
		UE_LOGF(LogASDTool, Warning, "  PSO validation skipped -- D3D12 debug device init failed.");
		return;
	}

	int32 TotalValidated = 0;
	int32 TotalFailed = 0;

	for (const auto& Pair : Groups)
	{
		const FSODBGroup& Group = *Pair.Value;
		for (const FSODBEntry& Entry : Group.CollectedEntries)
		{
			const TCHAR* Kind = TEXT("cs");
			if (Entry.EntryType == ESODBEntryType::Graphics)
			{
				Kind = TEXT("gfx");
			}
			else if (Entry.EntryType == ESODBEntryType::Partial)
			{
				switch (Entry.PartialProgramType)
				{
				case ESODBPartialProgramType::Pixel:
					Kind = TEXT("ps");
					break;
				case ESODBPartialProgramType::Mesh:
					Kind = TEXT("ms");
					break;
				default:
					Kind = TEXT("vs");
					break;
				}
			}
			const FString VariantTag = Entry.EntryType == ESODBEntryType::Partial ? GetPartialProgramVariantTag(Entry.PartialProgramVariant) : FString();
			const FString Label = FString::Printf(TEXT("%s%s%s/%s"), Kind, VariantTag.IsEmpty() ? TEXT("") : TEXT("-"), *VariantTag,
				*FString::FromHexBlob(Entry.Key.GetData(), Entry.Key.Num()));

			// Partial programs are state objects with no pipeline stream; they go through CreateStateObject.
			const bool bPassed = Entry.EntryType == ESODBEntryType::Partial
				? Compiler.CompileStateObject(Entry, Label)
				: Compiler.Compile(Entry.StreamData, Label);
			if (!bPassed)
			{
				++TotalFailed;
			}
			++TotalValidated;
		}
	}

	UE_LOGF(LogASDTool, Display, "  PSO validation: %d/%d passed (%d failed)",
		TotalValidated - TotalFailed, TotalValidated, TotalFailed);
}

//--------------------------------------------------------------------------------------------------
// WriteSODBFiles
// Opens one ISODBFile writer per group and writes all FSODBEntry instances. Compresses each
// group's .sodb in place via Kraken-Optimal2 unless -NoCompress was passed.
// Pipeline-only groups use the direct SQLite writer unless -D3D12Write is passed; groups
// containing partial programs always use the D3D12 API writer.
// With -LibraryAssignment, groups without entries (e.g. libraries with no shaders) write no SODB:
// there is nothing to compile or load.
//--------------------------------------------------------------------------------------------------

static int32 WriteSODBFiles(
	const FGenerateSODBArgs& Args,
	TMap<FString, TUniquePtr<FSODBGroup>>& Groups)
{
	uint64 StartCycles = FPlatformTime::Cycles64();

	// Build application desc for all writers
	D3D12_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename          = *Args.AppDesc.ExeFilename;
	AppDesc.pEngineName           = *Args.AppDesc.EngineName;
	AppDesc.pName                 = *Args.AppDesc.AppName;
	AppDesc.Version.Version       = Args.AppDesc.AppVersion;
	AppDesc.EngineVersion.Version = Args.AppDesc.EngineVersion;

	// An assignment from another build matches no cached shader, which would silently put everything in the default group
	if (HasLibraryGroups(Args))
	{
		bool bAnyLibraryEntries = false;
		for (const TPair<FString, TUniquePtr<FSODBGroup>>& Pair : Groups)
		{
			bAnyLibraryEntries |= Pair.Key != ShaderIndex::DefaultGroupName && !Pair.Value->CollectedEntries.IsEmpty();
		}
		if (!bAnyLibraryEntries)
		{
			UE_LOGF(LogASDTool, Error, "-LibraryAssignment: no shader library received any entry; the assignment does not match this cook");
			return 3;
		}
	}

	FSODBFactory SODBFactory;
	bool bFactoryInitialized = false;

	TArray<FString> WrittenPaths;
	WrittenPaths.Reserve(Groups.Num());

	for (auto& Pair : Groups)
	{
		FSODBGroup& Group = *Pair.Value;
		if (HasLibraryGroups(Args) && Group.CollectedEntries.IsEmpty())
		{
			continue;
		}
		FString SODBPath = Args.OutputDir / (Group.Name + TEXT(".sodb"));

		const bool bContainsPartialProgram = Group.CollectedEntries.ContainsByPredicate(
			[](const FSODBEntry& Entry)
			{
				return Entry.EntryType == ESODBEntryType::Partial;
			});
		const bool bUseD3D12Writer = !Args.bDirectWrite || bContainsPartialProgram;

		TUniquePtr<ISODBFile> Writer;
		if (!bUseD3D12Writer)
		{
			Writer = MakeUnique<FSqlSODBFile>();
		}
		else
		{
			if (!bFactoryInitialized)
			{
				if (!SODBFactory.Initialize())
				{
					return 3;
				}
				bFactoryInitialized = true;
			}

			auto D3D12File = MakeUnique<FD3D12SODBFile>();
			D3D12File->SetFactory(&SODBFactory);
			Writer = MoveTemp(D3D12File);
		}

		if (!Writer->Open(SODBPath, ESODBOpenMode::Write))
		{
			UE_LOGF(LogASDTool, Error, "Failed to create SODB for group '%ls': %ls", *Group.Name, *SODBPath);
			return 3;
		}

		Writer->SetApplicationDesc(AppDesc);

		if (!Writer->WriteEntries(Group.CollectedEntries) || !Writer->FinalizeWrite())
		{
			UE_LOGF(LogASDTool, Error, "Failed to write SODB group '%ls'.", *Group.Name);
			Writer->Close();
			return 3;
		}

		Writer->Close();
		WrittenPaths.Add(MoveTemp(SODBPath));
	}

	UE_LOGF(LogASDTool, Display, "  Write time: %.2f s", FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles));

	// Compress each SODB in place. Done after the write loop closes all SQLite handles so the
	// in-place rename can replace the file. -NoCompress opts out for local debug.
	if (!Args.bNoCompress)
	{
		uint64 CompressStartCycles = FPlatformTime::Cycles64();
		const int64 MinChunkSize = (int64)Args.CompressChunkSizeMB << 20;
		for (const FString& SODBPath : WrittenPaths)
		{
			if (!ASDCore::CompressFileInPlace(
				SODBPath,
				ASDCore::SODBCompressedMagic,
				MinChunkSize,
				ASDCore::ECompressRecipe::Optimal2Parallel))
			{
				UE_LOGF(LogASDTool, Error, "Failed to compress SODB: %ls", *SODBPath);
				return 4;
			}
		}
		UE_LOGF(LogASDTool, Display, "  Compress time: %.2f s",
			FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - CompressStartCycles));
	}
	else
	{
		UE_LOGF(LogASDTool, Display, "  Compress: skipped (-NoCompress)");
	}

	return 0;
}

//--------------------------------------------------------------------------------------------------
// PrintStats
// Logs per-group results (wanted vs written, any missing hashes) and the final generation stats.
//--------------------------------------------------------------------------------------------------

static void PrintStats(
	const FGenerateSODBArgs& Args,
	const TMap<FString, TUniquePtr<FSODBGroup>>& Groups,
	const FGenerateSODBStats& Stats)
{
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== Per-Group Results ===");

	for (auto& Pair : Groups)
	{
		const FSODBGroup& Group = *Pair.Value;
		FString SODBPath = Args.OutputDir / (Group.Name + TEXT(".sodb"));
		int32 Wanted  = Group.WantedHashes.Num();
		int32 Written = Group.WrittenHashes.Num();
		double DXILSizeMB = (double)Group.TotalDXILBytes / (1024.0 * 1024.0);

		if (HasLibraryGroups(Args))
		{
			// Libraries hold every shader of a library (all frequencies) while entries are compute PSOs and
			// partial-program variants, so wanted vs written is not comparable here.
			UE_LOGF(LogASDTool, Display, "  %-40ls  listed shaders: %d  entries: %d  DXIL: %.1f MB  -> %ls",
				*Group.Name, Wanted, Written, DXILSizeMB, Written > 0 ? *SODBPath : TEXT("(empty, not written)"));
		}
		else if (Wanted > 0)
		{
			// SHK-based group: show wanted vs written vs missing
			int32 Missing = Wanted - Written;
			UE_LOGF(LogASDTool, Display, "  %-40ls  wanted: %d  written: %d  missing: %d  DXIL: %.1f MB  -> %ls",
				*Group.Name, Wanted, Written, Missing, DXILSizeMB, *SODBPath);
			if (Missing > 0)
			{
				int32 Logged = 0;
				for (const FShaderHash& Hash : Group.WantedHashes)
				{
					if (!Group.WrittenHashes.Contains(Hash))
					{
						UE_LOGF(LogASDTool, Warning, "    Missing: %ls", *Hash.ToString());
						if (++Logged >= 10)
						{
							UE_LOGF(LogASDTool, Warning, "    ... and %d more", Missing - Logged);
							break;
						}
					}
				}
			}
		}
		else
		{
			// Default group (no SHK): just show written count
			UE_LOGF(LogASDTool, Display, "  %-40ls  written: %d  DXIL: %.1f MB  -> %ls",
				*Group.Name, Written, DXILSizeMB, *SODBPath);
		}
	}

	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== SODB Generation Summary ===");
	UE_LOGF(LogASDTool, Display, "  Compute PSOs:           %d written  (%d failed)",   Stats.ComputePSOsWritten,    Stats.ComputePSOsFailed);
	UE_LOGF(LogASDTool, Display, "  Graphics PSOs:          %d written  (%d failed)",  Stats.GraphicsPSOsWritten, Stats.GraphicsPSOsFailed);
	if (Args.bAllPartial)
	{
		UE_LOGF(LogASDTool, Display, "  Partial programs:       %d written  (%d vertex incl. %d ExcludePS, %d pixel, %d mesh, %d skipped unsupported, %d failed)",
			Stats.PartialProgramsWritten, Stats.PartialProgramsVertexWritten, Stats.PartialProgramsExcludePSWritten,
			Stats.PartialProgramsPixelWritten, Stats.PartialProgramsMeshWritten,
			Stats.PartialProgramsSkippedUnsupportedInputs, Stats.PartialProgramsFailed);
	}
	UE_LOGF(LogASDTool, Display, "  Total time:             %.1f s", Stats.ElapsedSeconds);
}

//--------------------------------------------------------------------------------------------------
// GenerateSODBs -- entry point
//
// Steps:
//   Step 0:  Parse and validate command-line arguments
//   Step 1:  Prepare output directory (clean stale .sodb files if -Clean, then create)
//   Step 2:  Set up SODB groups (library groups + default, SHK-based named groups, or single "default" group)
//   Step 3:  Pre-load shader bytecode cache (all SM6 archives -> FShaderCacheMap)
//   Step 4a: Collect compute PSOs from shader cache (if -AllCompute)
//   Step 4b: Collect PSOs from pipeline cache files (if -BundleDir: graphics + compute)
//   Step 4c: Collect partial-program state objects (if -AllPartial)
//   Step 5:  Validate collected PSOs via D3D12 debug device (if -ValidatePSOs)
//   Step 6:  Write SODB files (one per group, batch write of all collected entries)
//   Step 7:  Print per-group results and generation summary
//--------------------------------------------------------------------------------------------------

int32 GenerateSODBs(const ASDCore::FApplicationDesc& AppDesc)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintGenerateSODBUsage();
		return 0;
	}

	uint64 TotalStartCycles = FPlatformTime::Cycles64();

	// -------------------------------------------------------------------------
	// Step 0: Parse and validate command-line arguments
	// -------------------------------------------------------------------------

	FGenerateSODBArgs Args;
	Args.AppDesc = AppDesc;
	if (!ParseGenerateSODBArgs(Args))
	{
		return 1;
	}

	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>> ZenInputs;
	if (!Args.ProjectStore.IsEmpty())
	{
		FString Error;
		if (!OpenZenShaderLibraryInputs(Args.ProjectStore, ZenInputs, Error))
		{
			UE_LOGF(LogASDTool, Error, "Cannot initialize selected ProjectStore: %ls", *Error);
			return 1;
		}
		if (!ZenInputs.ContainsByPredicate([](const auto& Pair)
			{ return Pair.Key.Contains(TEXT("SM6")) && Pair.Key.Contains(TEXT("PCD3D"))
				&& Pair.Value->GetMetadata().GetNumShaders() > 0; }))
		{
			UE_LOGF(LogASDTool, Error, "Selected ProjectStore has no usable PCD3D SM6 shader inputs");
			return 1;
		}
	}

	// -------------------------------------------------------------------------
	// Step 1: Prepare output directory
	// -------------------------------------------------------------------------

	int32 Result = PrepareOutputDirectory(Args);
	if (Result != 0)
	{
		return Result;
	}

	// -------------------------------------------------------------------------
	// Step 2: Set up SODB groups
	// -------------------------------------------------------------------------

	TMap<FString, TUniquePtr<FSODBGroup>> Groups;
	Result = SetupGroups(Args, Groups);
	if (Result != 0)
	{
		return Result;
	}

	// -------------------------------------------------------------------------
	// Step 3: Pre-load shader bytecode cache
	// -------------------------------------------------------------------------

	FShaderCacheMap ShaderCache;
	if (!PreloadShaderCache(Args, Args.ProjectStore.IsEmpty() ? nullptr : &ZenInputs, ShaderCache))
	{
		return 7;
	}

	// -------------------------------------------------------------------------
	// Step 4a: Collect compute PSOs from shader cache
	// -------------------------------------------------------------------------

	FGenerateSODBStats Stats;

	if (Args.bAllCompute)
	{
		Result = CollectComputePSOs(Args, ShaderCache, Groups, Stats);
		if (Result != 0)
		{
			return Result;
		}
	}

	// -------------------------------------------------------------------------
	// Step 4b: Collect PSOs from pipeline cache files
	// -------------------------------------------------------------------------

	if (!Args.BundleDir.IsEmpty())
	{
		Result = CollectPipelineFileCachePSOs(Args, ShaderCache, Groups, Stats);
		if (Result != 0)
		{
			return Result;
		}
	}

	// -------------------------------------------------------------------------
	// Step 4c: Collect partial-program state objects
	// -------------------------------------------------------------------------

	if (Args.bAllPartial)
	{
		Result = CollectPartialPrograms(Args, ShaderCache, Groups, Stats);
		if (Result != 0)
		{
			return Result;
		}
	}

	// -------------------------------------------------------------------------
	// Step 5: Validate collected PSOs via D3D12 debug device (optional)
	// -------------------------------------------------------------------------

	if (Args.bValidatePSOs)
	{
		ValidateCollectedPSOs(Groups);
	}

	// -------------------------------------------------------------------------
	// Step 6: Write SODB files
	// -------------------------------------------------------------------------

	Result = WriteSODBFiles(Args, Groups);
	if (Result != 0)
	{
		return Result;
	}

	// -------------------------------------------------------------------------
	// Step 7: Print summary
	// -------------------------------------------------------------------------

	Stats.ElapsedSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - TotalStartCycles);
	PrintStats(Args, Groups, Stats);

	return 0;
}

} // namespace ASDTool

