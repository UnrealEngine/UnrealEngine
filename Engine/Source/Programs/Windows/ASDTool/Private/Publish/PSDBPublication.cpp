// Copyright Epic Games, Inc. All Rights Reserved.

#include "Publish/PSDBPublication.h"

#include "Commands/ASDToolCommands.h"
#include "Compile/CompilerContext.h"
#include "Compile/CompileProtocol.h"
#include "Setup/CompileInputs.h"
#include "ASDPSDBManifest.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Per-job result rules
//--------------------------------------------------------------------------------------------------

void CountFailureOutcomes(TConstArrayView<FCompileOutcomeRecord> Outcomes, FPSDBJobCounts& InOutCounts)
{
	// Exe emits no per-PSO outcomes; its exact-membership check already makes omissions fatal.
	for (const FCompileOutcomeRecord& Outcome : Outcomes)
	{
		if (Outcome.Outcome == ECompileOutcome::Succeeded || Outcome.Outcome == ECompileOutcome::SkippedUnsupported)
		{
			continue;
		}
		if (Outcome.Outcome == ECompileOutcome::CompilerFailure && IsTransientCompileHResult(Outcome.HResult))
		{
			++InOutCounts.NumTransientFailed;
		}
		else
		{
			// MalformedInput is deterministic even if its HRESULT happens to be transient.
			++InOutCounts.NumDeterministicOmitted;
		}
	}
}

bool IsDeterministicEmptyResult(const FPSDBJobCounts& Counts, int32 NumEntries)
{
	return NumEntries == 0
		&& !Counts.bFatal
		&& Counts.NumTransientFailed == 0
		&& Counts.GetCacheShortfall() == 0
		&& Counts.GetExpectedWritten() == 0;
}

bool IsPartialResult(const FPSDBJobCounts& Counts, int32 NumWritten)
{
	return Counts.NumTransientFailed > 0 || Counts.GetCacheShortfall() > 0 || NumWritten < Counts.GetExpectedWritten();
}

//--------------------------------------------------------------------------------------------------
// Groups
//--------------------------------------------------------------------------------------------------

static FString MakeGroupKey(const FPSDBPublishJob& Job)
{
	return Job.AdapterFamily + TEXT("|") + LexToString(Job.ABI);
}

// A (family, ABI) group publishes only when every job in it is publishable, so the manifest never
// replaces a baseline group with an incomplete set. Returns false when one group carries different
// CompileInputsIds, which means the job list broke the setup invariant.
static bool CollectPublishableGroups(TConstArrayView<FPSDBPublishJob> Jobs, TSet<FString>& OutGroups)
{
	TMap<FString, FIoHash> GroupInputs;
	TSet<FString> BlockedGroups;
	for (const FPSDBPublishJob& Job : Jobs)
	{
		const FString GroupKey = MakeGroupKey(Job);
		if (const FIoHash* ExistingInputsId = GroupInputs.Find(GroupKey))
		{
			if (*ExistingInputsId != Job.CompileInputsId)
			{
				UE_LOGF(LogASDTool, Error, "Group %ls has mixed CompileInputsIds (%ls vs %ls) at %ls",
					*GroupKey, *LexToString(*ExistingInputsId), *LexToString(Job.CompileInputsId), *Job.OutputPath);
				return false;
			}
		}
		else
		{
			GroupInputs.Add(GroupKey, Job.CompileInputsId);
		}
		if (!Job.bPublishable)
		{
			BlockedGroups.Add(GroupKey);
		}
	}

	OutGroups.Reset();
	for (const TPair<FString, FIoHash>& Pair : GroupInputs)
	{
		if (BlockedGroups.Contains(Pair.Key))
		{
			UE_LOGF(LogASDTool, Warning, "Group %ls is incomplete; withholding all of its outputs from the manifest.", *Pair.Key);
			continue;
		}
		OutGroups.Add(Pair.Key);
	}
	return true;
}

//--------------------------------------------------------------------------------------------------
// Seeds
//--------------------------------------------------------------------------------------------------

/** Write one content-free empty.psdb per (AdapterFamily, ABI) pair, reusing a publishable job's
 *  metadata so the empty database shares its identity. Never compressed, so PSDBId/PSDBSize serve
 *  as both artifact and installed identity. Entries carry absolute paths; the caller makes them
 *  manifest-relative. Returns the number of pairs that failed. */
// A group whose empty.psdb cannot be written is removed from InOutPublishableGroups so the
// manifest never publishes a group without its seed.
static int32 WriteEmptyPSDBs(
	TConstArrayView<FPSDBPublishJob> Jobs,
	TSet<FString>& InOutPublishableGroups,
	TArray<ASDCore::FASDPSDBManifestEntry>& OutEntries)
{
	int32 NumFailed = 0;
	TSet<FString> SeenPairs;
	for (const FPSDBPublishJob& Job : Jobs)
	{
		const FString GroupKey = MakeGroupKey(Job);
		if (!InOutPublishableGroups.Contains(GroupKey))
		{
			continue;
		}

		bool bAlreadySeen = false;
		SeenPairs.Add(GroupKey, &bAlreadySeen);
		if (bAlreadySeen)
		{
			continue;
		}

		const FString Path = FPaths::GetPath(Job.OutputPath) / TEXT("empty.psdb");
		FIoHash PSDBId;
		int64   PSDBSize = 0;
		if (!WritePSDBEntries(Path, EPSDBBackend::Sql, Job.Metadata, TConstArrayView<FPSDBEntry>()) ||
			!ASDCore::HashFileContents(Path, PSDBId, PSDBSize))
		{
			UE_LOGF(LogASDTool, Error, "  Failed to write or hash empty PSDB: %ls", *Path);
			++NumFailed;
			InOutPublishableGroups.Remove(GroupKey);
			continue;
		}

		UE_LOGF(LogASDTool, Display, "  Wrote empty PSDB: %ls (%lld bytes)",
			*Path, static_cast<long long>(PSDBSize));

		ASDCore::FASDPSDBManifestEntry& Entry = OutEntries.AddDefaulted_GetRef();
		Entry.AdapterFamily = Job.AdapterFamily;
		Entry.ABI          = Job.ABI;
		Entry.Path         = Path;
		Entry.ArtifactSize = PSDBSize;
		Entry.ArtifactId   = PSDBId;
		Entry.PSDBSize     = PSDBSize;
		Entry.PSDBId       = PSDBId;
		Entry.CompileInputsId = Job.CompileInputsId;
		Entry.CompilerVersion = Job.CompilerVersion;
	}
	return NumFailed;
}

//--------------------------------------------------------------------------------------------------
// Staging
//--------------------------------------------------------------------------------------------------

static FString MakeStagingPathKey(const FString& Path)
{
	FString Key = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeDirectoryName(Key);
	return Key.ToLower();
}

// Moves every publishable output to its immutable PSDBData/<PublishFolderId>/<Name> location next
// to the manifest. All destinations are checked before the first move because moves cannot be
// rolled back. Identical artifacts from an earlier attempt are reused; differing content fails.
// Moved-from family/ABI directories are removed once empty, without leaving the output root.
static bool StagePublishedOutputs(
	const FPSDBPublishConfig& Config,
	TConstArrayView<FPSDBPublishJob> Jobs,
	const TSet<FString>& PublishableGroups,
	TArray<FString>& OutPublishedPaths,
	TArray<ASDCore::FASDPSDBManifestEntry>& EmptyEntries)
{
	struct FStagedMove
	{
		FString Source;
		FString Destination;
		FString* PathToUpdate = nullptr;
		FIoHash ArtifactId;
		int64 ArtifactSize = 0;
		bool bReuseDestination = false;
	};

	const FString PublishRoot = FPaths::GetPath(Config.ManifestPath);
	OutPublishedPaths.SetNum(Jobs.Num());
	TArray<FStagedMove> Moves;
	for (int32 JobIndex = 0; JobIndex < Jobs.Num(); ++JobIndex)
	{
		const FPSDBPublishJob& Job = Jobs[JobIndex];
		if (!PublishableGroups.Contains(MakeGroupKey(Job)))
		{
			continue;
		}
		FStagedMove& Move = Moves.AddDefaulted_GetRef();
		Move.Source = Job.OutputPath;
		Move.Destination = PublishRoot / MakePublishedPSDBPath(
			Job.CompileInputsId, Job.ArtifactId, FPaths::GetCleanFilename(Job.OutputPath));
		Move.PathToUpdate = &OutPublishedPaths[JobIndex];
		Move.ArtifactId = Job.ArtifactId;
		Move.ArtifactSize = Job.ArtifactSize;
	}
	for (ASDCore::FASDPSDBManifestEntry& Entry : EmptyEntries)
	{
		FStagedMove& Move = Moves.AddDefaulted_GetRef();
		Move.Source = Entry.Path;
		Move.Destination = PublishRoot / MakePublishedPSDBPath(
			Entry.CompileInputsId, Entry.ArtifactId, FPaths::GetCleanFilename(Entry.Path));
		Move.PathToUpdate = &Entry.Path;
		Move.ArtifactId = Entry.ArtifactId;
		Move.ArtifactSize = Entry.ArtifactSize;
	}

	TSet<FString> Destinations;
	for (FStagedMove& Move : Moves)
	{
		bool bDuplicate = false;
		Destinations.Add(MakeStagingPathKey(Move.Destination), &bDuplicate);
		if (bDuplicate)
		{
			UE_LOGF(LogASDTool, Error, "Staged PSDB destination already taken: %ls (from %ls)", *Move.Destination, *Move.Source);
			return false;
		}
		if (!FPaths::FileExists(Move.Source))
		{
			UE_LOGF(LogASDTool, Error, "PSDB output to stage is missing: %ls", *Move.Source);
			return false;
		}
		if (FPaths::FileExists(Move.Destination))
		{
			FIoHash SourceHash;
			FIoHash DestinationHash;
			int64 SourceSize = 0;
			int64 DestinationSize = 0;
			if (!ASDCore::HashFileContents(Move.Source, SourceHash, SourceSize)
				|| !ASDCore::HashFileContents(Move.Destination, DestinationHash, DestinationSize)
				|| SourceHash != Move.ArtifactId || SourceSize != Move.ArtifactSize
				|| DestinationHash != Move.ArtifactId || DestinationSize != Move.ArtifactSize)
			{
				UE_LOGF(LogASDTool, Error, "Existing staged PSDB does not match the expected artifact: %ls (from %ls)", *Move.Destination, *Move.Source);
				return false;
			}
			Move.bReuseDestination = true;
		}
	}

	TSet<FString> SourceDirectories;
	for (FStagedMove& Move : Moves)
	{
		if (Move.bReuseDestination)
		{
			if (MakeStagingPathKey(Move.Source) != MakeStagingPathKey(Move.Destination)
				&& !IFileManager::Get().Delete(*Move.Source, /*RequireExists=*/true))
			{
				UE_LOGF(LogASDTool, Error, "Failed to remove redundant PSDB source: %ls", *Move.Source);
				return false;
			}
		}
		else if (!IFileManager::Get().Move(*Move.Destination, *Move.Source, /*Replace=*/false))
		{
			UE_LOGF(LogASDTool, Error, "Failed to stage PSDB %ls -> %ls", *Move.Source, *Move.Destination);
			return false;
		}
		*Move.PathToUpdate = Move.Destination;
		SourceDirectories.Add(FPaths::GetPath(Move.Source));
	}

	const FString OutputRoot = FPaths::ConvertRelativePathToFull(Config.OutputDir.IsEmpty() ? PublishRoot : Config.OutputDir);
	const FString OutputRootKey = MakeStagingPathKey(OutputRoot);
	for (const FString& SourceDirectory : SourceDirectories)
	{
		// Non-tree deletes fail on non-empty directories, which keeps failed outputs and reports.
		FString Directory = FPaths::ConvertRelativePathToFull(SourceDirectory);
		while (MakeStagingPathKey(Directory) != OutputRootKey && FPaths::IsUnderDirectory(Directory, OutputRoot)
			&& IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists=*/false, /*Tree=*/false))
		{
			Directory = FPaths::GetPath(Directory);
		}
	}

	UE_LOGF(LogASDTool, Display, "Staged %d PSDB file(s) under %ls", Moves.Num(), *(PublishRoot / TEXT("PSDBData")));
	return true;
}

//--------------------------------------------------------------------------------------------------
// Delta manifest
//--------------------------------------------------------------------------------------------------

static bool MakeManifestPathRelative(FString& Path, const FString& ManifestPath)
{
	if (!FPaths::MakePathRelativeTo(Path, *ManifestPath))
	{
		UE_LOGF(LogASDTool, Error, "Could not make PSDB path '%ls' relative to manifest '%ls'", *Path, *ManifestPath);
		return false;
	}
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	return true;
}

static bool WriteDeltaManifest(
	const FPSDBPublishConfig& Config,
	TConstArrayView<FPSDBPublishJob> Jobs,
	TConstArrayView<FString> PublishedPaths,
	const TSet<FString>& PublishableGroups,
	TArray<ASDCore::FASDPSDBManifestEntry>& EmptyEntries)
{
	ASDCore::FASDPSDBManifest Manifest;
	Manifest.SourceBuild = Config.SourceBuild;
	Manifest.Identity = Config.Identity;
	bool bManifestSODBIdSet = false;
	for (int32 JobIndex = 0; JobIndex < Jobs.Num(); ++JobIndex)
	{
		const FPSDBPublishJob& Job = Jobs[JobIndex];
		if (!PublishableGroups.Contains(MakeGroupKey(Job)))
		{
			continue;
		}
		if (Job.SODBId.IsZero())
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest entry has no valid SODB ID: %ls", *Job.OutputPath);
			return false;
		}
		ASDCore::FASDPSDBManifestEntry& Entry = Manifest.Files.AddDefaulted_GetRef();
		Entry.AdapterFamily = Job.AdapterFamily;
		Entry.ABI = Job.ABI;
		// The base is the manifest FILE path: MakePathRelativeTo strips its last component.
		Entry.Path = PublishedPaths[JobIndex];
		if (!MakeManifestPathRelative(Entry.Path, Config.ManifestPath))
		{
			return false;
		}
		Entry.ArtifactSize = Job.ArtifactSize;
		Entry.ArtifactId = Job.ArtifactId;
		Entry.PSDBSize = Job.PSDBSize;
		Entry.PSDBId = Job.PSDBId;
		Entry.CompileInputsId = Job.CompileInputsId;
		Entry.CompilerVersion = Job.CompilerVersion;
		if (!bManifestSODBIdSet)
		{
			Manifest.SODBId = Job.SODBId;
			bManifestSODBIdSet = true;
		}
		else if (Manifest.SODBId != Job.SODBId)
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest contains multiple source SODB IDs");
			return false;
		}
	}
	for (ASDCore::FASDPSDBManifestEntry& EmptyEntry : EmptyEntries)
	{
		if (!MakeManifestPathRelative(EmptyEntry.Path, Config.ManifestPath))
		{
			return false;
		}
		Manifest.Files.Add(MoveTemp(EmptyEntry));
	}
	if (Manifest.Files.IsEmpty() || !bManifestSODBIdSet)
	{
		UE_LOGF(LogASDTool, Error, "No PSDBs available to publish; not writing manifest: %ls", *Config.ManifestPath);
		return false;
	}
	FString Error;
	if (!ASDCore::WriteASDPSDBManifest(Config.ManifestPath, Manifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "Failed to write PSDB manifest: %ls", *Error);
		return false;
	}
	UE_LOGF(LogASDTool, Display, "Wrote PSDB manifest with %d file(s): %ls", Manifest.Files.Num(), *Config.ManifestPath);
	return true;
}

//--------------------------------------------------------------------------------------------------
// Entry point
//--------------------------------------------------------------------------------------------------

FPSDBPublishResult PublishCompletedJobs(TConstArrayView<FPSDBPublishJob> Jobs, const FPSDBPublishConfig& Config)
{
	FPSDBPublishResult Result;

	TSet<FString> PublishableGroups;
	if (!CollectPublishableGroups(Jobs, PublishableGroups))
	{
		return Result;
	}
	if (!Jobs.IsEmpty() && PublishableGroups.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No (family, ABI) group is publishable; skipping empty-PSDB and manifest writes.");
		return Result;
	}

	TArray<ASDCore::FASDPSDBManifestEntry> EmptyEntries;
	if (Config.bWriteEmptyPSDB)
	{
		Result.NumEmptyPSDBFailures = WriteEmptyPSDBs(Jobs, PublishableGroups, EmptyEntries);
		if (PublishableGroups.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "No (family, ABI) group remains publishable after empty-PSDB generation.");
			return Result;
		}
	}

	if (Jobs.IsEmpty() || Config.ManifestPath.IsEmpty())
	{
		Result.bSucceeded = true;
		return Result;
	}

	TArray<FString> PublishedPaths;
	Result.bSucceeded = StagePublishedOutputs(Config, Jobs, PublishableGroups, PublishedPaths, EmptyEntries)
		&& WriteDeltaManifest(Config, Jobs, PublishedPaths, PublishableGroups, EmptyEntries);
	return Result;
}

} // namespace ASDTool
