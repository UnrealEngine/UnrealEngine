// Copyright Epic Games, Inc. All Rights Reserved.

#include "Publish/PSDBPublication.h"

#include "Commands/ASDToolCommands.h"
#include "Compile/CompilerContext.h"
#include "Compile/CompileProtocol.h"
#include "Publish/PSDBChunking.h"
#include "Setup/CompileInputs.h"
#include "Utils/ASDToolUtil.h"
#include "ASDPSDBManifest.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Per-job result rules
//--------------------------------------------------------------------------------------------------

void CountFailureOutcomes(TConstArrayView<FCompileOutcomeRecord> Outcomes, FPSDBJobCounts& InOutCounts)
{
	// Keys a backend claimed to compile but returned no object code for arrive here as
	// non-transient CompilerFailure outcomes and count as deterministic omissions.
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

// A (family, ABI) group publishes only when every job in it is publishable, so the manifest never
// replaces a baseline group with an incomplete set. Returns false when one group carries different
// CompileInputsIds, which means the job list broke the setup invariant.
static bool CollectPublishableGroups(TConstArrayView<FPSDBPublishJob> Jobs, TSet<FString>& OutGroups)
{
	TMap<FString, FIoHash> GroupInputs;
	TSet<FString> BlockedGroups;
	for (const FPSDBPublishJob& Job : Jobs)
	{
		const FString GroupKey = MakePSDBGroupKey(Job.AdapterFamily, Job.ABI);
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
// Publish set
//--------------------------------------------------------------------------------------------------

/** The groups still publishable and the manifest entries they publish. Entry paths are absolute until
 *  the manifest is written, and point into the job folder (whole files, seeds) or the scratch package
 *  (Bpt) until staging moves them. */
struct FPublishSet
{
	TSet<FString> Groups;
	TArray<ASDCore::FASDPSDBManifestEntry> Entries;

	/** Drop the group and every entry it contributed (payloads and seed), so the manifest never
	 *  publishes part of a group. */
	void WithholdGroup(const FString& GroupKey)
	{
		Groups.Remove(GroupKey);
		Entries.RemoveAll([&GroupKey](const ASDCore::FASDPSDBManifestEntry& Entry)
		{
			return MakePSDBGroupKey(Entry.AdapterFamily, Entry.ABI) == GroupKey;
		});
	}
};

static ASDCore::FASDPSDBManifestEntry MakeGroupEntry(const FPSDBPublishJob& Job)
{
	ASDCore::FASDPSDBManifestEntry Entry;
	Entry.AdapterFamily = Job.AdapterFamily;
	Entry.ABI = Job.ABI;
	Entry.CompileInputsId = Job.CompileInputsId;
	Entry.CompilerVersion = Job.CompilerVersion;
	return Entry;
}

//--------------------------------------------------------------------------------------------------
// Seeds
//--------------------------------------------------------------------------------------------------

/** Write one content-free empty.psdb per publishable (AdapterFamily, ABI) pair, reusing a job's
 *  metadata so the empty database shares its identity. Never compressed, so PSDBId/PSDBSize serve
 *  as both artifact and installed identity. A group whose seed cannot be written is withheld.
 *  Returns the number of pairs that failed. */
static int32 WriteSeeds(TConstArrayView<FPSDBPublishJob> Jobs, FPublishSet& InOutSet)
{
	int32 NumFailed = 0;
	TSet<FString> SeenGroups;
	for (const FPSDBPublishJob& Job : Jobs)
	{
		const FString GroupKey = MakePSDBGroupKey(Job.AdapterFamily, Job.ABI);
		bool bAlreadySeen = false;
		SeenGroups.Add(GroupKey, &bAlreadySeen);
		if (bAlreadySeen || !InOutSet.Groups.Contains(GroupKey))
		{
			continue;
		}

		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::GetPath(Job.OutputPath) / TEXT("empty.psdb"));
		FIoHash PSDBId;
		int64   PSDBSize = 0;
		if (!WritePSDBEntries(Path, EPSDBBackend::Sql, Job.Metadata, TConstArrayView<FPSDBEntry>())
			|| !ASDCore::HashFileContents(Path, PSDBId, PSDBSize))
		{
			UE_LOGF(LogASDTool, Error, "  Failed to write or hash empty PSDB: %ls", *Path);
			++NumFailed;
			InOutSet.WithholdGroup(GroupKey);
			continue;
		}
		UE_LOGF(LogASDTool, Display, "  Wrote empty PSDB: %ls (%lld bytes)", *Path, static_cast<long long>(PSDBSize));

		ASDCore::FASDPSDBManifestEntry& Entry = InOutSet.Entries.Add_GetRef(MakeGroupEntry(Job));
		Entry.Kind         = ASDCore::EASDPSDBArtifactKind::Psdb;
		Entry.Path         = Path;
		Entry.ArtifactSize = PSDBSize;
		Entry.ArtifactId   = PSDBId;
		Entry.PSDBSize     = PSDBSize;
		Entry.PSDBId       = PSDBId;
	}
	return NumFailed;
}

//--------------------------------------------------------------------------------------------------
// Payloads
//--------------------------------------------------------------------------------------------------

/** File delivery: each payload is published as the file the compile wrote; staging moves it. */
static void AddWholeFilePayloads(TConstArrayView<FPSDBPublishJob> Jobs, FPublishSet& InOutSet)
{
	for (const FPSDBPublishJob& Job : Jobs)
	{
		if (!InOutSet.Groups.Contains(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI)))
		{
			continue;
		}
		ASDCore::FASDPSDBManifestEntry& Entry = InOutSet.Entries.Add_GetRef(MakeGroupEntry(Job));
		Entry.Kind         = ASDCore::EASDPSDBArtifactKind::Psdb;
		Entry.Path         = FPaths::ConvertRelativePathToFull(Job.OutputPath);
		Entry.ArtifactSize = Job.ArtifactSize;
		Entry.ArtifactId   = Job.ArtifactId;
		Entry.PSDBSize     = Job.PSDBSize;
		Entry.PSDBId       = Job.PSDBId;
	}
}

/** Root/PSDBData/<PublishFolderId>/: the folder of a BPT package, in scratch and once published. */
static FString MakePackageFolder(const FString& Root, const FIoHash& CompileInputsId, const FIoHash& ManifestId, const FString& ManifestName)
{
	return Root / FPaths::GetPath(MakePublishedPSDBPath(CompileInputsId, ManifestId, ManifestName));
}

/** BPT delivery: package each payload into PackagesRoot/<PublishFolderId>/, the folder id derived from
 *  CompileInputsId and the .manifest hash (the entry's artifactId). A packaging failure withholds its
 *  group. Inputs stay until DeletePackagedInputs runs after the manifest write. */
static bool PackagePayloadsForBpt(
	TConstArrayView<FPSDBPublishJob> Jobs,
	const FString& ScratchRoot,
	const FString& PackagesRoot,
	FPublishSet& InOutSet,
	int32& OutNumFailedGroups)
{
	const double StartSeconds = FPlatformTime::Seconds();
	int32 NumPackaged = 0;
	TSet<FString> FailedGroups;
	for (const FPSDBPublishJob& Job : Jobs)
	{
		const FString GroupKey = MakePSDBGroupKey(Job.AdapterFamily, Job.ABI);
		if (!InOutSet.Groups.Contains(GroupKey) || FailedGroups.Contains(GroupKey))
		{
			continue;
		}

		FPSDBChunkRequest Request;
		Request.InputFile = FPaths::ConvertRelativePathToFull(Job.OutputPath);
		Request.InputSize = Job.ArtifactSize;
		Request.InputId = Job.ArtifactId;
		Request.ScratchRoot = ScratchRoot;
		const FString ManifestName = FPaths::GetCleanFilename(Job.OutputPath) + TEXT(".manifest");
		Request.MakePackageDirectory = [PackagesRoot, CompileInputsId = Job.CompileInputsId, ManifestName](const FIoHash& ManifestId)
		{
			return MakePackageFolder(PackagesRoot, CompileInputsId, ManifestId, ManifestName);
		};
		FPSDBChunkResult ChunkResult;
		if (!ChunkPSDBForBpt(Request, ChunkResult))
		{
			UE_LOGF(LogASDTool, Error, "Group %ls: BPT packaging failed for %ls; withholding the group.", *GroupKey, *Job.OutputPath);
			FailedGroups.Add(GroupKey);
			continue;
		}

		ASDCore::FASDPSDBManifestEntry& Entry = InOutSet.Entries.Add_GetRef(MakeGroupEntry(Job));
		Entry.Kind         = ASDCore::EASDPSDBArtifactKind::Bpt;
		Entry.Path         = ChunkResult.ManifestPath;
		Entry.ArtifactSize = ChunkResult.ManifestSize;
		Entry.ArtifactId   = ChunkResult.ManifestId;
		// psdbId/psdbSize stay the installed PSDB, as for whole files.
		Entry.PSDBSize     = Job.PSDBSize;
		Entry.PSDBId       = Job.PSDBId;
		++NumPackaged;
	}

	for (const FString& GroupKey : FailedGroups)
	{
		InOutSet.WithholdGroup(GroupKey);
	}
	OutNumFailedGroups = FailedGroups.Num();
	UE_LOGF(LogASDTool, Display, "BPT: packaged %d payload(s) in %.2fs (%d group(s) withheld)",
		NumPackaged, FPlatformTime::Seconds() - StartSeconds, FailedGroups.Num());
	if (InOutSet.Groups.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No (family, ABI) group remains publishable after BPT packaging.");
		return false;
	}
	return true;
}

/** Remove the packaged payload files. Runs after the manifest write, so a leftover only costs disk;
 *  the end-of-run cleanup reports its folder as not empty. */
static void DeletePackagedInputs(TConstArrayView<FPSDBPublishJob> Jobs, const TSet<FString>& Groups)
{
	for (const FPSDBPublishJob& Job : Jobs)
	{
		if (Groups.Contains(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI)) && !IFileManager::Get().Delete(*Job.OutputPath, /*RequireExists=*/true))
		{
			UE_LOGF(LogASDTool, Warning, "Failed to remove packaged PSDB input: %ls", *Job.OutputPath);
		}
	}
}

//--------------------------------------------------------------------------------------------------
// Staging
//
// Whole files (File payloads and seeds) are written next to their job in <family>/abi_N/ and moved to
// PSDBData/<PublishFolderId>/<name> only here, because:
//  - the folder id is derived from CompileInputsId and ArtifactId, known only once the file is written;
//  - content-addressed paths keep uploads immutable (objects are put with IfNoneMatch), so different
//    bytes from the same inputs get a new key instead of colliding;
//  - only publishable groups reach PSDBData; a withheld group's compile outputs stay where they were
//    written, its packages are discarded with the scratch.
// BPT packages are built in scratch and moved the same way, as directories; their ArtifactId is the
// .manifest hash. Moves are renames on one volume; a scratch on another volume (-OutputDir
// elsewhere) is copied, never leaving a partial destination.
// An existing whole file with the expected hash is reused, so a rerun after a failed publish
// recovers; the compile output is then deleted, since PSDBData already holds the same bytes. An existing package directory stays an error: chunk GUIDs are random, so a rerun never
// produces the same package, and only a stale or foreign directory can be there.
//--------------------------------------------------------------------------------------------------

struct FStagedMove
{
	int32   EntryIndex = INDEX_NONE;
	FString Source;               // File (whole files) or package directory (Bpt)
	FString Destination;
	FIoHash ExpectedId;           // ArtifactId; an existing whole file must match it to be reused
	int64   ExpectedSize = 0;
	bool    bDirectory = false;
	bool    bReuseDestination = false;
};

static TArray<FStagedMove> PlanMoves(const FString& PublishRoot, const FPublishSet& Set)
{
	TArray<FStagedMove> Moves;
	for (int32 EntryIndex = 0; EntryIndex < Set.Entries.Num(); ++EntryIndex)
	{
		const ASDCore::FASDPSDBManifestEntry& Entry = Set.Entries[EntryIndex];
		const FString Filename = FPaths::GetCleanFilename(Entry.Path);
		FStagedMove& Move = Moves.AddDefaulted_GetRef();
		Move.EntryIndex = EntryIndex;
		Move.ExpectedId = Entry.ArtifactId;
		Move.ExpectedSize = Entry.ArtifactSize;
		Move.bDirectory = Entry.Kind == ASDCore::EASDPSDBArtifactKind::Bpt;
		Move.Source = Move.bDirectory ? FPaths::GetPath(Entry.Path) : Entry.Path;
		Move.Destination = Move.bDirectory
			? MakePackageFolder(PublishRoot, Entry.CompileInputsId, Entry.ArtifactId, Filename)
			: PublishRoot / MakePublishedPSDBPath(Entry.CompileInputsId, Entry.ArtifactId, Filename);
	}
	return Moves;
}

// Moves cannot be rolled back, so every move is checked before the first one runs.
static bool PreflightMoves(TArrayView<FStagedMove> Moves)
{
	TSet<FString> Destinations;
	for (FStagedMove& Move : Moves)
	{
		const FString& Source = Move.Source;
		bool bDuplicate = false;
		Destinations.Add(Move.Destination.ToLower(), &bDuplicate);
		if (bDuplicate)
		{
			UE_LOGF(LogASDTool, Error, "Staged PSDB destination already taken: %ls (from %ls)", *Move.Destination, *Source);
			return false;
		}
		if (Move.bDirectory ? !FPaths::DirectoryExists(Source) : !FPaths::FileExists(Source))
		{
			UE_LOGF(LogASDTool, Error, "PSDB output to stage is missing: %ls", *Source);
			return false;
		}
		if (!Move.bDirectory && FPaths::FileExists(Move.Destination))
		{
			FIoHash ExistingId;
			int64 ExistingSize = 0;
			if (!ASDCore::HashFileContents(Move.Destination, ExistingId, ExistingSize)
				|| ExistingId != Move.ExpectedId || ExistingSize != Move.ExpectedSize)
			{
				UE_LOGF(LogASDTool, Error, "Staged PSDB already exists with different content: %ls", *Move.Destination);
				return false;
			}
			Move.bReuseDestination = true;
			continue;
		}
		// A package directory, or a directory where a file belongs, is never reused; see above.
		if (FPaths::DirectoryExists(Move.Destination) || (Move.bDirectory && FPaths::FileExists(Move.Destination)))
		{
			UE_LOGF(LogASDTool, Error, "Staged PSDB already exists (output directory not clean): %ls", *Move.Destination);
			return false;
		}
	}
	return true;
}

static bool ApplyMoves(TConstArrayView<FStagedMove> Moves, FPublishSet& InOutSet)
{
	for (const FStagedMove& Move : Moves)
	{
		FString& Path = InOutSet.Entries[Move.EntryIndex].Path;
		if (Move.bDirectory)
		{
			if (!MovePSDBPackageDirectory(Move.Destination, Move.Source))
			{
				return false;
			}
			Path = Move.Destination / FPaths::GetCleanFilename(Path);
			continue;
		}
		if (Move.bReuseDestination)
		{
			UE_LOGF(LogASDTool, Display, "Reusing staged PSDB with identical content: %ls", *Move.Destination);
			// A job list may name the published location itself as the output; never delete that.
			if (!FPaths::IsSamePath(Move.Source, Move.Destination) && !IFileManager::Get().Delete(*Move.Source, /*RequireExists=*/true))
			{
				UE_LOGF(LogASDTool, Warning, "Failed to remove PSDB output already staged: %ls", *Move.Source);
			}
		}
		else if (!IFileManager::Get().Move(*Move.Destination, *Move.Source, /*Replace=*/false))
		{
			UE_LOGF(LogASDTool, Error, "Failed to stage PSDB %ls -> %ls", *Move.Source, *Move.Destination);
			return false;
		}
		Path = Move.Destination;
	}
	return true;
}

//--------------------------------------------------------------------------------------------------
// Delta manifest
//--------------------------------------------------------------------------------------------------

/** The one source SODB of the published groups. */
static bool ResolveManifestSODBId(TConstArrayView<FPSDBPublishJob> Jobs, const TSet<FString>& Groups, FIoHash& OutSODBId)
{
	OutSODBId = FIoHash();
	for (const FPSDBPublishJob& Job : Jobs)
	{
		if (!Groups.Contains(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI)))
		{
			continue;
		}
		if (Job.SODBId.IsZero())
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest entry has no valid SODB ID: %ls", *Job.OutputPath);
			return false;
		}
		if (OutSODBId.IsZero())
		{
			OutSODBId = Job.SODBId;
		}
		else if (OutSODBId != Job.SODBId)
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest contains multiple source SODB IDs");
			return false;
		}
	}
	return true;
}

static bool WriteDeltaManifest(const FPSDBPublishConfig& Config, const FIoHash& SODBId, FPublishSet& InOutSet)
{
	// The base is the manifest FILE path: MakePathRelativeTo strips its last component.
	const FString ManifestPath = FPaths::ConvertRelativePathToFull(Config.ManifestPath);
	ASDCore::FASDPSDBManifest Manifest;
	Manifest.SourceBuild = Config.SourceBuild;
	Manifest.Identity = Config.Identity;
	Manifest.SODBId = SODBId;
	for (ASDCore::FASDPSDBManifestEntry& Entry : InOutSet.Entries)
	{
		if (!FPaths::MakePathRelativeTo(Entry.Path, *ManifestPath))
		{
			UE_LOGF(LogASDTool, Error, "Could not make PSDB path '%ls' relative to manifest '%ls'", *Entry.Path, *ManifestPath);
			return false;
		}
		Entry.Path.ReplaceInline(TEXT("\\"), TEXT("/"));
		Manifest.Files.Add(Entry);
	}
	if (Manifest.Files.IsEmpty())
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

	if (Config.Delivery == ASDCore::EPSDBDelivery::Bpt && (Config.ManifestPath.IsEmpty() || Config.ScratchRoot.IsEmpty()))
	{
		UE_LOGF(LogASDTool, Error, "BPT delivery needs a manifest path and a scratch root; nothing is packaged without them.");
		return Result;
	}

	FPublishSet Set;
	if (!CollectPublishableGroups(Jobs, Set.Groups))
	{
		return Result;
	}
	if (Jobs.IsEmpty())
	{
		Result.bSucceeded = true;
		return Result;
	}
	if (Set.Groups.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No (family, ABI) group is publishable; skipping empty-PSDB and manifest writes.");
		return Result;
	}

	if (Config.bWriteEmptyPSDB)
	{
		Result.NumEmptyPSDBFailures = WriteSeeds(Jobs, Set);
		if (Set.Groups.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "No (family, ABI) group remains publishable after empty-PSDB generation.");
			return Result;
		}
	}
	if (Config.ManifestPath.IsEmpty())
	{
		Result.bSucceeded = true;
		return Result;
	}

	const FString PublishRoot = FPaths::ConvertRelativePathToFull(FPaths::GetPath(Config.ManifestPath));
	const bool bBpt = Config.Delivery == ASDCore::EPSDBDelivery::Bpt;
	FString ScratchRoot;
	FString PackagesRoot;
	if (bBpt)
	{
		ScratchRoot = FPaths::ConvertRelativePathToFull(Config.ScratchRoot);
		PackagesRoot = ScratchRoot / TEXT("packages");
		// The scratch is tree-deleted below, so it must not hold the publish root or sit in PSDBData.
		if (FPaths::IsUnderDirectory(PublishRoot, ScratchRoot) || FPaths::IsUnderDirectory(ScratchRoot, PublishRoot / PublishedDataDirectoryName))
		{
			UE_LOGF(LogASDTool, Error, "BPT scratch '%ls' overlaps the publish root '%ls'", *ScratchRoot, *PublishRoot);
			return Result;
		}
	}
	ON_SCOPE_EXIT
	{
		if (bBpt)
		{
			// Packages left here belong to withheld groups or a failed publish; a rerun rebuilds them. Each
			// chunk run removes its own scratch, so the root is removed only if nothing unexpected is left.
			IFileManager::Get().DeleteDirectory(*PackagesRoot, /*RequireExists=*/false, /*Tree=*/true);
			IFileManager::Get().DeleteDirectory(*ScratchRoot, /*RequireExists=*/false, /*Tree=*/false);
		}
	};

	if (bBpt)
	{
		if (!PackagePayloadsForBpt(Jobs, ScratchRoot, PackagesRoot, Set, Result.NumBptPackageFailures))
		{
			return Result;
		}
	}
	else
	{
		AddWholeFilePayloads(Jobs, Set);
	}

	// Resolved after the last withhold, so only published groups count.
	FIoHash SODBId;
	if (!ResolveManifestSODBId(Jobs, Set.Groups, SODBId))
	{
		return Result;
	}

	// A preflight failure leaves PSDBData untouched. A failed move leaves the earlier moves in PSDBData
	// with their sources gone; a rerun reuses those whole files (see Staging). Moved packages are left
	// orphaned: a rerun rechunks into new folder ids.
	TArray<FStagedMove> Moves = PlanMoves(PublishRoot, Set);
	if (!PreflightMoves(Moves) || !ApplyMoves(Moves, Set))
	{
		return Result;
	}
	UE_LOGF(LogASDTool, Display, "Staged %d PSDB artifact(s) under %ls", Moves.Num(), *(PublishRoot / PublishedDataDirectoryName));

	Result.bSucceeded = WriteDeltaManifest(Config, SODBId, Set);
	if (!Result.bSucceeded)
	{
		// Staged artifacts stay in PSDBData; only BPT inputs are still in their job folders.
		return Result;
	}
	for (const FPSDBPublishJob& Job : Jobs)
	{
		if (Set.Groups.Contains(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI)))
		{
			Result.PublishedOutputPaths.Add(Job.OutputPath);
		}
	}
	if (bBpt)
	{
		DeletePackagedInputs(Jobs, Set.Groups);
	}
	return Result;
}

} // namespace ASDTool
