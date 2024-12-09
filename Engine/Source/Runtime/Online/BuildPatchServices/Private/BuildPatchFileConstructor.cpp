// Copyright Epic Games, Inc. All Rights Reserved.

#include "BuildPatchFileConstructor.h"
#include "IBuildManifestSet.h"
#include "HAL/UESemaphore.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "HAL/RunnableThread.h"
#include "Hash/xxhash.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/OutputDeviceRedirector.h"
#include "BuildPatchServicesPrivate.h"
#include "Interfaces/IBuildInstaller.h"
#include "Data/ChunkData.h"
#include "Common/StatsCollector.h"
#include "Common/SpeedRecorder.h"
#include "Common/FileSystem.h"
#include "Compression/CompressionUtil.h"
#include "Installer/ChunkSource.h"
#include "Installer/ChunkDbChunkSource.h"
#include "Installer/InstallChunkSource.h"
#include "Installer/CloudChunkSource.h"
#include "Installer/ChunkReferenceTracker.h"
#include "Installer/InstallerError.h"
#include "Installer/InstallerAnalytics.h"
#include "Installer/InstallerSharedContext.h"
#include "Installer/MessagePump.h"
#include "Templates/Greater.h"
#include "BuildPatchUtil.h"

using namespace BuildPatchServices;

static int32 SleepTimeWhenFileSystemThrottledSeconds = 15;
static FAutoConsoleVariableRef CVarSleepTimeWhenFileSystemThrottledSeconds(
	TEXT("BuildPatchFileConstructor.SleepTimeWhenFileSystemThrottledSeconds"),
	SleepTimeWhenFileSystemThrottledSeconds,
	TEXT("The amount of time to sleep if the destination filesystem is throttled."),
	ECVF_Default);

static bool bStallWhenFileSystemThrottled = false;
static FAutoConsoleVariableRef CVarStallWhenFileSystemThrottled(
	TEXT("BuildPatchFileConstructor.bStallWhenFileSystemThrottled"),
	bStallWhenFileSystemThrottled,
	TEXT("Whether to stall if the file system is throttled"),
	ECVF_Default);


// Helper functions wrapping common code.
namespace FileConstructorHelpers
{
	void WaitWhilePaused(FThreadSafeBool& bIsPaused, FThreadSafeBool& bShouldAbort)
	{
		// Wait while paused
		while (bIsPaused && !bShouldAbort)
		{
			FPlatformProcess::Sleep(0.5f);
		}
	}

	bool CheckRemainingDiskSpace(const FString& InstallDirectory, uint64 RemainingBytesRequired, uint64& OutAvailableDiskSpace)
	{
		bool bContinueConstruction = true;
		uint64 TotalSize = 0;
		OutAvailableDiskSpace = 0;
		if (FPlatformMisc::GetDiskTotalAndFreeSpace(InstallDirectory, TotalSize, OutAvailableDiskSpace))
		{
			if (OutAvailableDiskSpace < RemainingBytesRequired)
			{
				bContinueConstruction = false;
			}
		}
		else
		{
			// If we can't get the disk space free then the most likely reason is the drive is no longer around...
			bContinueConstruction = false;
		}

		return bContinueConstruction;
	}

	uint64 CalculateRequiredDiskSpace(const FBuildPatchAppManifestPtr& CurrentManifest, const FBuildPatchAppManifestRef& BuildManifest, const EInstallMode& InstallMode, const TSet<FString>& InInstallTags)
	{
		// Make tags expected
		TSet<FString> InstallTags = InInstallTags;
		if (InstallTags.Num() == 0)
		{
			BuildManifest->GetFileTagList(InstallTags);
		}
		InstallTags.Add(TEXT(""));
		// Calculate the files that need constructing.
		TSet<FString> TaggedFiles;
		BuildManifest->GetTaggedFileList(InstallTags, TaggedFiles);
		FString DummyString;
		TSet<FString> FilesToConstruct;
		BuildManifest->GetOutdatedFiles(CurrentManifest.Get(), DummyString, TaggedFiles, FilesToConstruct);
		// Count disk space needed by each operation.
		int64 DiskSpaceDeltaPeak = 0;
		if (InstallMode == EInstallMode::DestructiveInstall && CurrentManifest.IsValid())
		{
			// The simplest method will be to run through each high level file operation, tracking peak disk usage delta.
			int64 DiskSpaceDelta = 0;

			// Loop through all files to be made next, in order.
			// This is sorted coming in and needs to stay in that order to pass BPT test suite
			//FilesToConstruct.Sort(TLess<FString>());
			for (const FString& FileToConstruct : FilesToConstruct)
			{
				// First we would need to make the new file.
				DiskSpaceDelta += BuildManifest->GetFileSize(FileToConstruct);
				if (DiskSpaceDeltaPeak < DiskSpaceDelta)
				{
					DiskSpaceDeltaPeak = DiskSpaceDelta;
				}
				// Then we can remove the current existing file.
				DiskSpaceDelta -= CurrentManifest->GetFileSize(FileToConstruct);
			}
		}
		else
		{
			// When not destructive, or no CurrentManifest, we always stage all new and changed files.
			DiskSpaceDeltaPeak = BuildManifest->GetFileSize(FilesToConstruct);
		}
		return FMath::Max<int64>(DiskSpaceDeltaPeak, 0);
	}
}

enum class EConstructionError : uint8
{
	None = 0,
	CannotCreateFile,
	OutOfDiskSpace,
	MissingChunk,
	SerializeError,
	TrackingError,
	OutboundDataError,
	InternalConsistencyError,
	Aborted
};

/**
 * This struct handles loading and saving of simple resume information, that will allow us to decide which
 * files should be resumed from. It will also check that we are creating the same version and app as we expect to be.
 */
struct FResumeData
{
public:
	// File system dependency
	const IFileSystem* const FileSystem;

	// The manifests for the app we are installing
	const IBuildManifestSet* const ManifestSet;

	// Save the staging directory
	const FString StagingDir;

	// The filename to the resume data information
	const FString ResumeDataFilename;

	// The resume ids that we loaded from disk
	TSet<FString> LoadedResumeIds;

	// The set of files that were started
	TSet<FString> FilesStarted;

	// The set of files that were completed, determined by expected file size
	TSet<FString> FilesCompleted;

	// The set of files that exist but are not able to assume resumable
	TSet<FString> FilesIncompatible;

	// Whether we have any resume data for this install
	bool bHasResumeData;

public:

	FResumeData(IFileSystem* InFileSystem, IBuildManifestSet* InManifestSet, const FString& InStagingDir, const FString& InResumeDataFilename)
		: FileSystem(InFileSystem)
		, ManifestSet(InManifestSet)
		, StagingDir(InStagingDir)
		, ResumeDataFilename(InResumeDataFilename)
		, bHasResumeData(false)
	{
		// Load data from previous resume file
		bHasResumeData = FileSystem->FileExists(*ResumeDataFilename);
		GLog->Logf(TEXT("BuildPatchResumeData file found: %s"), bHasResumeData ? TEXT("true") : TEXT("false"));
		if (bHasResumeData)
		{
			// Grab existing resume metadata.
			const bool bCullEmptyLines = true;
			FString PrevResumeData;
			TArray<FString> PrevResumeDataLines;
			FileSystem->LoadFileToString(*ResumeDataFilename, PrevResumeData);
			PrevResumeData.ParseIntoArrayLines(PrevResumeDataLines, bCullEmptyLines);
			// Grab current resume ids
			const bool bCheckLegacyIds = true;
			TSet<FString> NewResumeIds;
			ManifestSet->GetInstallResumeIds(NewResumeIds, bCheckLegacyIds);
			LoadedResumeIds.Reserve(PrevResumeDataLines.Num());
			// Check if any builds we are installing are a resume from previous run.
			for (FString& PrevResumeDataLine : PrevResumeDataLines)
			{
				PrevResumeDataLine.TrimStartAndEndInline();
				LoadedResumeIds.Add(PrevResumeDataLine);
				if (NewResumeIds.Contains(PrevResumeDataLine))
				{
					bHasResumeData = true;
					GLog->Logf(TEXT("BuildPatchResumeData version matched %s"), *PrevResumeDataLine);
				}
			}
		}
	}

	/**
	 * Saves out the resume data
	 */
	void SaveOut(const TSet<FString>& ResumeIds)
	{
		// Save out the patch versions
		FileSystem->SaveStringToFile(*ResumeDataFilename, FString::Join(ResumeIds, TEXT("\n")));
	}

	/**
	 * Checks whether the file was completed during last install attempt and adds it to FilesCompleted if so
	 * @param Filename    The filename to check
	 */
	void CheckFile(const FString& Filename)
	{
		// If we had resume data, check if this file might have been resumable
		if (bHasResumeData)
		{
			int64 DiskFileSize;
			const FString FullFilename = StagingDir / Filename;
			const bool bFileExists = FileSystem->GetFileSize(*FullFilename, DiskFileSize);
			const bool bCheckLegacyIds = true;
			TSet<FString> FileResumeIds;
			ManifestSet->GetInstallResumeIdsForFile(Filename, FileResumeIds, bCheckLegacyIds);
			if (LoadedResumeIds.Intersect(FileResumeIds).Num() > 0)
			{
				const FFileManifest* NewFileManifest = ManifestSet->GetNewFileManifest(Filename);
				if (NewFileManifest && bFileExists)
				{
					const uint64 UnsignedDiskFileSize = DiskFileSize;
					if (UnsignedDiskFileSize > 0 && UnsignedDiskFileSize <= NewFileManifest->FileSize)
					{
						FilesStarted.Add(Filename);
					}
					if (UnsignedDiskFileSize == NewFileManifest->FileSize)
					{
						FilesCompleted.Add(Filename);
					}
					if (UnsignedDiskFileSize > NewFileManifest->FileSize)
					{
						FilesIncompatible.Add(Filename);
					}
				}
			}
			else if (bFileExists)
			{
				FilesIncompatible.Add(Filename);
			}
		}
	}
};

static FString FormatNumber(uint64 Value) { return FText::AsNumber(Value).ToString(); }


// We need a place to put chunks if we know we're going to need them again after
// their source retires. We don't want to route everything through here. We also
// want to be able to optionally overflow to disk, and ideally this would be persistent
// across resumes so that we don't have to re-download a huge amount of harvested chunks
// from install files.
class FChunkBackingStore : IConstructorChunkSource
{
	FBuildPatchFileConstructor* ParentConstructor = nullptr;
	const FString& InstallDirectory;
	FBuildPatchFileConstructor::FBackingStoreStats& Stats;

	struct FStoredChunk
	{
		TArray<uint8> ChunkData;
		uint32 ChunkSize = 0;
		int32 NextUsageIndex;
		int32 LastUsageIndex;

		// Has the data made it into memory yet?
		bool bCommitted = false;

		// Have we been evicted for memory concerns? We are in UsedEntries if so.
		bool bBackedByDisk = false;

		// When something is reading/writing to us we mark that so we don't
		// evict during async operations.
		uint16 LockCount = 0;
	};

	TMap<FGuid, FStoredChunk> StoredChunks;
	uint64 CurrentMemoryLoad = 0;
	uint64 PeakMemoryLoad = 0;

	static constexpr uint64 ChunkStoreMemoryLimitDisabledSentinel = TNumericLimits<uint64>::Max();
	uint64 MaxMemoryBytes = 1 << 30; // 1GB.


	// 0 disables
	uint64 MaxDiskSpaceBytes = 1 << 30; // 1GB.
	uint64 AdditionalDiskSpaceHeadroomBytes = 0;
	uint64 InstallationFreeSpaceRequired = 0;

	// The backing store allocates in 128kb chunks.
	static constexpr uint32 BitsPerEntry = 17;
	struct FBackingStoreFreeSpan
	{
		uint32 StartEntryIndex = 0;
		uint32 EndEntryIndex = 0;
		uint64 Size() const { return EntryCount() << BitsPerEntry; }
		uint64 Offset() const { return (uint64)StartEntryIndex << BitsPerEntry; }
		uint64 EntryCount() const { return EndEntryIndex - StartEntryIndex; }
	};
	struct FBackingStoreUsedSpan
	{
		uint32 StartEntryIndex = 0;
		uint32 EndEntryIndex = 0;
		uint32 UsedBytes = 0;
		FXxHash64 Hash;
		uint64 ReservedSize() const { return EntryCount() << BitsPerEntry; }
		uint64 Offset() const { return (uint64)StartEntryIndex << BitsPerEntry; }
		uint64 EntryCount() const { return EndEntryIndex - StartEntryIndex; }
	};

	uint32 BackingStoreMaxEntries = 0;
	uint32 BackingStoreEntryCount = 0;
	uint64 BackingStoreUsedSpace = 0;
	uint64 BackingStoreWastedSpace = 0;
	TMap<FGuid, FBackingStoreUsedSpan> UsedDiskSpans;
	TArray<FBackingStoreFreeSpan> FreeDiskSpans;
	uint64 CurrentDiskLoad() const { return (uint64)(BackingStoreEntryCount) << BitsPerEntry; }

	TUniquePtr<IFileHandle> BackingStoreFileHandle;
	FString BackingStoreFileName;

	void DumpFreeDiskSpans()
	{
		UE_LOG(LogBuildPatchServices, Display, TEXT("Backing Store (Entries / Max): %d / %d"), BackingStoreEntryCount, BackingStoreMaxEntries);
		UE_LOG(LogBuildPatchServices, Display, TEXT("Dumping Free Disk Spans..."));		

		for (int32 FreeIndex = 0; FreeIndex < FreeDiskSpans.Num(); FreeIndex++)
		{
			UE_LOG(LogBuildPatchServices, Display, TEXT("   %d/%d: %d - %d"), FreeIndex, FreeDiskSpans.Num(), FreeDiskSpans[FreeIndex].StartEntryIndex, FreeDiskSpans[FreeIndex].EndEntryIndex);
		}
	}
	// false means consistency failure
	[[nodiscard]] bool ConsistencyCheck()
	{
		bool bSuccess = true;

		uint64 UsedEntryReservedBytes = 0;
		uint64 UsedEntryUsedBytes = 0;
		for (TPair<FGuid, FBackingStoreUsedSpan>& Pair : UsedDiskSpans)
		{
			FBackingStoreUsedSpan& Span = Pair.Value;
			UsedEntryReservedBytes += Span.ReservedSize();
			UsedEntryUsedBytes += Span.UsedBytes;
		}

		uint64 FreeBytes = 0;

		for (int32 FreeIndex = 0; FreeIndex < FreeDiskSpans.Num(); FreeIndex++)
		{
			FBackingStoreFreeSpan& Span = FreeDiskSpans[FreeIndex];

			FreeBytes += Span.Size();

			if (Span.Size() == 0)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("BackingStore FreeList Merge Fail: empty entry failed to get deleted"));
				bSuccess = false;
			}
			if (Span.EndEntryIndex > BackingStoreEntryCount)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("BackingStore FreeList Merge Fail: entry exceeds backing store size"));
				bSuccess = false;
			}
			if (Span.StartEntryIndex > Span.EndEntryIndex)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("BackingStore FreeList Merge Fail: negative sized entry"));
				bSuccess = false;
			}

			if (FreeIndex)
			{
				if (Span.StartEntryIndex == FreeDiskSpans[FreeIndex-1].EndEntryIndex)
				{
					UE_LOG(LogBuildPatchServices, Error, TEXT("BackingStore FreeList Merge Fail: adjacent entries failed to merge"));
					bSuccess = false;
				}
				if (Span.StartEntryIndex < FreeDiskSpans[FreeIndex-1].EndEntryIndex)
				{
					UE_LOG(LogBuildPatchServices, Error, TEXT("BackingStore FreeList Merge Fail: adjacent entries overlap or are out of order"));
					bSuccess = false;
				}
			}
		}

		if (!bSuccess)
		{
			DumpFreeDiskSpans();
		}

		if (UsedEntryReservedBytes != (BackingStoreUsedSpace + BackingStoreWastedSpace) ||
			UsedEntryUsedBytes != BackingStoreUsedSpace ||
			CurrentDiskLoad() - UsedEntryReservedBytes != FreeBytes)
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Disk Backing Store Consistency Fail:"));
			UE_LOG(LogBuildPatchServices, Error, TEXT("Actual:"));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    ReservedBytes: %s"), *FormatNumber(UsedEntryReservedBytes));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    WastedBytes: %s"), *FormatNumber(UsedEntryReservedBytes - UsedEntryUsedBytes));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    FreeBytes: %s"), *FormatNumber(FreeBytes));
			UE_LOG(LogBuildPatchServices, Error, TEXT("Expected:"));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    ReservedBytes: %s"), *FormatNumber(BackingStoreUsedSpace + BackingStoreWastedSpace));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    WastedBytes: %s"), *FormatNumber(BackingStoreWastedSpace));
			UE_LOG(LogBuildPatchServices, Error, TEXT("    FreeBytes: %s"), *FormatNumber(CurrentDiskLoad() - BackingStoreUsedSpace - BackingStoreWastedSpace));
			bSuccess = false;
		}

		return bSuccess;
	}

	// false means consistency or write failure
	// constructor thread
	[[nodiscard]] bool PageOut(const FGuid& InGuid)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BackingStore_PageOut);

		// InChunk must be valid for paging out at this point!
		FStoredChunk& InChunk = StoredChunks[InGuid];

		// It's possible we loaded back into memory but are already backed by disk so we can
		// just free.
		if (InChunk.bBackedByDisk)
		{
			InChunk.ChunkData.Empty();
			CurrentMemoryLoad -= InChunk.ChunkSize;
			ParentConstructor->SetChunkLocation(InGuid, EConstructorChunkLocation::DiskOverflow);
			return true;
		}

		UE_LOG(LogBuildPatchServices, VeryVerbose, TEXT("Paging out: %s"), *WriteToString<40>(InGuid));

		uint32 EntriesRequired = Align(InChunk.ChunkSize, (1 << BitsPerEntry)) >> BitsPerEntry;

		int32 SpanIndex = 0;
		while (SpanIndex < FreeDiskSpans.Num() && 
			FreeDiskSpans[SpanIndex].EntryCount() < EntriesRequired)
		{
			SpanIndex++;
		}

		bool bAppendingToFile = false;
		if (SpanIndex == FreeDiskSpans.Num())
		{
			// Check our disk space limitations.
			uint64 UseMaxDiskSpaceBytes = MaxDiskSpaceBytes;

			// If we have a headroom value, we want to dynamically adjust
			// our max disk space so that we always leave that amount of disk space free.
			// This is expected to almost always be enabled in order to prevent the backing store from
			// eating into space reserved for the actual installation. 
			if (InstallationFreeSpaceRequired || AdditionalDiskSpaceHeadroomBytes)
			{
				uint64 TotalDiskBytes, FreeDiskBytes;
				if (!FPlatformMisc::GetDiskTotalAndFreeSpace(InstallDirectory, TotalDiskBytes, FreeDiskBytes))
				{
					// If we fail to get disk space then disable it since we don't really know what we're doing
					// at that point.
					InstallationFreeSpaceRequired = 0;
					AdditionalDiskSpaceHeadroomBytes = 0;
				}
				else
				{
					// The free space we got is counting any bytes we've already written to disk, so adjust for that.
					uint64 FreeSizeBytesWithoutBackingStore = FreeDiskBytes + CurrentDiskLoad();

					uint64 HeadroomRequiredBytes = InstallationFreeSpaceRequired + AdditionalDiskSpaceHeadroomBytes;

					// By default we aren't allowed any space due to headroom limitations.
					uint64 HeadroomRestrictedMaxDiskSpace = 0;

					// If we have enough space above the headroom, then we can talk.
					if (FreeSizeBytesWithoutBackingStore > HeadroomRequiredBytes)
					{
						HeadroomRestrictedMaxDiskSpace = FreeSizeBytesWithoutBackingStore - HeadroomRequiredBytes;
						if (UseMaxDiskSpaceBytes == 0 || // Note if UseMaxDiskSpaceBytes is 0 then we they have no other limitation.
							HeadroomRestrictedMaxDiskSpace < UseMaxDiskSpaceBytes)
						{
							UseMaxDiskSpaceBytes = HeadroomRestrictedMaxDiskSpace;
						}
					}
				}
			}

			// Need to expand the backing store.
			if (BackingStoreFileHandle == nullptr ||
				(UseMaxDiskSpaceBytes && (((uint64)BackingStoreEntryCount + EntriesRequired) << BitsPerEntry) > UseMaxDiskSpaceBytes))
			{
				// We can't expand - this fails to page out and gets evicted from the backing store.
				Stats.DiskLostChunkCount++;
				ParentConstructor->SetChunkLocation(InGuid, EConstructorChunkLocation::Cloud);
				CurrentMemoryLoad -= InChunk.ChunkSize;
				InChunk.ChunkData.Empty();
				StoredChunks.Remove(InGuid);
				return true;
			}

			FBackingStoreFreeSpan& NewSpan = FreeDiskSpans.AddDefaulted_GetRef();
			NewSpan.StartEntryIndex = BackingStoreEntryCount;
			BackingStoreEntryCount += EntriesRequired;
			if (BackingStoreEntryCount > BackingStoreMaxEntries)
			{
				BackingStoreMaxEntries = BackingStoreEntryCount;
			}
			NewSpan.EndEntryIndex = NewSpan.StartEntryIndex + EntriesRequired;
			bAppendingToFile = true;

			Stats.DiskPeakUsageBytes = CurrentDiskLoad();
		}

		// SpanIndex is the one we just added or found to reuse
		FBackingStoreFreeSpan& FreeSpan = FreeDiskSpans[SpanIndex];
		FBackingStoreUsedSpan& UsedSpan = UsedDiskSpans.FindOrAdd(InGuid);
		if (!UsedSpan.Hash.IsZero())
		{
			// Can't be paging out twice!
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency failure: Backing store used entry already existed for %s"), *WriteToString<40>(InGuid));
			return false;
		}

		UsedSpan.StartEntryIndex = FreeSpan.StartEntryIndex;
		UsedSpan.EndEntryIndex = UsedSpan.StartEntryIndex + EntriesRequired;
		UsedSpan.UsedBytes = InChunk.ChunkSize;

		FreeSpan.StartEntryIndex += EntriesRequired;

		// LONGTERM - we should be using XX has for all chunk consistency checking, so we would have this value already.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BSPO_Hash);
			UsedSpan.Hash = FXxHash64::HashBuffer(InChunk.ChunkData.GetData(), InChunk.ChunkData.Num());
		}

		if (FreeSpan.EndEntryIndex == FreeSpan.StartEntryIndex)
		{
			FreeDiskSpans.RemoveAt(SpanIndex);
		}

		// Write
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BSPO_Write);
			if (!BackingStoreFileHandle->Seek(UsedSpan.Offset()))
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Failed to seek disk backing store to %llu"), UsedSpan.Offset());
				return false;
			}

			if (!BackingStoreFileHandle->Write(InChunk.ChunkData.GetData(), InChunk.ChunkData.Num()))
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Failed to write %llu bytes to disk backing store at %llu"), InChunk.ChunkData.Num(), UsedSpan.Offset());
				return false;
			}
		}

		uint64 Wastage = UsedSpan.ReservedSize() - InChunk.ChunkData.Num();

		// If we just added to the end of the file, we only wrote the size of the chunk data, not necessarily
		// the size of our reservation, so top off with zeroes.
		if (bAppendingToFile)
		{
			// This is at most a 128kb allocation (1 << BitsPerEntry), but the chunk size currently in use
			// is 3 bytes shy of being perfectly aligned to a multiple of that meaning we only expect to need to write
			// 3 bytes of zeroes. So we make sure we have enough space on the stack for that.
			TArray<uint8, TInlineAllocator<128>> Zeroes;
			Zeroes.AddZeroed(Wastage);
			if (!BackingStoreFileHandle->Write(Zeroes.GetData(), Zeroes.Num()))
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Failed to write %llu bytes of zeroes to disk backing store at %llu"), Zeroes.Num(), UsedSpan.Offset());
				return false;
			}
		}

		// Done.
		CurrentMemoryLoad -= InChunk.ChunkSize;
		BackingStoreUsedSpace += InChunk.ChunkSize;
		BackingStoreWastedSpace += Wastage;
		InChunk.ChunkData.Empty();
		InChunk.bBackedByDisk = true;
		ParentConstructor->SetChunkLocation(InGuid, EConstructorChunkLocation::DiskOverflow);

		return ConsistencyCheck();
	}

	// false means consistency failure
	[[nodiscard]] bool ReleaseBackingStoreEntry(const FGuid& InGuid, FStoredChunk& InChunk)
	{
		// Return the bits back to the free list.
		FBackingStoreFreeSpan NewFreeSpan;
		int32 FreeSpanIndex;
		{
			FBackingStoreUsedSpan& UsedEntry = UsedDiskSpans[InGuid];

			BackingStoreUsedSpace -= InChunk.ChunkSize;
			BackingStoreWastedSpace -= UsedEntry.ReservedSize() - InChunk.ChunkSize;

			FreeSpanIndex = Algo::LowerBoundBy(FreeDiskSpans, UsedEntry.StartEntryIndex, &FBackingStoreFreeSpan::StartEntryIndex);
			
			NewFreeSpan.StartEntryIndex = UsedEntry.StartEntryIndex;
			NewFreeSpan.EndEntryIndex = UsedEntry.EndEntryIndex;
		
			InChunk.bBackedByDisk = false;

			UsedDiskSpans.Remove(InGuid);
		}

		// Merge into an adjacent entry without adding and having to do a linear
		// pass to coalesce. 
		bool bMerged = false;
		if (FreeSpanIndex < FreeDiskSpans.Num())
		{
			if (NewFreeSpan.EndEntryIndex == FreeDiskSpans[FreeSpanIndex].StartEntryIndex)
			{
				// We are right before to the one after us - just extend them lower
				FreeDiskSpans[FreeSpanIndex].StartEntryIndex = NewFreeSpan.StartEntryIndex;
				bMerged = true;

				// OK they got merged down, see if they can connect with the one below
				if (FreeSpanIndex > 0)
				{
					if (FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex == FreeDiskSpans[FreeSpanIndex].StartEntryIndex)
					{
						// We fill a gap, we can connect and remove.
						FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex = FreeDiskSpans[FreeSpanIndex].EndEntryIndex;
						FreeDiskSpans.RemoveAt(FreeSpanIndex);
					}
				}
			}
		}
		
		if (!bMerged && FreeSpanIndex > 0) // if we missed, this will be Num(). If we have nothing yet it'll fail this and be fine.
		{
			if (FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex == NewFreeSpan.StartEntryIndex)
			{
				// We are right after the one before us, extend them farther.
				FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex = NewFreeSpan.EndEntryIndex;
				bMerged = true;

				// They got merged up, see if we filled a gap.
				if (FreeSpanIndex < FreeDiskSpans.Num())
				{
					if (FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex == FreeDiskSpans[FreeSpanIndex].StartEntryIndex)
					{
						FreeDiskSpans[FreeSpanIndex - 1].EndEntryIndex = FreeDiskSpans[FreeSpanIndex].EndEntryIndex;
						FreeDiskSpans.RemoveAt(FreeSpanIndex);
					}
				}
			}
		}

		// If we didn't merge, we need to insert
		if (!bMerged)
		{
			FreeDiskSpans.Insert(NewFreeSpan, FreeSpanIndex);
		}

		// Check and see if the free space is at the end of the file. If so, we can truncate
		// and free up disk space. 
		if (FreeDiskSpans.Top().EndEntryIndex == BackingStoreEntryCount)
		{
			uint64 TruncateToSize = (uint64)FreeDiskSpans.Top().StartEntryIndex << BitsPerEntry;
			if (BackingStoreFileHandle->Truncate(TruncateToSize)) // truncate can fail... don't update structures if we can't!
			{
				BackingStoreEntryCount = FreeDiskSpans.Top().StartEntryIndex;
				FreeDiskSpans.Pop();
			}
		}

		return ConsistencyCheck();
	}

	[[nodiscard]] bool ReleaseEntryInternal(const FGuid& InGuid, FStoredChunk* InStoredChunk)
	{
		if (InStoredChunk->LockCount == 0)
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Releasing memory entry that isn't locked! %s"), *WriteToString<40>(InGuid));
			return false;
		}
		else
		{
			InStoredChunk->LockCount--;
			return true;
		}
	}

public:

	FChunkBackingStore(FBuildPatchFileConstructor* InParentConstructor, const FString& InInstallDirectory, FBuildPatchFileConstructor::FBackingStoreStats& InStats) 
	: ParentConstructor(InParentConstructor)
	, InstallDirectory(InInstallDirectory)
	, Stats(InStats)
	{
		BackingStoreFileName = InParentConstructor->Configuration.BackingStoreDirectory / TEXT("backingstore");

		bool bUseDiskOverflowStore = true;
		GConfig->GetBool(TEXT("BuildPatchServices"), TEXT("bEnableDiskOverflowStore"), bUseDiskOverflowStore, GEngineIni);
		
		// Is there a hard limit on how much disk space we can use?
		// negative = no
		// 0 = disable disk overflow
		int64 MaxDiskMB = 0;
		GConfig->GetInt64(TEXT("BuildPatchServices"), TEXT("DiskOverflowStoreLimitMB"), MaxDiskMB, GEngineIni);
		if (MaxDiskMB < 0)
		{
			MaxDiskSpaceBytes = TNumericLimits<int64>::Max();
		}
		else
		{
			MaxDiskSpaceBytes = MaxDiskMB << 20;
		}

		// Do we want to always try and keep some disk space available, no matter what our limit is?
		// note that independent of this we try and prevent the disk backing store from eating into space
		// we have reserved for the actual install so they don't compete.
		//
		// this checks the free space after each file and updates the space limit correspondingly.
		int64 AdditionalDiskSpaceHeadroomMB = 0;
		GConfig->GetInt64(TEXT("BuildPatchServices"), TEXT("DiskOverflowStoreAdditionalHeadroomMB"), AdditionalDiskSpaceHeadroomMB, GEngineIni);
		if (AdditionalDiskSpaceHeadroomMB >= 0)
		{
			AdditionalDiskSpaceHeadroomBytes = AdditionalDiskSpaceHeadroomMB << 20;
		}

		if (bUseDiskOverflowStore)
		{
			BackingStoreFileHandle.Reset(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*BackingStoreFileName, false, true));
		}

		if (!BackingStoreFileHandle)
		{
			// Prevent any pageouts.
			UE_LOG(LogBuildPatchServices, Warning, TEXT("Unable to open disk backing store at %s"), *BackingStoreFileName);
			UE_LOG(LogBuildPatchServices, Warning, TEXT("Disk backing store will be disabled"));
			MaxDiskSpaceBytes = 0;
		}

		UE_LOG(LogBuildPatchServices, Display, TEXT("DiskOverflowStore is: %s - MaxSize = %s, Additional Headroom = %s"), 
			BackingStoreFileHandle ? TEXT("Enabled") : TEXT("Disabled"),
			*FormatNumber(MaxDiskSpaceBytes),
			*FormatNumber(AdditionalDiskSpaceHeadroomBytes)
			);

		
		// Now memory limits.
		uint64 ChunkStoreMemoryLimit = 0;

		// Check old values and warn/assume
		{
			int32 ChunkStoreMemorySizeChunks;
			const bool bLoadedStoreSize = GConfig->GetInt(TEXT("Portal.BuildPatch"), TEXT("ChunkStoreMemorySize"), ChunkStoreMemorySizeChunks, GEngineIni);
			if (bLoadedStoreSize)
			{
				UE_LOG(LogBuildPatchServices, Warning, TEXT("Outdated memory size limitation found: ChunkStoreMemorySize. Assuming chunk size is 1MB, use ChunkStoreMemorySizeMB instead."));
				ChunkStoreMemoryLimit = (uint64)FMath::Max(ChunkStoreMemorySizeChunks, 0) << 20;
			}

			int32 CloudChunkStoreMemorySizeChunks = 0;
			int32 InstallChunkStoreMemorySizeChunks = 0;
			const bool bLoadedCloudSize = GConfig->GetInt(TEXT("Portal.BuildPatch"), TEXT("CloudChunkStoreMemorySize"), CloudChunkStoreMemorySizeChunks, GEngineIni);
			const bool bLoadedInstallSize = GConfig->GetInt(TEXT("Portal.BuildPatch"), TEXT("InstallChunkStoreMemorySize"), InstallChunkStoreMemorySizeChunks, GEngineIni);
			if (bLoadedCloudSize || bLoadedInstallSize)
			{
				UE_LOG(LogBuildPatchServices, Warning, TEXT("Outdated memory size limitations found: CloudChunkStoreMemorySize or InstallChunkStoreMemorySize. Assuming chunk size is 1MB."));
				UE_LOG(LogBuildPatchServices, Warning, TEXT("Use ChunkStoreMemorySizeMB and/or ChunkStoreMemoryHeadRoomMB."));
				uint64 OldMemoryLimit = FMath::Max(CloudChunkStoreMemorySizeChunks + InstallChunkStoreMemorySizeChunks, 0);
				OldMemoryLimit <<= 20;
				ChunkStoreMemoryLimit = OldMemoryLimit;
			}
		}

		

		// check current values. We expect this to override anything from above.
		int32 ChunkStoreMemoryLimitMB = 0;
		if (GConfig->GetInt(TEXT("Portal.BuildPatch"), TEXT("ChunkStoreMemorySizeMB"), ChunkStoreMemoryLimitMB, GEngineIni))
		{
			// To be consistent with other limitations, negative disables it
			// 0 is OK - we require locked data to be in memory so we'll go over the limit but it'll be a minimum.
			if (ChunkStoreMemoryLimitMB < 0)
			{
				ChunkStoreMemoryLimit = ChunkStoreMemoryLimitDisabledSentinel;
			}
			else
			{
				ChunkStoreMemoryLimit = (uint64)ChunkStoreMemoryLimitMB << 20;
			}
		}
		

		// Get headroom. Default to 2GB of headroom. If no config is entered then we expect a 0 chunk limit that
		// gets updated off of this default headroom.
		int32 ChunkStoreMemoryHeadRoomMB = 2000;
		if (GConfig->GetInt(TEXT("Portal.BuildPatch"), TEXT("ChunkStoreMemoryHeadRoomMB"), ChunkStoreMemoryHeadRoomMB, GEngineIni))
		{
			if (ChunkStoreMemoryHeadRoomMB < 0)
			{
				// negative disables
				ChunkStoreMemoryHeadRoomMB = -1;
			}
			else if (ChunkStoreMemoryHeadRoomMB < 500)
			{
				UE_LOG(LogBuildPatchServices, Warning, TEXT("ChunkStoreMemoryHeadRoomMB too low (%d), using min (500)"), ChunkStoreMemoryHeadRoomMB);
				ChunkStoreMemoryHeadRoomMB = 500;
			}
		}		




		uint64 AvailableMem = FPlatformMemory::GetStats().AvailablePhysical;
		if (ChunkStoreMemoryHeadRoomMB >= 0)
		{
			uint64 RequestedHeadRoom = ((uint64)ChunkStoreMemoryHeadRoomMB << 20);

			if (RequestedHeadRoom < AvailableMem)
			{
				uint64 MemoryStoreMem = AvailableMem - RequestedHeadRoom;
				ChunkStoreMemoryLimit = MemoryStoreMem;
			}
			else
			{
				// Cap at available.
				if (ChunkStoreMemoryLimit > AvailableMem)
				{
					ChunkStoreMemoryLimit = AvailableMem;
				}
			}
		}

		if (ChunkStoreMemoryLimit == ChunkStoreMemoryLimitDisabledSentinel)
		{
			UE_LOG(LogBuildPatchServices, Display, TEXT("ChunkStoreMemoryLimits are disabled"));
		}
		else
		{
			UE_LOG(LogBuildPatchServices, Display, TEXT("ChunkStoreMemoryLimits: %s using headroom of %s (%s available memory)"), 
				*FormatNumber(ChunkStoreMemoryLimit),
				ChunkStoreMemoryHeadRoomMB >= 0 ? *FormatNumber((uint64)ChunkStoreMemoryHeadRoomMB << 20) : TEXT("<disabled>"),
				*FormatNumber(AvailableMem));
		}

		MaxMemoryBytes = ChunkStoreMemoryLimit;
		Stats.MemoryLimitBytes = MaxMemoryBytes;
	}

	~FChunkBackingStore()
	{
		BackingStoreFileHandle.Reset(); // have to close the file before we try to delete it.
		if (!FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*BackingStoreFileName))
		{
			UE_LOG(LogBuildPatchServices, Warning, TEXT("Unable to delete disk backing store: %s"), *BackingStoreFileName);
		}
	}

	// Set the amount of disk space the installation needs to we can ensure that we don't 
	// expand into that space no matter what our config disk space limits are.
	void SetDynamicDiskSpaceHeadroom(uint64 InInstallationFreeSpaceRequired)
	{
		InstallationFreeSpaceRequired = InInstallationFreeSpaceRequired;
	}
	void DisableDynamicDiskSpaceHeadroom()
	{
		InstallationFreeSpaceRequired = 0;
	}

	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool DereserveHarvestingEntry(const FGuid& InGuid)
	{
		FStoredChunk* StoredChunk = StoredChunks.Find(InGuid);
		if (StoredChunk)
		{
			if (StoredChunk->bCommitted || StoredChunk->bBackedByDisk)
			{
				UE_LOG(LogBuildPatchServices, Error, 
					TEXT("Consistency Failure: deserve memory entry that's uncommitted or paged out! %s, paged out = %d committed = %d"), 
					*WriteToString<40>(InGuid), StoredChunk->bBackedByDisk, StoredChunk->bCommitted);
				return false;
			}

			CurrentMemoryLoad -= StoredChunk->ChunkData.Num();
			StoredChunks.Remove(InGuid);
		}
		else
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Cleared memory entry that doesn't exist! %s"), *WriteToString<40>(InGuid));
			return false;
		}
		return true;
	}

	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool ReleaseEntry(const FGuid& InGuid)
	{
		FStoredChunk* StoredChunk = StoredChunks.Find(InGuid);
		if (StoredChunk)
		{
			return ReleaseEntryInternal(InGuid, StoredChunk);
		}
		else
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Releasing memory entry that doesn't exist! %s"), *WriteToString<40>(InGuid));
			return false;
		}
	}

	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool CommitAndReleaseEntry(const FGuid& InGuid)
	{
		FStoredChunk* StoredChunk = StoredChunks.Find(InGuid);
		if (StoredChunk)
		{
			if (StoredChunk->bCommitted)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Committing memory entry that is already committed! %s"), *WriteToString<40>(InGuid));
				return false;
			}
			StoredChunk->bCommitted = true;
			return ReleaseEntryInternal(InGuid, StoredChunk);
		}
		else
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Committed memory entry that doesn't exist! %s"), *WriteToString<40>(InGuid));
			return false;
		}
	}

	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool LockEntry(const FGuid& InGuid)
	{
		FStoredChunk* StoredChunk = StoredChunks.Find(InGuid);
		if (!StoredChunk)
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: locking memory entry that doesn't exist! %s"), *WriteToString<40>(InGuid));
			return false;
		}
		else
		{
			StoredChunk->LockCount++;
		}
		return true;
	}

	// Returns an empty view on consistency failure
	// Constructor thread.
	[[nodiscard]] FMutableMemoryView ReserveAndLockEntry(const FGuid& InGuid, uint32 InChunkSize, int32 LastUsageIndex)
	{
		// Note that this function can be called to reserve an entry already in the backing store
		// because we need to read from the disk to memory for a sub-chunk (or otherwise). So it needs
		// to be able to handle reserving on top of paged out chunks.

		int32 CurrentUsageIndex = ParentConstructor->ChunkReferenceTracker->GetCurrentUsageIndex();

		if (MaxMemoryBytes != ChunkStoreMemoryLimitDisabledSentinel)
		{
			while (CurrentMemoryLoad + InChunkSize > MaxMemoryBytes)
			{
				// Gotta dump stuff to disk. If we fail to dump to disk we mark the chunk
				// as only available via the cloud source.

				// Evict the one that is the longest until we use it. Chunks are almost always the same size
				// so we expect this to run once.
				int32 FarthestNextUsage = -1;
				FGuid EvictGuid;
				for (TPair<FGuid, FStoredChunk>& Pair : StoredChunks)
				{
					FStoredChunk& Chunk = Pair.Value;

					if (Chunk.LockCount || // Actively in use - don't evict.
						!Chunk.ChunkData.Num()) // Not in memory - can't evict.
					{					
						continue;
					}

					if (Chunk.NextUsageIndex < CurrentUsageIndex)
					{
						Chunk.NextUsageIndex = ParentConstructor->ChunkReferenceTracker->GetNextUsageForChunk(Pair.Key, Chunk.LastUsageIndex);
					}

					if (Chunk.NextUsageIndex > FarthestNextUsage)
					{
						FarthestNextUsage = Pair.Value.NextUsageIndex;
						EvictGuid = Pair.Key;
					}
				}

				if (FarthestNextUsage == -1)
				{
					// This means we can't reserve and also keep our memory requirements. 
					//
					// We currently have a minimum memory requirement for construction: Partial or reused chunks
					// are routed through the backing store for holding. Partial because we need a full allocation to decompress
					// the chunk and reuse so we don't have to re-read from disk.
					//
					// For unpatched installs this is minimal as most chunks are able to write directly to
					// the destination buffer. For optimized delta manifests this is not the case as BPT assembles
					// chunks from all over the place - I've seen 80+ chunk references to assemble 16MB of data,
					// resulting in total buffer usage of 80MB + 16MB > 100MB of memory use per batch. With two
					// batches in flight this pushes 200MB total buffer allocation.
					//
					// This is not likely an issue in real life as 200MB isn't much, but it does mean if we have a 
					// low memory usage limit we can hit this legitimately.
					//
					// So...we let the reservation continue in violation of our memory constraints and hope we don't OOM.
					//
					// Future work could be:
					// 1. Limit batch creation based on inflight chunk in addition to write buffer size
					// 2. Only allow 1 batch in flight when using an optimized delta + low memory constraints.
					break;
				}
				else
				{
					if (!PageOut(EvictGuid))
					{
						return FMutableMemoryView();
					}
				}
			} // end while over limits
		} // end if memory limits enabled
		FStoredChunk& StoredChunk = StoredChunks.FindOrAdd(InGuid);

		//
		// It's possible to request a reservation for a chunk already in the backing store when reading from the
		// disk into memory (i.e. with a non-direct read). However it can't already be in memory.
		//
		if (StoredChunk.ChunkData.Num())
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency failure: Reserving read space for a chunk already in memory: %s"), *WriteToString<40>(InGuid));
			return FMutableMemoryView();
		}
		else
		{
			StoredChunk.LastUsageIndex = LastUsageIndex;
			StoredChunk.bCommitted = false;
			StoredChunk.ChunkData.AddUninitialized(InChunkSize);
			StoredChunk.ChunkSize = InChunkSize;
			StoredChunk.LockCount = 1;
			CurrentMemoryLoad += InChunkSize;
			if (CurrentMemoryLoad > PeakMemoryLoad)
			{
				PeakMemoryLoad = CurrentMemoryLoad;
				Stats.MemoryPeakUsageBytes = PeakMemoryLoad;
			}
		}

		FMutableMemoryView ChunkBuffer(StoredChunk.ChunkData.GetData(), StoredChunk.ChunkData.Num());
		return ChunkBuffer;
	}
	
	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool CheckRetirements(int32 CurrentUsageIndex)
	{
		// 6 just chosen because we wouldn't expect a ton of things at once
		// but we could get several. shrug.
		TArray<FGuid, TInlineAllocator<6>> GuidsToDelete;

		for (TPair<FGuid, FStoredChunk>& Pair : StoredChunks)
		{
			if (Pair.Value.LastUsageIndex < CurrentUsageIndex)
			{
				GuidsToDelete.Add(Pair.Key);
			}
		}

		for (FGuid& ToDelete : GuidsToDelete)
		{
			FStoredChunk* Chunk = StoredChunks.Find(ToDelete);
			if (Chunk->bBackedByDisk)
			{
				if (!ReleaseBackingStoreEntry(ToDelete, *Chunk))
				{
					return false;
				}
			}

			if (Chunk->LockCount)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Retiring memory entry with lock count! %s %d"), *WriteToString<40>(ToDelete), Chunk->LockCount);
				return false;
			}
			
			if (Chunk->ChunkData.Num())
			{
				if (!Chunk->bCommitted)
				{
					UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Retiring memory entry that never got committed! %s"), *WriteToString<40>(ToDelete));
					return false;
				}

				CurrentMemoryLoad -= Chunk->ChunkSize;
			}

			StoredChunks.Remove(ToDelete);

			ParentConstructor->SetChunkLocation(ToDelete, EConstructorChunkLocation::Retired);
		}

		return true;
	}
	
	// This should only be for paged out chunks... in-memory chunks should be handled directly.
	// Consistency failures in this will pass as data read fails, which will end up redirecting to
	// the cloud. However the post-file consistency check will catch it and fail the install.
	// Constructor thread only for this chunk source
	[[nodiscard]] FRequestProcessFn CreateRequest(const FGuid& DataId, FMutableMemoryView DestinationBuffer, void* UserPtr, FChunkRequestCompleteDelegate CompleteFn)
	{
		// LONGTERM - can we make this fully async once we have a pipe we can prevent reentrancy on or ReadAtOffset API?
		TRACE_CPUPROFILER_EVENT_SCOPE(BackingStoreRead);

		bool bSuccess = true;
		// This should go to a generate IO dispatch with completion function I think? idk...
		// This acts as any other IO source - we don't know where it's going, it might be going back into memory.
		FStoredChunk* StoredChunk = StoredChunks.Find(DataId);
		bSuccess = StoredChunk != nullptr;

		if (bSuccess && !StoredChunk->bBackedByDisk)
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Trying to page in a chunk that isn't paged out! %s"), *WriteToString<40>(DataId));
			bSuccess = false;
		}

		FBackingStoreUsedSpan* UsedEntry = nullptr;
		if (bSuccess)
		{
			UsedEntry = UsedDiskSpans.Find(DataId);
			if (!UsedEntry)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Backing store entry not found for paged out chunk! %s"), *WriteToString<40>(DataId));
				bSuccess = false;
			}
		}

		if (bSuccess)
		{
			BackingStoreFileHandle->Seek(UsedEntry->Offset());
			if (!BackingStoreFileHandle->Read((uint8*)DestinationBuffer.GetData(), DestinationBuffer.GetSize()))
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Backing store page-in failed read! %s"), *WriteToString<40>(DataId));
				bSuccess = false;
			}
		}

		if (bSuccess)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BSR_Hash);
			if (FXxHash64::HashBuffer(DestinationBuffer) != UsedEntry->Hash)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency Failure: Backing store page-in failed hash check! %s"), *WriteToString<40>(DataId));
				bSuccess = false;
			}
		}

		if (!bSuccess)
		{
			Stats.DiskLoadFailureCount++;
		}

		Stats.DiskChunkLoadCount++;
		CompleteFn.Execute(DataId, false, !bSuccess, UserPtr);
		return [](bool) { return; };
	}

	// false means consistency failure
	// Constructor thread
	[[nodiscard]] bool CheckNoLocks(bool bIsHarvest)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BackingStore_CheckNoLocks);
		// After a file there should be no locked chunks since there are no reads.
		bool bSuccess = true;
		for (TPair<FGuid, FStoredChunk>& Chunk : StoredChunks)
		{
			if (Chunk.Value.LockCount)
			{
				UE_LOG(LogBuildPatchServices, Error, TEXT("Chunk %s locked with count %d after %s!"), *WriteToString<40>(Chunk.Key), Chunk.Value.LockCount, bIsHarvest ? TEXT("harvest") : TEXT("file completion"));
				bSuccess = false;
			}
		}

		if (bSuccess)
		{
			bSuccess = ConsistencyCheck();
		}

		return bSuccess;
	}

	// This is for the disk store - we don't free the page entry until it retires, so it's always available and can
	// be read direct.
	virtual int32 GetChunkUnavailableAt(const FGuid& DataId) const override { return TNumericLimits<int32>::Max(); }

	FMemoryView GetViewForChunk(const FGuid& DataId) const
	{
		FStoredChunk const* StoredChunk = StoredChunks.Find(DataId);
		if (!StoredChunk)
		{
			return FMemoryView();
		}

		return FMemoryView(StoredChunk->ChunkData.GetData(), StoredChunk->ChunkData.Num());
	}
}; // FChunkBackingStore

/* FBuildPatchFileConstructor implementation
 *****************************************************************************/
FBuildPatchFileConstructor::FBuildPatchFileConstructor(
	FFileConstructorConfig InConfiguration, IFileSystem* InFileSystem, 
	IConstructorChunkDbChunkSource* InChunkDbChunkSource, IConstructorCloudChunkSource* InCloudChunkSource, IConstructorInstallChunkSource* InInstallChunkSource, 
	IChunkReferenceTracker* InChunkReferenceTracker, IInstallerError* InInstallerError, IInstallerAnalytics* InInstallerAnalytics, IMessagePump* InMessagePump,
	IFileConstructorStat* InFileConstructorStat, TMap<FGuid, EConstructorChunkLocation>&& InChunkLocations)
	: Configuration(MoveTemp(InConfiguration))
	, bIsDownloadStarted(false)
	, bInitialDiskSizeCheck(false)
	, bIsPaused(false)
	, bShouldAbort(false)
	, ThreadLock()
	, ConstructionStack()
	, FileSystem(InFileSystem)
	, ChunkDbSource(InChunkDbChunkSource)
	, InstallSource(InInstallChunkSource)
	, CloudSource(InCloudChunkSource)
	, ChunkLocations(MoveTemp(InChunkLocations))
	, ChunkReferenceTracker(InChunkReferenceTracker)
	, InstallerError(InInstallerError)
	, InstallerAnalytics(InInstallerAnalytics)
	, MessagePump(InMessagePump)
	, FileConstructorStat(InFileConstructorStat)
	, TotalJobSize(0)
	, ByteProcessed(0)
	, RequiredDiskSpace(0)
	, AvailableDiskSpace(0)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FileConstructor_ctor);

	BackingStore.Reset(new FChunkBackingStore(this, Configuration.InstallDirectory, BackingStoreStats));

	// Count initial job size
	const int32 ConstructListNum = Configuration.ConstructList.Num();
	ConstructionStack.Reserve(ConstructListNum);
	ConstructionStack.AddDefaulted(ConstructListNum);

	// Track when we will complete files in the reference chain.
	int32 CurrentPosition = 0;
	FileCompletionPositions.Reserve(ConstructListNum);

	// The first index after the file is complete.
	TMap<FString, int32> FileRetirementPositions;

	for (int32 ConstructListIdx = 0; ConstructListIdx < ConstructListNum ; ++ConstructListIdx)
	{
		const FString& ConstructListElem = Configuration.ConstructList[ConstructListIdx];
		const FFileManifest* FileManifest = Configuration.ManifestSet->GetNewFileManifest(ConstructListElem);
		if (FileManifest)
		{
			TotalJobSize += FileManifest->FileSize;
		
			// We will be advancing the chunk reference tracker by this many chunks.
			int32 AdvanceCount = FileManifest->ChunkParts.Num();
			CurrentPosition += AdvanceCount;

			FileCompletionPositions.Add(CurrentPosition);

			FileRetirementPositions.Add(ConstructListElem, CurrentPosition);
		}

		ConstructionStack[(ConstructListNum - 1) - ConstructListIdx] = ConstructListElem;
	}

	// Let the install source know when we're going to be deleting their sources.
	if (InstallSource)
	{
		InstallSource->SetFileRetirementPositions(MoveTemp(FileRetirementPositions));	
	}

	WriteBuffers[0].Reserve(WriteBufferSize);
	WriteBuffers[1].Reserve(WriteBufferSize);

	//
	// Create the threads we are allowed to.
	//
	bool bHasInstallSource = InstallSource && InstallSource->GetAvailableChunks().Num() != 0;
	bHasChunkDbSource = ChunkDbSource->GetAvailableChunks().Num() != 0;
	
	// For now always create a write thread.
	int32 ThreadCount = 1;
	WriteThreadIndex = 0;

	// Default everything to running synchronously.
	for (int8& ThreadAssignment : ThreadAssignments)
	{
		ThreadAssignment = -1;
	}

	// For now we have to strictly assign jobs to threads so that we don't accidentally
	// hit the same file handle on multiple threads. Once we have proper ReadAtOffset support
	// we can go nuts (and just use UE::Tasks)
	// LONGTERM try using UE::Pipe and just blasting everything on tasks?
	if (bHasInstallSource)
	{
		ThreadAssignments[EConstructorChunkLocation::Install] = ThreadCount;
		ThreadCount++;
	}
	if (bHasChunkDbSource)
	{
		ThreadAssignments[EConstructorChunkLocation::ChunkDb] = ThreadCount;
		ThreadCount++;
	}

	
	WakeUpDispatchThreadEvent = FPlatformProcess::GetSynchEventFromPool();
	CloudSource->SetWakeupFunction([WakeUpDispatchThreadEvent = WakeUpDispatchThreadEvent]()
		{
			WakeUpDispatchThreadEvent->Trigger();
		}
	);

	// Preallocate the arrays so we don't get any movement.
	Threads.SetNum(ThreadCount);
	ThreadWakeups.SetNum(ThreadCount);
	ThreadCompleteEvents.SetNum(ThreadCount);
	ThreadJobPostingLocks.SetNum(ThreadCount); // Default init is fine for these.
	ThreadJobPostings.SetNum(ThreadCount);  // Default init is fine for these.

	for (int32 ThreadIndex = 0; ThreadIndex < ThreadCount; ThreadIndex++)
	{
		Threads[ThreadIndex] = Configuration.SharedContext->CreateThread();
		ThreadWakeups[ThreadIndex] = FPlatformProcess::GetSynchEventFromPool();
		ThreadCompleteEvents[ThreadIndex] = FPlatformProcess::GetSynchEventFromPool();

		Threads[ThreadIndex]->RunTask([this, ThreadIndex]() { GenericThreadFn(ThreadIndex); });
	}

}

FBuildPatchFileConstructor::~FBuildPatchFileConstructor()
{
	// Wait for threads to shut down.
	Abort();
	
	
	for (int32 ThreadIndex = 0; ThreadIndex < Threads.Num(); ThreadIndex++)
	{
		ThreadCompleteEvents[ThreadIndex]->Wait();
	}

	for (int32 ThreadIndex = 0; ThreadIndex < Threads.Num(); ThreadIndex++)
	{
		FPlatformProcess::ReturnSynchEventToPool(ThreadWakeups[ThreadIndex]);
		FPlatformProcess::ReturnSynchEventToPool(ThreadCompleteEvents[ThreadIndex]);
		Configuration.SharedContext->ReleaseThread(Threads[ThreadIndex]);
	}

	FPlatformProcess::ReturnSynchEventToPool(WakeUpDispatchThreadEvent);
	WakeUpDispatchThreadEvent = nullptr;
}

void FBuildPatchFileConstructor::SetPaused(bool bInIsPaused)
{
	bool bWasPaused = bIsPaused.AtomicSet(bInIsPaused);
	if (bWasPaused && !bInIsPaused)
	{
		// If we unpaused, the dispatch thread might be waiting in an event for us
		// to tell it to unpark.
		WakeUpDispatchThreadEvent->Trigger();
	}
}

void FBuildPatchFileConstructor::Abort()
{
	bool bAlreadyAborted = bShouldAbort.AtomicSet(true);

	UE_LOG(LogBuildPatchServices, Verbose, TEXT("Issuing abort (previously aborted: %d)"), bAlreadyAborted)

	if (bAlreadyAborted)
	{
		return;
	}

	// Make sure to wake up any threads that might be parked so they can bail.
	WakeUpDispatchThreadEvent->Trigger();
	
	for (int32 ThreadIndex = 0; ThreadIndex < Threads.Num(); ThreadIndex++)
	{
		ThreadWakeups[ThreadIndex]->Trigger();
	}

}

void FBuildPatchFileConstructor::SetChunkLocation(const FGuid& InGuid, EConstructorChunkLocation InNewLocation)
{
	// NOTE - reentrant. We assume a) that ChunkLocations is filled before threading
	// and that b) no guids are used across concurrent actions.
	EConstructorChunkLocation* Location = ChunkLocations.Find(InGuid);
	if (!Location)
	{
		UE_LOG(LogBuildPatchServices, Error, TEXT("Consistency failure: setting chunk location for non existent chunk %s"), *WriteToString<40>(InGuid));
	}
	else
	{
		if (*Location != EConstructorChunkLocation::Cloud &&
			InNewLocation == EConstructorChunkLocation::Cloud)
		{
			uint64 ChunkSize = Configuration.ManifestSet->GetDownloadSize(InGuid);

			UE_LOG(LogBuildPatchServices, VeryVerbose, TEXT("Migrating chunk to cloud: %s, %llu bytes"), *WriteToString<40>(InGuid), ChunkSize);

			DownloadRequirementLock.Lock();
			DownloadRequirement += ChunkSize;
			CloudSource->PostRequiredByteCount(DownloadRequirement);
			DownloadRequirementLock.Unlock();
		}

		*Location = InNewLocation;
	}
}

void FBuildPatchFileConstructor::QueueGenericThreadTask(int32 ThreadIndex, IConstructorChunkSource::FRequestProcessFn&& Task)
{
	// No thread for this task - run synchronously
	if (ThreadIndex == -1 || ThreadIndex >= Threads.Num())
	{
		Task(false);
		WakeUpDispatchThreadEvent->Trigger();
		return;
	}

	bool bPosted = false;
	ThreadJobPostingLocks[ThreadIndex].Lock();
	if (!bShouldAbort)
	{
		ThreadJobPostings[ThreadIndex].Add(MoveTemp(Task));
		bPosted = true;
	}
	ThreadJobPostingLocks[ThreadIndex].Unlock();
	ThreadWakeups[ThreadIndex]->Trigger();

	if (!bPosted)
	{
		// This means we aborted during the queue - make sure to run
		Task(true);
	}
}


void FBuildPatchFileConstructor::GenericThreadFn(int32 ThreadIndex)
{
	for (;;)
	{
		ThreadWakeups[ThreadIndex]->Wait();

		TArray<IConstructorChunkSource::FRequestProcessFn> GrabbedJobs;
		
		{
			ThreadJobPostingLocks[ThreadIndex].Lock();
			GrabbedJobs = MoveTemp(ThreadJobPostings[ThreadIndex]);
			ThreadJobPostingLocks[ThreadIndex].Unlock();
		}

		if (bShouldAbort)
		{
			for (IConstructorChunkSource::FRequestProcessFn& AbortJob : GrabbedJobs)
			{
				AbortJob(true);
			}
			WakeUpDispatchThreadEvent->Trigger();
			break;
		}

		for (IConstructorChunkSource::FRequestProcessFn& Job : GrabbedJobs)
		{
			Job(false);
		}

		WakeUpDispatchThreadEvent->Trigger();
	}

	ThreadCompleteEvents[ThreadIndex]->Trigger();
}

void FBuildPatchFileConstructor::Run()
{
	FileConstructorStat->OnTotalRequiredUpdated(TotalJobSize);

	DownloadRequirement = 0;
	for (const TPair<FGuid, EConstructorChunkLocation>& ChunkLocation : ChunkLocations)
	{
		if (ChunkLocation.Value == EConstructorChunkLocation::Cloud)
		{
			DownloadRequirement += Configuration.ManifestSet->GetDownloadSize(ChunkLocation.Key);
		}
	}
	CloudSource->PostRequiredByteCount(DownloadRequirement);

	// Check for resume data, we need to also look for a legacy resume file to use instead in case we are resuming from an install of previous code version.
	const FString LegacyResumeDataFilename = Configuration.StagingDirectory / TEXT("$resumeData");
	const FString ResumeDataFilename = Configuration.MetaDirectory / TEXT("$resumeData");
	const bool bHasLegacyResumeData = FileSystem->FileExists(*LegacyResumeDataFilename);
	// If we find a legacy resume data file, lets move it first.
	if (bHasLegacyResumeData)
	{
		FileSystem->MoveFile(*ResumeDataFilename, *LegacyResumeDataFilename);
	}
	FResumeData ResumeData(FileSystem, Configuration.ManifestSet, Configuration.StagingDirectory, ResumeDataFilename);

	// Remove incompatible files
	if (ResumeData.bHasResumeData)
	{
		for (const FString& FileToConstruct : Configuration.ConstructList)
		{
			ResumeData.CheckFile(FileToConstruct);
			const bool bFileIncompatible = ResumeData.FilesIncompatible.Contains(FileToConstruct);
			if (bFileIncompatible)
			{
				GLog->Logf(TEXT("FBuildPatchFileConstructor: Deleting incompatible stage file %s"), *FileToConstruct);
				FileSystem->DeleteFile(*(Configuration.StagingDirectory / FileToConstruct));
			}
		}
	}

	// Save for started versions
	TSet<FString> ResumeIds;
	const bool bCheckLegacyIds = false;

	Configuration.ManifestSet->GetInstallResumeIds(ResumeIds, bCheckLegacyIds);
	ResumeData.SaveOut(ResumeIds);

	// Start resume progress at zero or one.
	FileConstructorStat->OnResumeStarted();

	// While we have files to construct, run.
	FString FileToConstruct;
	while (GetFileToConstruct(FileToConstruct) && !bShouldAbort)
	{
		// Get the file manifest.
		const FFileManifest* FileManifest = Configuration.ManifestSet->GetNewFileManifest(FileToConstruct);
		bool bFileSuccess = FileManifest != nullptr;
		if (bFileSuccess)
		{
			const int64 FileSize = FileManifest->FileSize;
			FileConstructorStat->OnFileStarted(FileToConstruct, FileSize);

			// Check resume status for this file.
			const bool bFilePreviouslyComplete = ResumeData.FilesCompleted.Contains(FileToConstruct);
			const bool bFilePreviouslyStarted = ResumeData.FilesStarted.Contains(FileToConstruct);

			// Construct or skip the file.
			if (bFilePreviouslyComplete)
			{
				bFileSuccess = true;
				CountBytesProcessed(FileSize);
				GLog->Logf(TEXT("FBuildPatchFileConstructor: Skipping completed file %s"), *FileToConstruct);
				// Go through each chunk part, and dereference it from the reference tracker.
				for (const FChunkPart& ChunkPart : FileManifest->ChunkParts)
				{
					bFileSuccess = ChunkReferenceTracker->PopReference(ChunkPart.Guid) && bFileSuccess;
				}
			}
			else
			{
				bFileSuccess = ConstructFileFromChunks(FileToConstruct, *FileManifest, bFilePreviouslyStarted);
			}
		}
		else
		{
			// Only report or log if the first error
			if (InstallerError->HasError() == false)
			{
				InstallerAnalytics->RecordConstructionError(FileToConstruct, INDEX_NONE, TEXT("Missing File Manifest"));
				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Missing file manifest for %s"), *FileToConstruct);
			}
			// Always set
			InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::MissingFileInfo);
		}

		if (bFileSuccess)
		{
			// If we are destructive, remove the old file.
			if (Configuration.InstallMode == EInstallMode::DestructiveInstall)
			{
				const bool bRequireExists = false;
				const bool bEvenReadOnly = true;
				FString FileToDelete = Configuration.InstallDirectory / FileToConstruct;
				FPaths::NormalizeFilename(FileToDelete);
				FPaths::CollapseRelativeDirectories(FileToDelete);
				if (FileSystem->FileExists(*FileToDelete))
				{
					bool bHarvestSuccess = true;
					if (InstallSource)
					{
						UE_LOG(LogBuildPatchServices, Verbose, TEXT("Harvesting source: %s"), *FileToDelete);

						TRACE_CPUPROFILER_EVENT_SCOPE(Harvest);
						// We need to grab any chunks from install sources that are no longer available.
						// Anything that's already been loaded is already placed into the memory store appropriately,
						// but anything that _hasn't_ needs to be pulled out.	
						TSet<FGuid> FileChunks;
						InstallSource->GetChunksForFile(FileToDelete, FileChunks);

						struct FNeededChunk
						{
							FGuid Id;
							int32 LastUsageIndex;
							int32 NextUsageIndex;
							int32 ChunkSize;
						};

						TArray<FNeededChunk> ChunksFromFileWeNeed;

						int32 CurrentUsageIndex = ChunkReferenceTracker->GetCurrentUsageIndex();
						for (const FGuid& FileChunk : FileChunks)
						{
							EConstructorChunkLocation* Location = ChunkLocations.Find(FileChunk);
							if (Location && *Location == EConstructorChunkLocation::Install)
							{
								int32 LastUsageIndex = 0;
								int32 NextUsageIndex = ChunkReferenceTracker->GetNextUsageForChunk(FileChunk, LastUsageIndex);

								if (NextUsageIndex == -1 ||
									LastUsageIndex < CurrentUsageIndex)
								{
									// The chunk is no longer needed
									*Location = EConstructorChunkLocation::Retired;
									continue;
								}

								int32 ChunkSize = Configuration.ManifestSet->GetChunkInfo(FileChunk)->WindowSize;

								ChunksFromFileWeNeed.Add({FileChunk, LastUsageIndex, NextUsageIndex, ChunkSize});
							}
						}

						if (ChunksFromFileWeNeed.Num())
						{
							// Try to load all the chunks that are about to go away. If it fails we don't particularly
							// care since we would have fallen back to cloud anyway.

							// There's some care here - if we just kick off a ton of reads, all those backing store
							// entries are locked during the reads so we have to allocate space and can't page anything
							// out. This is fine if we can load the whole file, but under constrained memory we want to
							// only keep stuff that's going to get used soon - so we load the stuff we _aren't_ going to use
							// soon so it can get paged out. Then we load in batches so we can release the locks and let them
							// page out. 
							// LONGTERM - detect this condition and write directly to the disk backing store? Ideally this
							// would be something we can retain across restarts as right now any harvested chunks get lost
							// on abort and cause a download from the cloud source (not chunkdb!)
							Algo::SortBy(ChunksFromFileWeNeed, &FNeededChunk::NextUsageIndex, TGreater<int32>());

							constexpr int32 HarvestBatchSize = 16 << 20; // 16 MB

							for (int32 ChunkIndex = 0; ChunkIndex < ChunksFromFileWeNeed.Num();)
							{
								int32 BatchSize = 0;
								int32 ChunkEndIndex = ChunkIndex + 1;
								for (; ChunkEndIndex < ChunksFromFileWeNeed.Num(); ChunkEndIndex++)
								{
									if (BatchSize + ChunksFromFileWeNeed[ChunkEndIndex].ChunkSize > HarvestBatchSize)
									{
										break;
									}
									BatchSize += ChunksFromFileWeNeed[ChunkEndIndex].ChunkSize;
								}

								PendingHarvestRequests.store(ChunkEndIndex - ChunkIndex, std::memory_order_release);
								
								for (int32 DispatchIndex = ChunkIndex; DispatchIndex < ChunkEndIndex; DispatchIndex++)
								{
									FNeededChunk& Chunk = ChunksFromFileWeNeed[DispatchIndex];

									SetChunkLocation(Chunk.Id, EConstructorChunkLocation::Memory);

									FMutableMemoryView Destination = BackingStore->ReserveAndLockEntry(Chunk.Id, Chunk.ChunkSize, Chunk.LastUsageIndex);
									if (Destination.GetSize() == 0)
									{
										// Call the completion function so we decrement the request count,
										// but this is a consistency failure so we can't use the results.
										ChunkHarvestCompletedFn(Chunk.Id, false, false, 0);
										bHarvestSuccess = false;
									}

									IConstructorChunkSource::FRequestProcessFn HarvestFn = InstallSource->CreateRequest(Chunk.Id, Destination, 0, IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateRaw(this, &FBuildPatchFileConstructor::ChunkHarvestCompletedFn));
									
									HarvestFn(false);
								}

								// The read is synchronous but the verification is not, so we still need to do the wait.
								{
									TRACE_CPUPROFILER_EVENT_SCOPE(HarvestWait);
									WakeUpDispatchThreadEvent->Wait();
								}
							
								if (bHarvestSuccess)
								{
									// Unlock any memory store entries
									for (int32 DispatchIndex = ChunkIndex; DispatchIndex < ChunkEndIndex; DispatchIndex++)
									{
										// The read could have failed - in which case the location was switched to cloud from Memory.
										// We handle this here so we don't have to deal with synchronization in the completion function.
										if (ChunkLocations[ChunksFromFileWeNeed[DispatchIndex].Id] == EConstructorChunkLocation::Cloud)
										{
											if (!BackingStore->DereserveHarvestingEntry(ChunksFromFileWeNeed[DispatchIndex].Id))
											{
												bHarvestSuccess = false;
											}
										}
										else
										{
											if (!BackingStore->CommitAndReleaseEntry(ChunksFromFileWeNeed[DispatchIndex].Id))
											{
												bHarvestSuccess = false;
											}
										}
									}
								}
								
								if (bHarvestSuccess)
								{
									bHarvestSuccess = BackingStore->CheckNoLocks(true);
								}
								
								ChunkIndex = ChunkEndIndex;

								if (bShouldAbort || !bHarvestSuccess)
								{
									break;
								}
							}
						} // end if we need to harvest

					} // end if install source exists.

					if (!bHarvestSuccess)
					{
						Abort();
						InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::InternalConsistencyFailure);
					}

					OnBeforeDeleteFile().Broadcast(FileToDelete);
					{
						// This can take forever due to file system filters
						TRACE_CPUPROFILER_EVENT_SCOPE(Delete);
						IFileManager::Get().Delete(*FileToDelete, bRequireExists, bEvenReadOnly);
					}
				}
			}
		}
		else
		{
			// This will only record and log if a failure was not already registered.
			Abort();
			InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::UnknownFail);
			UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Failed to build %s "), *FileToConstruct);
		}
		FileConstructorStat->OnFileCompleted(FileToConstruct, bFileSuccess);

		// Wait while paused.
		FileConstructorHelpers::WaitWhilePaused(bIsPaused, bShouldAbort);
	}

	// Mark resume complete if we didn't have work to do.
	if (!bIsDownloadStarted)
	{
		FileConstructorStat->OnResumeCompleted();
	}
	FileConstructorStat->OnConstructionCompleted();
}

uint64 FBuildPatchFileConstructor::GetRequiredDiskSpace()
{
	return RequiredDiskSpace.load(std::memory_order_relaxed);
}

uint64 FBuildPatchFileConstructor::GetAvailableDiskSpace()
{
	return AvailableDiskSpace.load(std::memory_order_relaxed);
}

FBuildPatchFileConstructor::FOnBeforeDeleteFile& FBuildPatchFileConstructor::OnBeforeDeleteFile()
{
	return BeforeDeleteFileEvent;
}

void FBuildPatchFileConstructor::CountBytesProcessed( const int64& ByteCount )
{
	ByteProcessed += ByteCount;
	FileConstructorStat->OnProcessedDataUpdated(ByteProcessed);
}

bool FBuildPatchFileConstructor::GetFileToConstruct(FString& Filename)
{
	FScopeLock Lock(&ThreadLock);
	const bool bFileAvailable = ConstructionStack.Num() > 0;
	if (bFileAvailable)
	{
		Filename = ConstructionStack.Pop(EAllowShrinking::No);
	}
	return bFileAvailable;
}

int64 FBuildPatchFileConstructor::GetRemainingBytes()
{
	FScopeLock Lock(&ThreadLock);
	return Configuration.ManifestSet->GetTotalNewFileSize(ConstructionStack);
}

uint64 FBuildPatchFileConstructor::CalculateInProgressDiskSpaceRequired(const FFileManifest& InProgressFileManifest, uint64 InProgressFileAmountWritten)
{
	if (Configuration.InstallMode == EInstallMode::DestructiveInstall)
	{
		// The simplest method will be to run through each high level file operation, tracking peak disk usage delta.

		// We know we need enough space to finish writing this file
		uint64 RemainingThisFileSpace = InProgressFileManifest.FileSize - InProgressFileAmountWritten;
		
		int64 DiskSpaceDeltaPeak = RemainingThisFileSpace;
		int64 DiskSpaceDelta = RemainingThisFileSpace;

		// Then we move this file over.
		{
			const FFileManifest* OldFileManifest = Configuration.ManifestSet->GetCurrentFileManifest(InProgressFileManifest.Filename);
			if (OldFileManifest)
			{
				DiskSpaceDelta -= OldFileManifest->FileSize;
			}

			// We've already accounted for the new file above, so we could be pretty negative if we resumed the file
			// almost at the end and had an existing file we're deleting.
		}

		// Loop through all files to be made next, in order.
		for (int32 ConstructionStackIdx = ConstructionStack.Num() - 1; ConstructionStackIdx >= 0; --ConstructionStackIdx)
		{
			const FString& FileToConstruct = ConstructionStack[ConstructionStackIdx];
			const FFileManifest* NewFileManifest = Configuration.ManifestSet->GetNewFileManifest(FileToConstruct);
			const FFileManifest* OldFileManifest = Configuration.ManifestSet->GetCurrentFileManifest(FileToConstruct);
			// First we would need to make the new file.
			DiskSpaceDelta += NewFileManifest->FileSize;
			if (DiskSpaceDeltaPeak < DiskSpaceDelta)
			{
				DiskSpaceDeltaPeak = DiskSpaceDelta;
			}
			// Then we can remove the current existing file.
			if (OldFileManifest)
			{
				DiskSpaceDelta -= OldFileManifest->FileSize;
			}
		}
		return DiskSpaceDeltaPeak;
	}
	else
	{
		// When not destructive, we always stage all new and changed files.
		uint64 RemainingFilesSpace = Configuration.ManifestSet->GetTotalNewFileSize(ConstructionStack);
		uint64 RemainingThisFileSpace = InProgressFileManifest.FileSize - InProgressFileAmountWritten;
		return RemainingFilesSpace + RemainingThisFileSpace;
	}
}

uint64 FBuildPatchFileConstructor::CalculateDiskSpaceRequirementsWithDeleteDuringInstall(const TArray<FString>& InBackwardsFilesLeftToConstruct)
{
	if (ChunkDbSource == nullptr)
	{
		// invalid use.
		return 0;
	}

	// These are the sizes at after each file that we _started_ with. This is the size after retirement for the
	// file at those positions.
	TArray<uint64> ChunkDbSizesAtPosition;
	uint64 TotalChunkDbSize = ChunkDbSource->GetChunkDbSizesAtIndexes(FileCompletionPositions, ChunkDbSizesAtPosition);

	// Strip off the files we've completed.
	int32 CompletedFileCount = Configuration.ConstructList.Num() - InBackwardsFilesLeftToConstruct.Num();

	// Since we are called after the first file is popped (but before it's actually done), we have one less completed.
	CompletedFileCount--;

	uint64 MaxDiskSize = FBuildPatchUtils::CalculateDiskSpaceRequirementsWithDeleteDuringInstall(
		Configuration.ConstructList, CompletedFileCount, Configuration.ManifestSet, ChunkDbSizesAtPosition, TotalChunkDbSize);

	// Strip off the data we already have on disk.
	uint64 PostDlSize = 0;
	if (MaxDiskSize > TotalChunkDbSize)
	{
		PostDlSize = MaxDiskSize - TotalChunkDbSize;
	}

	return PostDlSize;
}

struct FBatchState;
struct FRequestInfo
{
	struct FRequestSplat
	{
		int32 DestinationOffset;
		int32 OffsetInChunk;
		int32 BytesToCopy;
	};

	FGuid Guid;

	// We can do a lot of shortcuts if we are working with the entire chunk
	int32 ChunkSize = 0;

	// We could request the same guid multiple times
	// for the same buffer... in this case we want one
	// request but we need to remember to splat it
	// afterwards.
	TArray<FRequestSplat, TInlineAllocator<1>> Splats;
	
	// The read goes here - this is usually directly into the write buffer,
	// but we might need to duplicate out of this (and this might be memory
	// store owned if we don't use the whole chunk)
	FMutableMemoryView ReadBuffer;

	FBatchState* Batch = nullptr;

	// Splats offset into this.
	FMutableMemoryView DestinationBuffer;

	// We can only read direct in some cases.
	bool bReadIntoMemoryStore = false;

	// Never save back to memory store if it came from it.
	bool bSourceIsMemoryStore = false;
	bool bAborted = false;
	bool bFailedToRead = false;
	bool bLaunchedFallback = false;

	int32 ChunkUnavailableAt = TNumericLimits<int32>::Max();
};


struct FBatchState
{
	int32_t BatchId = 0;

	TMap<FGuid, FRequestInfo> Requests;			
	std::atomic_int32_t PendingRequestCount = 0;
	std::atomic_int32_t FailedRequestCount = 0;			

	int32 BatchIndex = 0;
	EConstructionError Error = EConstructionError::None;
	FGuid ErrorContextGuid;

	int32 StartChunkFileIndex = 0;
	int32 ChunkCount = 0;

	bool bNeedsWrite = false;

	bool bIsReading = false;

	bool BufferIsAvailableForRead() const { return !bIsWriting && !bIsReading && !bNeedsWrite; }

	bool bIsWriting = false;

	// Set by the writing thread when the write completed prior to waking up the dispatch thread.
	std::atomic<bool> bIsFinished = true;
	
};

// Called from basically any thread.
void FBuildPatchFileConstructor::ChunkHarvestCompletedFn(const FGuid& Guid, bool bAborted, bool bFailedToRead, void* UserPtr)
{
	if (bFailedToRead)
	{
		// We tell the main thread this failed by setting the location since that's thread
		// safe.
		SetChunkLocation(Guid, EConstructorChunkLocation::Cloud);
	}

	if (PendingHarvestRequests.fetch_add(-1, std::memory_order_relaxed) == 1)
	{
		WakeUpDispatchThreadEvent->Trigger();
	}
}

// Called from basically any thread.
void FBuildPatchFileConstructor::RequestCompletedFn(const FGuid& Guid, bool bAborted, bool bFailedToRead, void* UserPtr)
{
	FRequestInfo* Request = (FRequestInfo*)UserPtr;
	Request->bAborted = bAborted;
	Request->bFailedToRead = bFailedToRead;

	// If failed but didn't abort and we haven't already kicked the fallback, kick the fallback
	if (!bAborted && bFailedToRead && !Request->bLaunchedFallback)
	{		
		Request->bLaunchedFallback = true;
		Request->bFailedToRead = false;

		// We couldn't read the expected source. This means we need to fall back to the cloud source.

		// This should be safe because the values already exist in the map and we only
		// ever have 1 request for a Guid active at one time. However if we've already read into the
		// memory store then it's already updated to memory which is where the cloud source will read
		// it to. If it's not reading into the memory store, then we need to remember to grab it
		// from the cloud next time.
		if (!Request->bReadIntoMemoryStore)
		{
			SetChunkLocation(Request->Guid, EConstructorChunkLocation::Cloud);
		}
		else
		{
			// Normally SetChunkLocation will update the download amount, but we aren't actually
			// changing the chunk's location since it's going into the memory store. We do still
			// need to tell the user about the download requirement though:
			uint64 ChunkSize = Configuration.ManifestSet->GetDownloadSize(Guid);

			DownloadRequirementLock.Lock();
			DownloadRequirement += ChunkSize;
			CloudSource->PostRequiredByteCount(DownloadRequirement);
			DownloadRequirementLock.Unlock();

		}

		if (bHasChunkDbSource)
		{
			// Only send this message if we have chunk dbs. The theory is if they don't have chunkdbs then they are expecting
			// chunks to download from the cloud. If they provide chunkdbs then they are surprised when chunks come from the cloud.
			MessagePump->SendMessage({FGenericMessage::EType::CloudSourceUsed, Guid});
		}

		QueueGenericThreadTask(ThreadAssignments[EConstructorChunkLocation::Cloud], CloudSource->CreateRequest(
			Request->Guid, 
			Request->ReadBuffer, 
			Request,
			IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateRaw(this, &FBuildPatchFileConstructor::RequestCompletedFn)));
	}
	else
	{
		if (bFailedToRead)
		{
			Request->Batch->FailedRequestCount.fetch_add(1, std::memory_order_relaxed);
		}
		else if (!bAborted)
		{
			uint64 TotalToDestinationBuffer = 0;

			if (Request->bReadIntoMemoryStore)
			{
				// If the read went to memory, we need to copy splats. Otherwise it was a single
				// direct read so do nothing.
				TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_Splats);
				for (const FRequestInfo::FRequestSplat& Splat : Request->Splats)
				{
					FMemory::Memcpy(
						(uint8*)Request->DestinationBuffer.GetData() + Splat.DestinationOffset,
						(uint8*)Request->ReadBuffer.GetData() + Splat.OffsetInChunk,
						Splat.BytesToCopy);
					TotalToDestinationBuffer += Splat.BytesToCopy;
				}
			}
			else
			{
				// Direct means 1 splat
				TotalToDestinationBuffer += Request->Splats[0].BytesToCopy;
			}

			FileProgressLock.Lock();
			FileProgress += TotalToDestinationBuffer;
			FileProgressLock.Unlock();
		}
		
		if (Request->Batch->PendingRequestCount.fetch_add(-1, std::memory_order_relaxed) == 1)
		{
			Request->Batch->bIsFinished.store(true, std::memory_order_release);
			WakeUpDispatchThreadEvent->Trigger();
		}
	}
}

// Return a function that writes the data for the batch to the given file.
IConstructorChunkSource::FRequestProcessFn FBuildPatchFileConstructor::CreateWriteRequest(FArchive* File, FBatchState& Batch)
{
	return [this, File, Batch = &Batch](bool bIsAbort)
	{
		if (bIsAbort)
		{
			return;
		}

		TArray<uint8>& WriteBuffer = WriteBuffers[Batch->BatchIndex];

		// Manage write limits.
		if (bStallWhenFileSystemThrottled)
		{
			int64 AvailableBytes = FileSystem->GetAllowedBytesToWriteThrottledStorage(*File->GetArchiveName());
			while (WriteBuffer.Num() > AvailableBytes)
			{
				UE_LOG(LogBuildPatchServices, Display, TEXT("Avaliable write bytes to write throttled storage exhausted (%s).  Sleeping %ds.  Bytes needed: %u, bytes available: %lld")
					, *File->GetArchiveName(), SleepTimeWhenFileSystemThrottledSeconds, WriteBuffer.Num(), AvailableBytes);
				FPlatformProcess::Sleep(SleepTimeWhenFileSystemThrottledSeconds);
				AvailableBytes = FileSystem->GetAllowedBytesToWriteThrottledStorage(*File->GetArchiveName());

				if (bShouldAbort)
				{
					return;
				}
			}
		}

		FileConstructorStat->OnBeforeWrite();
		ISpeedRecorder::FRecord ActivityRecord;
		ActivityRecord.CyclesStart = FStatsCollector::GetCycles();
		
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WriteThread_Serialize)
			File->Serialize(WriteBuffer.GetData(), WriteBuffer.Num());
		}

		ActivityRecord.Size = WriteBuffer.Num();
		ActivityRecord.CyclesEnd = FStatsCollector::GetCycles();
		FileConstructorStat->OnAfterWrite(ActivityRecord);
		
		Batch->bIsFinished.store(true, std::memory_order_release);
	};
}
					

// Always called on Constructor thread.
void FBuildPatchFileConstructor::CompleteReadBatch(const FFileManifest& FileManifest, FBatchState& Batch)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_CompleteRead);

	if (Batch.Error == EConstructionError::None && Batch.FailedRequestCount.load(std::memory_order_acquire))
	{
		Batch.Error = EConstructionError::MissingChunk;
	}

	UE_LOG(LogBuildPatchServices, Verbose, TEXT("Completing ReadBatch: %d"), Batch.BatchId);

	// We have to copy the memory source chunks after the reads are done
	// because if we have two buffer's reads queued, the first one could be
	// filling the memory source. If we copy these after we are done, we guarantee
	// that the previous buffer has completed its reads so we know we are
	// working with valid memory.
	if (Batch.Error == EConstructionError::None)
	{
		for (TPair<FGuid, FRequestInfo>& RequestPair : Batch.Requests)
		{					
			FRequestInfo& Request = RequestPair.Value;

			if (Request.bSourceIsMemoryStore)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_DirectCopy);
				// Just copy what we need directly.
				FMemoryView ChunkData = BackingStore->GetViewForChunk(Request.Guid);
				bool bFailedToGetChunk = ChunkData.GetSize() == 0;

				if (!bFailedToGetChunk)
				{
					uint64 TotalToDestinationBuffer = 0;
					for (const FRequestInfo::FRequestSplat& Splat : Request.Splats)
					{
						FMemory::Memcpy(
							(uint8*)Request.DestinationBuffer.GetData() + Splat.DestinationOffset,
							(uint8*)ChunkData.GetData() + Splat.OffsetInChunk,
							Splat.BytesToCopy);
						TotalToDestinationBuffer += Splat.BytesToCopy;
					}

					FileProgressLock.Lock();
					FileProgress += TotalToDestinationBuffer;
					FileProgressLock.Unlock();
				}
				else
				{
					Batch.Error = EConstructionError::MissingChunk;
					Batch.ErrorContextGuid = Request.Guid;
				}

				// Mark that we're done with the memory so it can get evicted if necessary.
				if (!BackingStore->ReleaseEntry(Request.Guid))
				{
					Batch.Error = EConstructionError::InternalConsistencyError;
					Batch.ErrorContextGuid = Request.Guid;
				}
			}
			else if (Request.bReadIntoMemoryStore)
			{
				// Commit the read so the memory store knows its safe to evict if necessary.
				if (!BackingStore->CommitAndReleaseEntry(Request.Guid))
				{
					Batch.Error = EConstructionError::InternalConsistencyError;
					Batch.ErrorContextGuid = Request.Guid;
				}
			}
		}
	}

	if (Batch.Error == EConstructionError::None)
	{
		// Retire the chunks we've used. This has to be in order 
		for (int32 i = 0; i < Batch.ChunkCount; i++)
		{
			if (!ChunkReferenceTracker->PopReference(FileManifest.ChunkParts[Batch.StartChunkFileIndex + i].Guid))
			{
				Batch.Error = EConstructionError::TrackingError;
				Batch.ErrorContextGuid = FileManifest.ChunkParts[Batch.StartChunkFileIndex + i].Guid;
			}
		}
	}

	if (Batch.Error == EConstructionError::None)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_MemRetire);
		// Has to be after the splats because this might free the memory we need!				
		if (!BackingStore->CheckRetirements(ChunkReferenceTracker->GetCurrentUsageIndex()))
		{
			Batch.Error = EConstructionError::InternalConsistencyError;
		}
	}
}

// Always called from Constructor thread
// This return -1 when we run into an error that requires stopping the installation.
// Note that there could be outstanding reads and we can no longer rely on the completion functions
// to wake up the dispatch thread (which we must run on), so we can't ever wait if this returns -1.
// Check Batch.Error for the error on -1 return.
int32 FBuildPatchFileConstructor::StartReadBatch(const FFileManifest& FileManifest, int32 StartFileChunkPartIndex, FBatchState& Batch)
{
	static std::atomic_int32_t UniqueBatchId = 1;

	Batch.Requests.Reset();
	Batch.BatchId = UniqueBatchId.fetch_add(1);
	Batch.StartChunkFileIndex = StartFileChunkPartIndex;


	int32 EndChunkIdx = StartFileChunkPartIndex;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_Count);
		uint32 BufferFillLevel = 0;
		for (; EndChunkIdx < FileManifest.ChunkParts.Num(); ++EndChunkIdx)
		{
			const FChunkPart& ChunkPart = FileManifest.ChunkParts[EndChunkIdx];
			if (ChunkPart.Size + BufferFillLevel > WriteBufferSize)
			{
				break;
			}

			FRequestInfo& Request = Batch.Requests.FindOrAdd(ChunkPart.Guid);
			Request.Guid = ChunkPart.Guid;
			Request.Batch = &Batch;
			Request.ChunkSize = Configuration.ManifestSet->GetChunkInfo(ChunkPart.Guid)->WindowSize;
			
			FRequestInfo::FRequestSplat& Splat = Request.Splats.AddDefaulted_GetRef();
			Splat.DestinationOffset = BufferFillLevel;
			Splat.OffsetInChunk = ChunkPart.Offset;
			Splat.BytesToCopy = ChunkPart.Size;
				
			BufferFillLevel += ChunkPart.Size;
		}

		WriteBuffers[Batch.BatchIndex].SetNumUninitialized(BufferFillLevel, EAllowShrinking::No);
	}

	Batch.ChunkCount = EndChunkIdx - StartFileChunkPartIndex;
	Batch.PendingRequestCount = Batch.Requests.Num();
	Batch.FailedRequestCount = 0;

	UE_LOG(LogBuildPatchServices, Verbose, TEXT("Starting ReadBatch: %d, Chunks=%d"), Batch.BatchId, Batch.ChunkCount);
	
	//
	// IMPORTANT!!!
	//
	// We MUST call the completion routine for each request here so that we can know
	// when all outstanding requests are done. If we bail early then we can't know when
	// all requests are done during cancelation/abort. If we hit a consistency error during then
	// we just need to call it with a failure.
	//
	for (TPair<FGuid, FRequestInfo>& RequestPair : Batch.Requests)
	{
		// Can come from:
		// -- memory. This chunk had already been loaded and we needed it again _after it's source expired_.
		// -- chunkdb. async IO + decompress
		// -- cloud. async download + decompress
		// -- disk. we ran out of memory store and had to dump to disk. async IO + maybe decompress
		// -- install. async IO

		// Note -- most chunks will be used more than once.

		// sources that expire: note that expired chunks can always be redownloaded via the cloud source
		//  -- cloud (they expire immediately, but can be redownloaded)
		//  -- install

		// We aren't necessarily using the whole chunk - e.g. if we are a small file, we'll only
		// be a tiny part of the chunk and the rest will need to be used by the next file. In this case
		// we have to read into a memory store destination so that it can be carried over into the
		// next file.


		FRequestInfo& Request = RequestPair.Value;
		Request.DestinationBuffer = MakeMemoryView(WriteBuffers[Batch.BatchIndex]);

		
		EConstructorChunkLocation* ChunkLocationPtr = ChunkLocations.Find(Request.Guid);
		if (ChunkLocationPtr == nullptr)
		{
			Batch.Error = EConstructionError::InternalConsistencyError;
			RequestCompletedFn(Request.Guid, true, false, &Request);
			continue;
		}
		EConstructorChunkLocation ChunkLocation = *ChunkLocationPtr;

		Request.bSourceIsMemoryStore = ChunkLocation == EConstructorChunkLocation::Memory;
		if (Request.bSourceIsMemoryStore)
		{
			// We copy after the reads are done since the memory might not be ready.
			// Make sure we don't evict it in the meantime
			if (!BackingStore->LockEntry(Request.Guid))
			{
				Batch.Error = EConstructionError::InternalConsistencyError;
				RequestCompletedFn(Request.Guid, true, false, &Request);
				continue;
			}
			RequestCompletedFn(Request.Guid, false, false, &Request);
		}
		else
		{
			IConstructorChunkSource* ThisChunkSource = nullptr;
			switch (ChunkLocation)
			{
				case EConstructorChunkLocation::Install: ThisChunkSource = InstallSource; break;
				case EConstructorChunkLocation::Cloud: ThisChunkSource = CloudSource; break;
				case EConstructorChunkLocation::ChunkDb: ThisChunkSource = ChunkDbSource; break;
				case EConstructorChunkLocation::Memory: /* already handled above */ break;
				case EConstructorChunkLocation::DiskOverflow: ThisChunkSource = (IConstructorChunkSource*)BackingStore.Get(); break;
			}

			if (ThisChunkSource == CloudSource)
			{
				// If we are already downloading from the cloud, then failures shouldn't try to 
				// fall back to the cloud.
				Request.bLaunchedFallback = true;

				if (bHasChunkDbSource)
				{
					// Only send this message if we have chunk dbs. The theory is if they don't have chunkdbs then they are expecting
					// chunks to download from the cloud. If they provide chunkdbs then they are surprised when chunks come from the cloud.
					MessagePump->SendMessage({FGenericMessage::EType::CloudSourceUsed, RequestPair.Value.Guid});
				}
			}

			// We need to kick a request. The question is whether we can request direct
			// or need to route through the memory store.
			int32 LastUsageIndex = 0;
			ChunkReferenceTracker->GetNextUsageForChunk(Request.Guid, LastUsageIndex);
			Request.ChunkUnavailableAt = ThisChunkSource->GetChunkUnavailableAt(Request.Guid);
				
			const bool bNeedsEntireChunk = Request.Splats.Num() == 1 && Request.Splats[0].BytesToCopy == Request.ChunkSize && Request.Splats[0].OffsetInChunk == 0;
			const bool bNeededAfterRetirement = LastUsageIndex >= Request.ChunkUnavailableAt;

			if (bNeedsEntireChunk && !bNeededAfterRetirement)
			{
				// Read direct.
				Request.ReadBuffer = MakeMemoryView((uint8*)Request.DestinationBuffer.GetData() + Request.Splats[0].DestinationOffset, Request.Splats[0].BytesToCopy);
			}
			else
			{
				// Route through memory store.
				Request.ReadBuffer = BackingStore->ReserveAndLockEntry(Request.Guid, Request.ChunkSize, LastUsageIndex);
				if (Request.ReadBuffer.GetSize() == 0)
				{
					Batch.Error = EConstructionError::InternalConsistencyError;
					RequestCompletedFn(Request.Guid, true, false, &Request);
					continue;
				}
				Request.bReadIntoMemoryStore = true;

				// Note that when we set this, the next batch read could want this chunk before its read is done.
				// Hence reads for memory sources are done _after_ reads are done, because we retire reads in order,
				// we then know this memory is populated.
				SetChunkLocation(RequestPair.Value.Guid, EConstructorChunkLocation::Memory);
			}
			

			IConstructorChunkSource::FRequestProcessFn RequestProcess = ThisChunkSource->CreateRequest(
				Request.Guid, 
				Request.ReadBuffer,
				(void*)&Request,
				IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateRaw(this, &FBuildPatchFileConstructor::RequestCompletedFn));
						
			QueueGenericThreadTask(ThreadAssignments[ChunkLocation], MoveTemp(RequestProcess));
		}
	}

	return EndChunkIdx;
}

void FBuildPatchFileConstructor::WakeUpDispatch()
{
	WakeUpDispatchThreadEvent->Trigger();
}

bool FBuildPatchFileConstructor::ConstructFileFromChunks(const FString& BuildFilename, const FFileManifest& FileManifest, bool bResumeExisting)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ConstructFileFromChunks);
	UE_LOG(LogBuildPatchServices, Verbose, TEXT("Starting File: %s"), *BuildFilename);

	bool bSuccess = true;

	FGuid ErrorContextGuid;
	EConstructionError ConstructionError = EConstructionError::None;

	FString NewFilename = Configuration.StagingDirectory / BuildFilename;

	// Calculate the hash as we write the data
	FSHA1 HashState;

	if (!FileManifest.SymlinkTarget.IsEmpty())
	{
#if PLATFORM_MAC
		bSuccess = symlink(TCHAR_TO_UTF8(*FileManifest.SymlinkTarget), TCHAR_TO_UTF8(*NewFilename)) == 0;
#else
		const bool bSymlinkNotImplemented = false;
		check(bSymlinkNotImplemented);
		bSuccess = false;
#endif
		return bSuccess;
	}

	// Check for resuming of existing file
	int64 StartPosition = 0;
	int32 StartChunkPart = 0;
	if (bResumeExisting)
	{
		// We have to read in the existing file so that the hash check can still be done.
		TUniquePtr<FArchive> NewFileReader(IFileManager::Get().CreateFileReader(*NewFilename));
		if (NewFileReader.IsValid())
		{
			// Start with a sensible buffer size for reading. 4 MiB.
			const int32 ReadBufferSize = 4 * 1024 * 1024;
			// Read buffer
			TArray<uint8> ReadBuffer;
			ReadBuffer.Empty(ReadBufferSize);
			ReadBuffer.SetNumUninitialized(ReadBufferSize);

			// Reuse the entire file. Previously this truncated to size - 1kb but that's unlikely to catch our actual
			// issue because its less than a sector size and makes it so that a graceful resume requires potentially retired
			// chunks.
			StartPosition = NewFileReader->TotalSize();

			// We'll also find the correct chunkpart to start writing from
			int64 ByteCounter = 0;
			for (int32 ChunkPartIdx = StartChunkPart; ChunkPartIdx < FileManifest.ChunkParts.Num() && !bShouldAbort; ++ChunkPartIdx)
			{
				const FChunkPart& ChunkPart = FileManifest.ChunkParts[ChunkPartIdx];
				const int64 NextBytePosition = ByteCounter + ChunkPart.Size;
				if (NextBytePosition <= StartPosition)
				{
					// Ensure buffer is large enough
					ReadBuffer.SetNumUninitialized(ChunkPart.Size, EAllowShrinking::No);
					ISpeedRecorder::FRecord ActivityRecord;
					// Read data for hash check
					FileConstructorStat->OnBeforeRead();
					ActivityRecord.CyclesStart = FStatsCollector::GetCycles();
					NewFileReader->Serialize(ReadBuffer.GetData(), ChunkPart.Size);
					ActivityRecord.CyclesEnd = FStatsCollector::GetCycles();
					ActivityRecord.Size = ChunkPart.Size;
					HashState.Update(ReadBuffer.GetData(), ChunkPart.Size);
					FileConstructorStat->OnAfterRead(ActivityRecord);
					// Count bytes read from file
					ByteCounter = NextBytePosition;
					// Set to resume from next chunk part
					StartChunkPart = ChunkPartIdx + 1;
					// Inform the reference tracker of the chunk part skip
					bSuccess = ChunkReferenceTracker->PopReference(ChunkPart.Guid) && bSuccess;
					CountBytesProcessed(ChunkPart.Size);
					FileConstructorStat->OnFileProgress(BuildFilename, NewFileReader->Tell());
					// Wait if paused
					FileConstructorHelpers::WaitWhilePaused(bIsPaused, bShouldAbort);
				}
				else
				{
					// No more parts on disk
					break;
				}
			}
			// Set start position to the byte we got up to
			StartPosition = ByteCounter;
			// Close file
			NewFileReader->Close();
		}
	}

	// If we haven't done so yet, make the initial disk space check. We do this after resume
	// so that we know how much to discount from our current file size.
	if (!bInitialDiskSizeCheck)
	{
		bInitialDiskSizeCheck = true;

		// Normal operation can just use the classic calculation
		uint64 LocalDiskSpaceRequired = CalculateInProgressDiskSpaceRequired(FileManifest, StartPosition);

		// If we are delete-during-install this gets more complicated because we'll be freeing up
		// space as we add.
		if (Configuration.bDeleteChunkDBFilesAfterUse)
		{
			LocalDiskSpaceRequired = CalculateDiskSpaceRequirementsWithDeleteDuringInstall(ConstructionStack);
		}

		uint64 LocalDiskSpaceAvailable = 0;
		{
			uint64 TotalSize = 0;
			uint64 AvailableSpace = 0;
			if (FPlatformMisc::GetDiskTotalAndFreeSpace(Configuration.InstallDirectory, TotalSize, AvailableSpace))
			{
				LocalDiskSpaceAvailable = AvailableSpace;
				BackingStore->SetDynamicDiskSpaceHeadroom(LocalDiskSpaceRequired);
			}
			else
			{
				BackingStore->DisableDynamicDiskSpaceHeadroom();
			}
		}

		UE_LOG(LogBuildPatchServices, Verbose, TEXT("Initial Disk Sizes: Required: %s Available: %s"), *FormatNumber(LocalDiskSpaceRequired), *FormatNumber(LocalDiskSpaceAvailable));

		AvailableDiskSpace.store(LocalDiskSpaceAvailable, std::memory_order_release);
		RequiredDiskSpace.store(LocalDiskSpaceRequired, std::memory_order_release);	

		if (!FileConstructorHelpers::CheckRemainingDiskSpace(Configuration.InstallDirectory, LocalDiskSpaceRequired, LocalDiskSpaceAvailable))
		{
			UE_LOG(LogBuildPatchServices, Error, TEXT("Out of HDD space. Needs %llu bytes, Free %llu bytes"), LocalDiskSpaceRequired, LocalDiskSpaceAvailable);
			InstallerError->SetError(
				EBuildPatchInstallError::OutOfDiskSpace,
				DiskSpaceErrorCodes::InitialSpaceCheck,
				0,
				BuildPatchServices::GetDiskSpaceMessage(Configuration.InstallDirectory, LocalDiskSpaceRequired, LocalDiskSpaceAvailable));
			return false;
		}
	}

	// Now we can make sure the chunk cache knows to start downloading chunks
	if (!bIsDownloadStarted)
	{
		bIsDownloadStarted = true;
		FileConstructorStat->OnResumeCompleted();
	}

	// Attempt to create the file
	ISpeedRecorder::FRecord ActivityRecord;
	FileConstructorStat->OnBeforeAdminister();
	ActivityRecord.CyclesStart = FStatsCollector::GetCycles();
	TUniquePtr<FArchive> NewFile = FileSystem->CreateFileWriter(*NewFilename, bResumeExisting ? EWriteFlags::Append : EWriteFlags::None);
	int32 CreateFilePlatformLastError = FPlatformMisc::GetLastError();
	ActivityRecord.CyclesEnd = FStatsCollector::GetCycles();
	ActivityRecord.Size = 0;
	FileConstructorStat->OnAfterAdminister(ActivityRecord);
	bSuccess = NewFile != nullptr;
	if (bSuccess)
	{
		FileProgress = StartPosition;

		// Seek to file write position
		if (NewFile->Tell() != StartPosition)
		{
			FileConstructorStat->OnBeforeAdminister();
			ActivityRecord.CyclesStart = FStatsCollector::GetCycles();
			NewFile->Seek(StartPosition);
			ActivityRecord.CyclesEnd = FStatsCollector::GetCycles();
			ActivityRecord.Size = 0;
			FileConstructorStat->OnAfterAdminister(ActivityRecord);
		}

		constexpr int32 BatchCount = UE_ARRAY_COUNT(WriteBuffers);
		FBatchState BatchState[BatchCount];
		for (int32 BatchIndex = 0; BatchIndex < BatchCount; BatchIndex++)
		{
			BatchState[BatchIndex].BatchIndex = BatchIndex;
		}

		FBatchState* WritingBatch = nullptr;
	
		// Fill read/write buffers in batches until we complete the file.
		int32 CurrentFileChunkPartIndex = StartChunkPart;

		uint64 LastSeenFileProgress = FileProgress; // no need to lock - nothing async yet.

		for (;;)
		{
			// Check state. We can continue to run this after a failure has been encountered in order
			// to drain any async tasks so we know we can shut down safely.
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_StateCheck);

				// Is our next write done?
				if (WritingBatch && WritingBatch->bIsFinished.load(std::memory_order_acquire))
				{
					WritingBatch->bIsWriting = false;
					WritingBatch = nullptr;
				
					if (NewFile->IsError())
					{
						bSuccess = false;

						// SerializeError signals the error management code to check for low disk space
						// since we currently have no way of routing out of disk errors from the UE low level
						// writing code.
						ConstructionError = EConstructionError::SerializeError;
					}
					
					// If that was the last write, then we are done.
					if (CurrentFileChunkPartIndex == FileManifest.ChunkParts.Num())
					{
						int32 WriteBatchCount = 0;
						for (uint32 i=0; i < BatchCount; i++)
						{
							WriteBatchCount += BatchState[i].bNeedsWrite ? 1 : 0;
						}

						if (WriteBatchCount == 0)
						{
							break;
						}
					}
				}

				// are any reads done?
				for (;;)
				{
					// We have to retire reads in order because later reads could be waiting for data to
					// get placed correctly by the earlier ones.
					int32 EarliestReadingBatch = -1;
					for (int32 i = 0; i < BatchCount; i++)
					{
						if (BatchState[i].bIsReading)
						{
							if (EarliestReadingBatch == -1 || BatchState[i].StartChunkFileIndex < BatchState[EarliestReadingBatch].StartChunkFileIndex)
							{
								EarliestReadingBatch = i;
							}
						}
					}

					if (EarliestReadingBatch == -1)
					{
						break; // Nothing reading.
					}

					if (!BatchState[EarliestReadingBatch].bIsFinished.load(std::memory_order_acquire))
					{
						break; // Read we care about isn't done.
					}

					CompleteReadBatch(FileManifest, BatchState[EarliestReadingBatch]);
					BatchState[EarliestReadingBatch].bIsReading = false;
					BatchState[EarliestReadingBatch].bNeedsWrite = true;

					if (ConstructionError != EConstructionError::None ||
						BatchState[EarliestReadingBatch].Error != EConstructionError::None)
					{
						ErrorContextGuid = BatchState[EarliestReadingBatch].ErrorContextGuid;
						ConstructionError = BatchState[EarliestReadingBatch].Error;
						bSuccess = false;
					}

					// Loop around to check if another is done.
				}

				if (bSuccess &&
					bShouldAbort)
				{
					ConstructionError = EConstructionError::Aborted;
					bSuccess = false;
				}

				// If we are in a failure case, we want to clear out anything happening with the cloud source.
				// We'll hit this over and over as we "drain", but we need to do that anyway because further failures
				// might try to queue more cloud reads.
				if (!bSuccess)
				{
					CloudSource->Abort();
				}

				if (!bIsPaused && bSuccess)
				{
					// Can we start another read?
					// LONGTERM - if we are memory constrained and have an install source we can consider only dispatching
					// single reads. This dramatically lowers our memory requirements as install sources often use a lot
					// of small pieces of chunks - and we have to load the entire chunk into memory.
					for (int32 i = 0; i < BatchCount; i++)
					{
						if (CurrentFileChunkPartIndex < FileManifest.ChunkParts.Num() &&
							BatchState[i].BufferIsAvailableForRead())
						{
							BatchState[i].bNeedsWrite = true;
							BatchState[i].bIsReading = true;
							BatchState[i].bIsFinished.store(false, std::memory_order_release);
							CurrentFileChunkPartIndex = StartReadBatch(FileManifest, CurrentFileChunkPartIndex, BatchState[i]);
							if (CurrentFileChunkPartIndex == -1)
							{
								ConstructionError = BatchState[i].Error;
								bSuccess = false;
								break;
							}
						}
					}

					// Can we start a write?
					if (bSuccess && WritingBatch == nullptr)
					{
						// We always have to issue writes in order and there can only be one.
						int32 WriteBufferIndex = -1;
						for (int32 i=0; i<BatchCount; i++)
						{
							if (BatchState[i].bNeedsWrite)
							{
								if (WriteBufferIndex == -1 ||
									BatchState[WriteBufferIndex].StartChunkFileIndex > BatchState[i].StartChunkFileIndex)
								{
									WriteBufferIndex = i;
								}
							}
						}

						// However the next write might not be ready (fix possible of out of order read completion)
						if (WriteBufferIndex >= 0 &&
							!BatchState[WriteBufferIndex].bIsReading)
						{
							BatchState[WriteBufferIndex].bNeedsWrite = false;
							BatchState[WriteBufferIndex].bIsWriting = true;
							BatchState[WriteBufferIndex].bIsFinished.store(false, std::memory_order_relaxed);

							WritingBatch = BatchState + WriteBufferIndex;
							
							// Launch the write and hash the buffer on this thread.
							UE_LOG(LogBuildPatchServices, Verbose, TEXT("Writing Batch: %d"), BatchState[WriteBufferIndex].BatchId);

							IConstructorChunkSource::FRequestProcessFn WriteFn = CreateWriteRequest(NewFile.Get(), BatchState[WriteBufferIndex]);
							QueueGenericThreadTask(WriteThreadIndex, MoveTemp(WriteFn));
					
							{
								TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_Hash);
								HashState.Update(WriteBuffers[WriteBufferIndex].GetData(), WriteBuffers[WriteBufferIndex].Num());
							}
						}
					} // end if checking for write
				} // end not paused
			} // end state check

			// If the file progress changed since we last saw it, post the update.
			// Note that we want this to update reasonably often but we're about to wait
			// potentially until all reads complete - however the only time things actually
			// take a long time wall-clock wise is when we are downloading, and the cloud
			// source will then prevent us from sleeping too long, so we actually catch these
			// updates.
			// We do this from here to ensure we always increase rather than risk multi thread
			// races.
			{
				uint64 CurrentFileProgress;
				FileProgressLock.Lock();
				CurrentFileProgress = FileProgress;
				FileProgressLock.Unlock();

				if (CurrentFileProgress != LastSeenFileProgress)
				{
					// this updates the overall install progress.
					CountBytesProcessed(CurrentFileProgress - LastSeenFileProgress);
					LastSeenFileProgress = CurrentFileProgress;
					FileConstructorStat->OnFileProgress(BuildFilename, CurrentFileProgress);
				}
			}


			uint32 WaitTimeMs = TNumericLimits<uint32>::Max();
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_TickCloud);

				// Cloud source may want to be woken up after a specific time.
				CloudSource->Tick(!bIsPaused && bSuccess, WaitTimeMs);
			}

			int32 ReadingBatchCount = 0;
			for (int32 i = 0; i < BatchCount; i++)
			{
				ReadingBatchCount += BatchState[i].bIsReading ? 1 : 0;
			}

			if (!bSuccess)
			{
				// We can only bail when all our async jobs have completed.
				if (WritingBatch == nullptr && ReadingBatchCount == 0)
				{
					break;
				}
			}

			{
				if (WaitTimeMs == TNumericLimits<uint32>::Max())
				{
					UE_LOG(LogBuildPatchServices, VeryVerbose, TEXT("Constructor waiting infinite. Reading batches: %d, Writing Batch: %d"), ReadingBatchCount, WritingBatch ? 1 : 0);
				}

				TRACE_CPUPROFILER_EVENT_SCOPE(CFFC_Waiting);
				// We have a bunch of stuff outstanding that will wake us up if something happens.
				WakeUpDispatchThreadEvent->Wait(WaitTimeMs);
			}

		} // end looping over

		bSuccess = bSuccess && !NewFile->IsError();

		// Update this for disk space requirements tracking below on error
		StartPosition = NewFile->Tell();

		// Close the file writer
		FileConstructorStat->OnBeforeAdminister();
		ActivityRecord.CyclesStart = FStatsCollector::GetCycles();

		const bool bArchiveSuccess = NewFile->Close();
		NewFile.Reset();
		ActivityRecord.CyclesEnd = FStatsCollector::GetCycles();
		ActivityRecord.Size = 0;
		FileConstructorStat->OnAfterAdminister(ActivityRecord);

		// Check for final success
		if (ConstructionError == EConstructionError::None && !bArchiveSuccess)
		{
			ConstructionError = EConstructionError::SerializeError;
			bSuccess = false;
		}
	}
	else
	{
		ConstructionError = EConstructionError::CannotCreateFile;
	}

	bSuccess = bSuccess && BackingStore->CheckNoLocks(false);

	// Check for error state
	if (!bSuccess)
	{
		if (ConstructionError == EConstructionError::SerializeError)
		{
			// Serialize error is our catchall file error right now. This should probably get
			// migrated such that it's when we fail to load an existing chunk (i.e. corruption)
			// but instead that shows up as a missing chunk.

			// space issue if it looks like that's the problem.			

			uint64 TotalSize = 0;
			uint64 FreeSize = 0;
			uint64 LocalDiskSpaceRequired = TNumericLimits<uint64>::Max();
			if (FPlatformMisc::GetDiskTotalAndFreeSpace(Configuration.InstallDirectory, TotalSize, FreeSize))
			{
				LocalDiskSpaceRequired = CalculateInProgressDiskSpaceRequired(FileManifest, StartPosition);

				// If we are delete-during-install this gets more complicated because we'll be freeing up
				// space as we add.
				if (Configuration.bDeleteChunkDBFilesAfterUse)
				{
					LocalDiskSpaceRequired = CalculateDiskSpaceRequirementsWithDeleteDuringInstall(ConstructionStack);
				}
			}

			if (LocalDiskSpaceRequired != TNumericLimits<uint64>::Max())
			{
				// We're responding to an actual failure, which would have happened because we literally weren't able
				// to write our write butter. Because of transient stuff this might not be correct so we double our
				// write buffer size for this check.
				if (FreeSize < (2 * WriteBufferSize))
				{
					// We've already failed so it makes sense to reevaluate how much extra we need. 
					// I'm not sure I like using the same error wording for initial and ongoing disk space failure, but whatevs
					AvailableDiskSpace.store(FreeSize, std::memory_order_release);
					RequiredDiskSpace.store(LocalDiskSpaceRequired, std::memory_order_release);
					ConstructionError = EConstructionError::OutOfDiskSpace;
				}
				else
				{
					// If it looks like we had enough disk space to write the last buffer, then 
					// leave it as serialize.
				}
			}
			else
			{
				// If we can't get the free space then likely the disk has disconnected or otherwise had a Bad Error, leave
				// as serialize.
			}
		}

		const bool bReportAnalytic = InstallerError->HasError() == false;
		switch (ConstructionError)
		{
		case EConstructionError::OutOfDiskSpace:
			{
				uint64 LocalAvailableDiskSpace = AvailableDiskSpace.load(std::memory_order_acquire);
				uint64 LocalRequiredDiskSpace = RequiredDiskSpace.load(std::memory_order_acquire);
				UE_LOG(LogBuildPatchServices, Error, TEXT("Out of HDD space. Needs %llu bytes, Free %llu bytes"), LocalRequiredDiskSpace, LocalAvailableDiskSpace);
				InstallerError->SetError(
					EBuildPatchInstallError::OutOfDiskSpace,
					DiskSpaceErrorCodes::DuringInstallation,
					0,
					BuildPatchServices::GetDiskSpaceMessage(Configuration.InstallDirectory, LocalRequiredDiskSpace, LocalAvailableDiskSpace));
				break;
			}
		case EConstructionError::CannotCreateFile:
			{
				if (bReportAnalytic)
				{
					InstallerAnalytics->RecordConstructionError(BuildFilename, CreateFilePlatformLastError, TEXT("Could Not Create File"));
				}
				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Could not create %s (LastError=%d)"), *BuildFilename, CreateFilePlatformLastError);
				InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::FileCreateFail, CreateFilePlatformLastError);
				break;
			}
		case EConstructionError::MissingChunk:
			{
				if (bReportAnalytic)
				{
					InstallerAnalytics->RecordConstructionError(BuildFilename, INDEX_NONE, TEXT("Missing Chunk"));
				}

				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Failed %s due to missing chunk %s (can be 0000 if unknown)"), *BuildFilename, *WriteToString<64>(ErrorContextGuid));
				InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::MissingChunkData);
				break;
			}
		case EConstructionError::SerializeError:
			{
				if (bReportAnalytic)
				{
					InstallerAnalytics->RecordConstructionError(BuildFilename, INDEX_NONE, TEXT("Serialization Error"));
				}
				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Failed %s due to serialization error"), *BuildFilename);
				InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::SerializationError);
				break;
			}
		case EConstructionError::TrackingError:
			{
				if (bReportAnalytic)
				{
					InstallerAnalytics->RecordConstructionError(BuildFilename, INDEX_NONE, TEXT("Tracking Error"));
				}
				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Failed %s due to untracked chunk %s (can be 0000 if unknown)"), *BuildFilename, *WriteToString<64>(ErrorContextGuid));
				InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::TrackingError);
				break;
			}
		case EConstructionError::InternalConsistencyError:
			{
				if (bReportAnalytic)
				{
					InstallerAnalytics->RecordConstructionError(BuildFilename, INDEX_NONE, TEXT("Internal Consistency Error"));
				}
				UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Failed %s due to internal consistency checking failure"), *BuildFilename);
				InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::InternalConsistencyFailure);
				break;
			}
			case EConstructionError::Aborted:
			{
				// We don't set errors on abort.
				break;
			}
		}
	}

	// Verify the hash for the file that we created
	if (bSuccess)
	{
		HashState.Final();

		FSHAHash HashValue;
		HashState.GetHash(HashValue.Hash);
		bSuccess = HashValue == FileManifest.FileHash;
		if (!bSuccess)
		{
			ConstructionError = EConstructionError::OutboundDataError;
			// Only report if the first error
			if (InstallerError->HasError() == false)
			{
				InstallerAnalytics->RecordConstructionError(BuildFilename, INDEX_NONE, TEXT("Serialised Verify Fail"));
			}
			UE_LOG(LogBuildPatchServices, Error, TEXT("FBuildPatchFileConstructor: Verify failed after constructing %s"), *BuildFilename);
			InstallerError->SetError(EBuildPatchInstallError::FileConstructionFail, ConstructionErrorCodes::OutboundCorrupt);
		}
	}

#if PLATFORM_MAC
	if (bSuccess && EnumHasAllFlags(FileManifest.FileMetaFlags, EFileMetaFlags::UnixExecutable))
	{
		// Enable executable permission bit
		struct stat FileInfo;
		if (stat(TCHAR_TO_UTF8(*NewFilename), &FileInfo) == 0)
		{
			bSuccess = chmod(TCHAR_TO_UTF8(*NewFilename), FileInfo.st_mode | S_IXUSR | S_IXGRP | S_IXOTH) == 0;
		}
	}
#endif

#if PLATFORM_ANDROID
	if (bSuccess)
	{
		IFileManager::Get().SetTimeStamp(*NewFilename, FDateTime::UtcNow());
	}
#endif

	if (bSuccess)
	{
		ChunkDbSource->ReportFileCompletion(ChunkReferenceTracker->GetRemainingChunkCount());
	}

	// Delete the staging file if unsuccessful by means of any failure that could leave the file in unknown state.
	if (!bSuccess)
	{
		switch (ConstructionError)
		{
			// Errors we expect that we can conceptually resume:
		case EConstructionError::OutOfDiskSpace:
		case EConstructionError::MissingChunk:
		case EConstructionError::Aborted:
			{
				break;
			}

			// Errors we expect there to be issues with the outbound file:
		case EConstructionError::CannotCreateFile:
		case EConstructionError::SerializeError:
		case EConstructionError::TrackingError:
		case EConstructionError::OutboundDataError:
		case EConstructionError::InternalConsistencyError:
			{
				if (!FileSystem->DeleteFile(*NewFilename))
				{
					UE_LOG(LogBuildPatchServices, Warning, TEXT("FBuildPatchFileConstructor: Error deleting file: %s (Error Code %i)"), *NewFilename, FPlatformMisc::GetLastError());
				}
				break;
			}
		}
	}

	return bSuccess;
}

void FBuildPatchFileConstructor::DeleteDirectoryContents(const FString& RootDirectory)
{
	TArray<FString> SubDirNames;
	IFileManager::Get().FindFiles(SubDirNames, *(RootDirectory / TEXT("*")), false, true);
	for (const FString& DirName : SubDirNames)
	{
		IFileManager::Get().DeleteDirectory(*(RootDirectory / DirName), false, true);
	}

	TArray<FString> SubFileNames;
	IFileManager::Get().FindFiles(SubFileNames, *(RootDirectory / TEXT("*")), true, false);
	for (const FString& FileName : SubFileNames)
	{
		IFileManager::Get().Delete(*(RootDirectory / FileName), false, true);
	}
}
