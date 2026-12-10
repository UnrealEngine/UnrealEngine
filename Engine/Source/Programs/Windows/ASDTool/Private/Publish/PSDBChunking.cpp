// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Publish/PSDBChunking.h"

#include "Commands/ASDToolCommands.h"
#include "ASDUtils.h"
#include "BuildPatchSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IBuildManifest.h"
#include "Interfaces/IBuildPatchServicesModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"

namespace ASDTool
{

static_assert(PSDBChunkWindowSize <= 10u * 1024u * 1024u, "BPS chunk windows above 10 MiB are not supported");

static FString MakeFullDirectory(const FString& Path)
{
	FString Full = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeDirectoryName(Full);
	return Full;
}

/** Rename a finished package directory into place; across volumes, copy next to Destination and rename
 *  there. Windows refuses a directory rename while any file under it is open, and scanners briefly open
 *  freshly written chunks (intermittent ERROR_ACCESS_DENIED), so access and sharing errors are retried. */
static bool MovePackageDirectory(const FString& Destination, const FString& Source, uint32& OutErrorCode)
{
	constexpr uint32 AccessDenied = 5;
	constexpr uint32 SharingViolation = 32;
	constexpr uint32 NotSameDevice = 17;
	static constexpr float RetryDelaysSeconds[] = { 0.01f, 0.025f, 0.06f, 0.15f, 0.25f, 0.5f, 1.0f };

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	for (int32 Attempt = 0; ; ++Attempt)
	{
		if (PlatformFile.MoveFile(*Destination, *Source))
		{
			return true;
		}
		OutErrorCode = FPlatformMisc::GetLastError();
		if (OutErrorCode == NotSameDevice)
		{
			// Scratch and publish directories are on different volumes: copy next to the destination, then
			// rename on that volume, so the destination never holds a partial package. The caller deletes Source.
			const FString Sibling = Destination + TEXT(".tmp-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			if (!PlatformFile.CopyDirectoryTree(*Sibling, *Source, /*bOverwriteAllExisting=*/false))
			{
				OutErrorCode = FPlatformMisc::GetLastError();
				PlatformFile.DeleteDirectoryRecursively(*Sibling);
				return false;
			}
			if (!MovePackageDirectory(Destination, Sibling, OutErrorCode))
			{
				PlatformFile.DeleteDirectoryRecursively(*Sibling);
				return false;
			}
			return true;
		}
		if ((OutErrorCode != AccessDenied && OutErrorCode != SharingViolation) || Attempt >= (int32)UE_ARRAY_COUNT(RetryDelaysSeconds))
		{
			return false;
		}
		UE_LOGF(LogASDTool, Warning, "BPT: package move %ls -> %ls failed (error %u); retrying in %.3fs",
			*Source, *Destination, OutErrorCode, RetryDelaysSeconds[Attempt]);
		FPlatformProcess::Sleep(RetryDelaysSeconds[Attempt]);
	}
}

bool MovePSDBPackageDirectory(const FString& Destination, const FString& Source)
{
	const FString ParentDirectory = FPaths::GetPath(Destination);
	if (!IFileManager::Get().MakeDirectory(*ParentDirectory, /*Tree=*/true))
	{
		const uint32 ErrorCode = FPlatformMisc::GetLastError();
		UE_LOGF(LogASDTool, Error, "BPT: could not create package parent '%ls' (error %u)", *ParentDirectory, ErrorCode);
		return false;
	}
	uint32 ErrorCode = 0;
	if (!MovePackageDirectory(Destination, Source, ErrorCode))
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not move package %ls -> %ls (error %u)", *Source, *Destination, ErrorCode);
		return false;
	}
	// A move across volumes copies, which leaves the source behind.
	IFileManager::Get().DeleteDirectory(*Source, /*RequireExists=*/false, /*Tree=*/true);
	return true;
}

static bool AreDirectoriesDisjoint(const FString& A, const FString& B)
{
	return !FPaths::IsSamePath(A, B) && !FPaths::IsUnderDirectory(A, B) && !FPaths::IsUnderDirectory(B, A);
}

bool ListPSDBPackageChunks(const FString& ManifestPath, const FString& LogicalName, TArray<FString>& OutChunkPaths)
{
	OutChunkPaths.Reset();
	bool bSucceeded = false;
	ON_SCOPE_EXIT
	{
		if (!bSucceeded)
		{
			OutChunkPaths.Reset();
		}
	};

	IBuildPatchServicesModule& BuildPatchServices = FModuleManager::LoadModuleChecked<IBuildPatchServicesModule>(TEXT("BuildPatchServices"));
	const IBuildManifestPtr Manifest = BuildPatchServices.LoadManifestFromFile(ManifestPath);
	if (!Manifest.IsValid())
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not load package manifest '%ls'", *ManifestPath);
		return false;
	}
	const TArray<FString> Files = Manifest->GetBuildFileList();
	if (Files.Num() != 1 || Files[0] != LogicalName)
	{
		UE_LOGF(LogASDTool, Error, "BPT: package manifest '%ls' lists %d file(s); expected exactly '%ls'",
			*ManifestPath, Files.Num(), *LogicalName);
		return false;
	}

	TSet<FGuid> RequiredChunks;
	Manifest->GetChunksRequiredForFiles(TSet<FString>{ LogicalName }, RequiredChunks);

	// Chunk filenames are <RollingHash>_<Guid>.chunk; the rolling hash is not public manifest API, so the
	// package directory is enumerated and matched by GUID instead of rebuilding each name.
	const FString PackageDirectory = FPaths::GetPath(ManifestPath);
	TArray<FString> PackageFiles;
	IFileManager::Get().FindFilesRecursive(PackageFiles, *PackageDirectory, TEXT("*"), /*Files=*/true, /*Directories=*/false);

	TSet<FGuid> FoundChunks;
	for (const FString& File : PackageFiles)
	{
		if (FPaths::IsSamePath(File, ManifestPath))
		{
			continue;
		}
		// BPS writes ChunksV4/<two-digit group>/<hash>_<guid digits>.chunk and the client requests exactly
		// that path below the manifest directory, so anything else would 404 at install time.
		FString RelativePath = File;
		FPaths::MakePathRelativeTo(RelativePath, *(PackageDirectory / TEXT("")));
		TArray<FString> Parts;
		RelativePath.ParseIntoArray(Parts, TEXT("/"));
		FString Hash;
		FString GuidText;
		FGuid ChunkGuid;
		const FString BaseName = FPaths::GetBaseFilename(File);
		if (Parts.Num() != 3
			|| Parts[0] != TEXT("ChunksV4")
			|| Parts[1].Len() != 2 || !FChar::IsDigit(Parts[1][0]) || !FChar::IsDigit(Parts[1][1])
			|| !FPaths::GetExtension(File).Equals(TEXT("chunk"), ESearchCase::IgnoreCase)
			|| !BaseName.Split(TEXT("_"), &Hash, &GuidText, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
			|| !FGuid::ParseExact(GuidText, EGuidFormats::Digits, ChunkGuid))
		{
			UE_LOGF(LogASDTool, Error, "BPT: unexpected file '%ls' in package '%ls'", *File, *PackageDirectory);
			return false;
		}
		if (!RequiredChunks.Contains(ChunkGuid))
		{
			UE_LOGF(LogASDTool, Error, "BPT: chunk '%ls' is not referenced by '%ls'", *File, *ManifestPath);
			return false;
		}
		bool bDuplicate = false;
		FoundChunks.Add(ChunkGuid, &bDuplicate);
		if (bDuplicate || IFileManager::Get().FileSize(*File) <= 0)
		{
			UE_LOGF(LogASDTool, Error, "BPT: chunk '%ls' is duplicated or empty", *File);
			return false;
		}
		OutChunkPaths.Add(File);
	}

	if (FoundChunks.Num() != RequiredChunks.Num())
	{
		UE_LOGF(LogASDTool, Error, "BPT: package '%ls' holds %d of %d referenced chunks",
			*PackageDirectory, FoundChunks.Num(), RequiredChunks.Num());
		return false;
	}
	// Chunks are uploaded with IfNoneMatch, so a corrupt one could never be replaced under its key.
	// VerifyChunkData checks each chunk's header hash and GUID against its data and filename, and that
	// the .manifest references no missing or bad chunk. It does not compare chunks with the SHA the
	// manifest records (the chunk reader is private to BuildPatchServices); clients check that on
	// download. Packages are unencrypted, so no chunk is skipped. Logs one line per chunk.
	if (!BuildPatchServices.VerifyChunkData(PackageDirectory, FString()))
	{
		UE_LOGF(LogASDTool, Error, "BPT: package '%ls' failed chunk verification", *PackageDirectory);
		return false;
	}

	bSucceeded = true;
	return true;
}

static bool ValidatePackageManifest(
	IBuildPatchServicesModule& BuildPatchServices,
	const FString& ManifestPath,
	const FString& InputName,
	int64 InputSize)
{
	const IBuildManifestPtr Manifest = BuildPatchServices.LoadManifestFromFile(ManifestPath);
	if (!Manifest.IsValid())
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not load generated manifest '%ls'", *ManifestPath);
		return false;
	}
	const TArray<FString> Files = Manifest->GetBuildFileList();
	if (Files.Num() != 1 || Files[0] != InputName)
	{
		UE_LOGF(LogASDTool, Error, "BPT: manifest '%ls' lists %d file(s); expected exactly '%ls'",
			*ManifestPath, Files.Num(), *InputName);
		return false;
	}
	const int64 PackagedSize = Manifest->GetFileSize(InputName);
	if (PackagedSize != InputSize)
	{
		UE_LOGF(LogASDTool, Error, "BPT: manifest '%ls' records %lld bytes for '%ls'; expected %lld",
			*ManifestPath, PackagedSize, *InputName, InputSize);
		return false;
	}
	return true;
}

bool ChunkPSDBForBpt(const FPSDBChunkRequest& Request, FPSDBChunkResult& OutResult)
{
	OutResult = FPSDBChunkResult();

	if (Request.InputFile.IsEmpty() || Request.ScratchRoot.IsEmpty() || !Request.MakePackageDirectory
		|| FPaths::IsRelative(Request.ScratchRoot) || Request.InputId.IsZero())
	{
		UE_LOGF(LogASDTool, Error, "BPT: invalid chunk request for '%ls'", *Request.InputFile);
		return false;
	}

	const FString InputName = FPaths::GetCleanFilename(Request.InputFile);
	const FString RootDirectory = MakeFullDirectory(FPaths::GetPath(Request.InputFile));
	const FString ScratchRoot = MakeFullDirectory(Request.ScratchRoot);
	const FString InputHex = LexToString(Request.InputId);
	// Unique per attempt: a scratch tree deleted by an earlier attempt can linger in delete-pending state
	// while a scanner holds one of its files, and reusing that path makes the final rename fail.
	const FString ScratchName = InputHex + TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString CloudDirectory = ScratchRoot / ScratchName + TEXT(".tmp");
	const FString InputListFile = ScratchRoot / ScratchName + TEXT(".inputs.txt");

	if (IFileManager::Get().FileSize(*Request.InputFile) != Request.InputSize)
	{
		UE_LOGF(LogASDTool, Error, "BPT: input '%ls' is missing or not %lld bytes", *Request.InputFile, Request.InputSize);
		return false;
	}
	// The in-process chunker does not guard CloudDirectory against RootDirectory (only the BPT CLI does),
	// so a scratch dir inside the input dir would be enumerated as build input.
	if (!AreDirectoriesDisjoint(RootDirectory, ScratchRoot) || !FPaths::IsUnderDirectory(CloudDirectory, ScratchRoot))
	{
		UE_LOGF(LogASDTool, Error, "BPT: scratch '%ls' must be disjoint from input directory '%ls'", *ScratchRoot, *RootDirectory);
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	FileManager.DeleteDirectory(*CloudDirectory, /*RequireExists=*/false, /*Tree=*/true);
	if (FileManager.DirectoryExists(*CloudDirectory) || !FileManager.MakeDirectory(*CloudDirectory, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not create empty scratch directory '%ls'", *CloudDirectory);
		return false;
	}
	ON_SCOPE_EXIT
	{
		FileManager.Delete(*InputListFile, /*RequireExists=*/false);
		FileManager.DeleteDirectory(*CloudDirectory, /*RequireExists=*/false, /*Tree=*/true);
	};

	// The input directory also holds compile reports; list only the PSDB.
	if (!FFileHelper::SaveStringToFile(InputName + TEXT("\r\n"), *InputListFile))
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not write input list '%ls'", *InputListFile);
		return false;
	}

	BuildPatchServices::FDirectoryChunkerConfiguration Config;
	Config.FeatureLevel = BuildPatchServices::EFeatureLevel::LatestUnencryptedChunks;
	Config.RootDirectory = RootDirectory;
	Config.AppId = 0;
	Config.AppName = TEXT("ASD-PSDB");
	// BPS keys install resume data on the build version, so it must identify the packaged bytes.
	Config.BuildVersion = InputHex;
	Config.InputListFile = InputListFile;
	Config.ReuseManifestPredicate = [](const IBuildManifest&) { return false; };
	Config.OutputChunkWindowSize = PSDBChunkWindowSize;
	Config.CloudDirectory = CloudDirectory;
	Config.OutputFilename = InputName + TEXT(".manifest");
	Config.bAllowEmptyBuild = false;
	Config.bSHA1Only = true;

	IBuildPatchServicesModule& BuildPatchServices = FModuleManager::LoadModuleChecked<IBuildPatchServicesModule>(TEXT("BuildPatchServices"));
	const double StartSeconds = FPlatformTime::Seconds();
	const bool bChunked = BuildPatchServices.CreateDirectoryChunker(Config)->Run();
	OutResult.ChunkSeconds = FPlatformTime::Seconds() - StartSeconds;
	if (!bChunked)
	{
		UE_LOGF(LogASDTool, Error, "BPT: chunking '%ls' failed", *Request.InputFile);
		return false;
	}

	const FString ScratchManifestPath = CloudDirectory / Config.OutputFilename;
	if (!ValidatePackageManifest(BuildPatchServices, ScratchManifestPath, InputName, Request.InputSize)
		|| !ASDCore::HashFileContents(ScratchManifestPath, OutResult.ManifestId, OutResult.ManifestSize))
	{
		return false;
	}

	const FString RequestedDirectory = Request.MakePackageDirectory(OutResult.ManifestId);
	if (RequestedDirectory.IsEmpty() || FPaths::IsRelative(RequestedDirectory))
	{
		UE_LOGF(LogASDTool, Error, "BPT: package directory for '%ls' must be absolute", *Request.InputFile);
		return false;
	}
	const FString PackageDirectory = MakeFullDirectory(RequestedDirectory);
	const FString PackageParentDir = FPaths::GetPath(PackageDirectory);
	OutResult.ManifestPath = PackageDirectory / Config.OutputFilename;
	// Package directories are fresh per run, so an existing one is leftover scratch from an earlier run.
	if (FileManager.DirectoryExists(*PackageDirectory))
	{
		UE_LOGF(LogASDTool, Error, "BPT: package directory already exists (leftover scratch from an earlier run): %ls", *PackageDirectory);
		return false;
	}
	if (!FileManager.MakeDirectory(*PackageParentDir, /*Tree=*/true))
	{
		const uint32 ErrorCode = FPlatformMisc::GetLastError();
		UE_LOGF(LogASDTool, Error, "BPT: could not create package parent '%ls' (error %u)",
			*PackageParentDir, ErrorCode);
		return false;
	}
	uint32 ErrorCode = 0;
	if (!MovePackageDirectory(PackageDirectory, CloudDirectory, ErrorCode))
	{
		UE_LOGF(LogASDTool, Error, "BPT: could not move package %ls -> %ls (error %u)",
			*CloudDirectory, *PackageDirectory, ErrorCode);
		return false;
	}

	UE_LOGF(LogASDTool, Display, "BPT: packaged '%ls' (%lld bytes) in %.2fs -> %ls",
		*Request.InputFile, Request.InputSize, OutResult.ChunkSeconds, *OutResult.ManifestPath);
	return true;
}

} // namespace ASDTool
