// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SearchCacheCollection.h"
#include "SemanticSearchIndexing.h"
#include "SemanticSearchModule.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/SoftObjectPath.h"

namespace UE::SemanticSearch
{

namespace
{
	bool IsFailureCurrent(const FAssetSearchCacheMetadata& Record)
	{
		if (Record.PackageHash == FIoHash())
		{
			return true;
		}
		const FName PackageName = FSoftObjectPath(Record.AssetPath).GetLongPackageFName();
		if (const TOptional<FIoHash> ReferencedHash = Private::FindReferencedPackageHash(PackageName))
		{
			return *ReferencedHash == Record.PackageHash;
		}
		const TOptional<FAssetPackageData> Package = IAssetRegistry::GetChecked().GetAssetPackageDataCopy(PackageName);
		if (Package)
		{
			return Package->GetPackageSavedHash() == Record.PackageHash;
		}
		return IAssetRegistry::GetChecked().IsLoadingAssets();
	}

	bool RefreshPermanentFailures(FSearchCacheCollection::FFile& File, TFunctionRef<bool()> ShouldCancel)
	{
		TSet<int64> CandidateFailures;
		const bool bEnumerated = File.Cache->Enumerate([&File, &CandidateFailures, &ShouldCancel](const FAssetSearchCacheMetadata& Record)
		{
			if (ShouldCancel())
			{
				return false;
			}
			if (Record.bPermanentFailure && (!File.Session || File.Session->Owns(Record.AssetPath)))
			{
				CandidateFailures.Add(Record.ID);
			}
			return true;
		});
		if (!bEnumerated)
		{
			return false;
		}

		TSet<int64> CurrentFailures;
		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCacheRecord> Records;
		while (!CandidateFailures.IsEmpty() && !Cursor.bComplete)
		{
			if (ShouldCancel() || !File.Cache->ReadBatch(Cursor,
				[&CandidateFailures](int64 ID) { return CandidateFailures.Contains(ID); }, Records))
			{
				return false;
			}
			for (const FAssetSearchCacheRecord& Record : Records)
			{
				if (Record.bPermanentFailure && (!File.Session || File.Session->Owns(Record.AssetPath)) && IsFailureCurrent(Record))
				{
					CurrentFailures.Add(Record.ID);
				}
			}
		}

		File.PermanentFailures = MoveTemp(CurrentFailures);
		File.bRefreshFailures = File.Cache->NeedsReadRetry()
			|| (!File.PermanentFailures.IsEmpty() && IAssetRegistry::GetChecked().IsLoadingAssets());
		return true;
	}

	bool IsWithinRoots(FStringView Path, TConstArrayView<FString> Roots)
	{
		for (const FString& Root : Roots)
		{
			if (!Root.IsEmpty() && Path.StartsWith(Root, ESearchCase::IgnoreCase)
				&& (Path.Len() == Root.Len() || Path[Root.Len()] == TEXT('/')))
			{
				return true;
			}
		}

		return false;
	}
}

FSearchCacheRoots::FSearchCacheRoots(TArray<FString> InRoots)
{
	Add(MoveTemp(InRoots));
}

bool FSearchCacheRoots::Add(TArray<FString> InRoots)
{
	const int32 PreviousCount = Roots.Num();
	for (FString& Root : InRoots)
	{
		bool bAlreadyPresent = false;
		RootSet.Add(Root, &bAlreadyPresent);
		if (!bAlreadyPresent)
		{
			Roots.Add(MoveTemp(Root));
		}
	}
	return Roots.Num() != PreviousCount;
}

bool FSearchCacheRoots::Contains(FStringView Path) const
{
	if (Roots.Num() <= MaxRootsToCompare)
	{
		return IsWithinRoots(Path, Roots);
	}
	// A root matches when it's the path or the path continues with '/' after it, so only the prefixes that end at a '/'
	// or at the end of the path can match.
	for (int32 Length = 1; Length <= Path.Len(); ++Length)
	{
		if (Length == Path.Len() || Path[Length] == TEXT('/'))
		{
			const FStringView Prefix = Path.Left(Length);
			if (RootSet.ContainsByHash(GetTypeHash(Prefix), Prefix))
			{
				return true;
			}
		}
	}
	return false;
}

bool FSearchCacheSession::Owns(FStringView AssetPath) const
{
	FReadScopeLock Scope(RootsLock);
	return Roots.Contains(AssetPath);
}

TArray<FString> FSearchCacheSession::GetRoots() const
{
	FReadScopeLock Scope(RootsLock);
	return Roots.Get();
}

bool FSearchCacheSession::AddRoots(TArray<FString> InRoots)
{
	FWriteScopeLock Scope(RootsLock);
	return Roots.Add(MoveTemp(InRoots));
}

TArray<FSearchCacheCollection::FFile> FSearchCacheCollection::Snapshot() const
{
	FScopeLock Scope(&FilesLock);
	TArray<FFile> Result;
	for (const FFile& File : Files)
	{
		if (!File.Session || File.Session->bActive.load(std::memory_order_acquire))
		{
			Result.Add(FFile{File.Path, File.Cache, File.Session});
		}
	}

	return Result;
}

bool FSearchCacheCollection::IsCompatible(const FAssetSearchCachePolicy& Other) const
{
	return Other.IndexType == Policy.IndexType && Other.Dimension == Policy.Dimension
		&& Other.VectorBytes == Policy.VectorBytes && Other.CodebookHash == Policy.CodebookHash;
}

bool FSearchCacheCollection::Open(
	const FString& Path,
	FAssetSearchCachePolicy& OutPolicy,
	TSet<int64>* OutFailures,
	EAssetSearchCacheOpenResult* OutResult)
{
	ProcessCompletedSaves(true);
	FFile File{Path, MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>(), nullptr};
	EAssetSearchCacheOpenResult Result;
	const bool bOpened = File.Cache->Open(Path, OutPolicy, &File.PermanentFailures, []() { return false; }, &Result, IsFailureCurrent);
	bNeedsPrune = true;
	if (OutResult)
	{
		*OutResult = Result;
	}

	if (!bOpened)
	{
		if (Result == EAssetSearchCacheOpenResult::ReadError)
		{
			Files = {MoveTemp(File)};
		}
		return false;
	}

	Policy = OutPolicy;
	File.bRefreshFailures = !File.PermanentFailures.IsEmpty() && IAssetRegistry::GetChecked().IsLoadingAssets();
	if (OutFailures)
	{
		*OutFailures = File.PermanentFailures;
	}

	Files = {MoveTemp(File)};
	return true;
}

void FSearchCacheCollection::Create(const FString& Path, const FAssetSearchCachePolicy& InPolicy)
{
	ProcessCompletedSaves(true);
	bNeedsPrune = true;
	Policy = InPolicy;
	FFile File{Path, MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>(), nullptr};
	File.Cache->Create(Path, Policy);
	Files = {MoveTemp(File)};
}

void FSearchCacheCollection::Reset(const FAssetSearchCachePolicy& InPolicy)
{
	ProcessCompletedSaves(true);
	FScopeLock Scope(&FilesLock);
	Policy = InPolicy;
	for (FFile& File : Files)
	{
		if (!File.Session || File.Session->bActive.load(std::memory_order_acquire))
		{
			const bool bRetryRead = File.Cache->NeedsReadRetry();
			File.Cache = MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>();
			File.Cache->Create(File.Path, Policy, bRetryRead);
			File.PermanentFailures.Empty();
			File.bRefreshFailures = bRetryRead;
		}
	}
}

bool FSearchCacheCollection::OpenOrCreate(FFile& File, TFunctionRef<bool()> ShouldCancel)
{
	FAssetSearchCachePolicy SavedPolicy;
	EAssetSearchCacheOpenResult Result;
	if (File.Cache->Open(File.Path, SavedPolicy, &File.PermanentFailures, ShouldCancel, &Result,
		[&File](const FAssetSearchCacheMetadata& Record)
		{
			return (!File.Session || File.Session->Owns(Record.AssetPath)) && IsFailureCurrent(Record);
		})
		&& IsCompatible(SavedPolicy))
	{
		File.bRefreshFailures = !File.PermanentFailures.IsEmpty() && IAssetRegistry::GetChecked().IsLoadingAssets();
		return true;
	}

	if (Result == EAssetSearchCacheOpenResult::ReadError || Result == EAssetSearchCacheOpenResult::Canceled || ShouldCancel())
	{
		return false;
	}

	File.Cache->Create(File.Path, Policy);
	File.PermanentFailures.Reset();
	return true;
}

bool FSearchCacheCollection::OpenSplit(const FString& BasePath, TArray<FString> InBaseRoots, TFunctionRef<bool()> ShouldCancel)
{
	ProcessCompletedSaves(true);
	TRACE_CPUPROFILER_EVENT_SCOPE(FSearchCacheCollection::OpenSplit);
	TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> PreviousBase;
	bool bStartupCache = false;
	{
		FScopeLock Scope(&FilesLock);
		BaseRoots = FSearchCacheRoots(MoveTemp(InBaseRoots));
		bSplit = true;
		bNeedsPrune = true;
		bStartupCache = Files.Num() == 1 && Files[0].Path.IsEmpty();
		if (!Files.IsEmpty() && FPaths::IsSamePath(Files[0].Path, BasePath))
		{
			PreviousBase = Files[0].Cache;
		}
	}

	if (PreviousBase && (PreviousBase->NeedsReadRetry() || PreviousBase->HasPendingUpdates())
		&& !PreviousBase->Save(BasePath, ShouldCancel))
	{
		return false;
	}

	FFile Base{BasePath, MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>(), nullptr};
	if (!OpenOrCreate(Base, ShouldCancel))
	{
		if (bStartupCache)
		{
			// Retain the destination so new work can merge with the unreadable file on a later save.
			Base.Cache->Create(BasePath, Policy, true);
			Base.PermanentFailures.Reset();
			Base.bRefreshFailures = true;
			FScopeLock Scope(&FilesLock);
			Files = {MoveTemp(Base)};
		}
		return false;
	}

	FScopeLock Scope(&FilesLock);
	if (Files.IsEmpty())
	{
		Files.Add(MoveTemp(Base));
	}
	else
	{
		Files[0] = MoveTemp(Base);
	}

	return true;
}

bool FSearchCacheCollection::Mount(FSearchCacheSessionPtr Session, TFunctionRef<bool()> ShouldCancel)
{
	ProcessCompletedSaves(true);
	TRACE_CPUPROFILER_EVENT_SCOPE(FSearchCacheCollection::Mount);
	bool bMounted = false;
	ON_SCOPE_EXIT
	{
		Session->bMountFailed.store(!bMounted, std::memory_order_release);
	};

	if (ShouldCancel())
	{
		return false;
	}

	FFile Refreshed;
	{
		FScopeLock Scope(&FilesLock);
		for (const FFile& File : Files)
		{
			if (FPaths::IsSamePath(File.Path, Session->Path))
			{
				if (!File.Session)
				{
					return false;
				}
				Refreshed = File;
				break;
			}
		}
	}

	if (Refreshed.Cache)
	{
		const TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> PreviousCache = Refreshed.Cache;
		if (!Refreshed.Cache->IsCompatible(Policy))
		{
			Refreshed.Cache = MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>();
			Refreshed.Cache->Create(Refreshed.Path, Policy);
		}
		Refreshed.Session = Session;
		Refreshed.bDetached = false;
		if (!RefreshPermanentFailures(Refreshed, ShouldCancel))
		{
			return false;
		}

		FScopeLock Scope(&FilesLock);
		FFile* Existing = Files.FindByPredicate([&PreviousCache](const FFile& File) { return File.Cache == PreviousCache; });
		if (!Existing)
		{
			return false;
		}
		*Existing = MoveTemp(Refreshed);
	}
	else
	{
		FFile File{Session->Path, MakeShared<FAssetSearchCache, ESPMode::ThreadSafe>(), Session};
		if (!OpenOrCreate(File, ShouldCancel))
		{
			return false;
		}

		FScopeLock Scope(&FilesLock);
		Files.Add(MoveTemp(File));
	}
	bNeedsPrune = true;
	bMounted = true;
	return true;
}

TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> FSearchCacheCollection::Detach(const FSearchCacheSessionPtr& Session)
{
	FScopeLock Scope(&FilesLock);
	for (FFile& File : Files)
	{
		if (File.Session == Session)
		{
			Session->bActive.store(false, std::memory_order_release);
			File.bDetached = true;
			return File.Cache;
		}
	}

	return nullptr;
}

TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> FSearchCacheCollection::FindOwner(FStringView AssetPath) const
{
	FScopeLock Scope(&FilesLock);
	for (const FFile& File : Files)
	{
		if (File.Session && File.Session->bActive.load(std::memory_order_acquire) && File.Session->Owns(AssetPath))
		{
			return File.Cache;
		}
	}

	if (!Files.IsEmpty() && (!bSplit || BaseRoots.Contains(AssetPath)))
	{
		return Files[0].Cache;
	}
	return nullptr;
}

bool FSearchCacheCollection::Put(const FAssetSearchCacheRecord& Record)
{
	const TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> Owner = FindOwner(Record.AssetPath);
	if (!Owner || !Owner->Put(Record))
	{
		return false;
	}

	FScopeLock Scope(&FilesLock);
	for (FFile& File : Files)
	{
		if (File.Cache == Owner)
		{
			if (Record.bPermanentFailure)
			{
				File.PermanentFailures.Add(Record.ID);
			}
			else
			{
				File.PermanentFailures.Remove(Record.ID);
			}
		}
	}

	return true;
}

bool FSearchCacheCollection::Remove(FStringView AssetPath, int64 ID)
{
	const TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> Owner = FindOwner(AssetPath);
	if (!Owner || !Owner->Remove(ID))
	{
		return false;
	}

	FScopeLock Scope(&FilesLock);
	for (FFile& File : Files)
	{
		if (File.Cache == Owner)
		{
			File.PermanentFailures.Remove(ID);
		}
	}

	return true;
}

bool FSearchCacheCollection::Remove(int64 ID)
{
	const TArray<FFile> ActiveFiles = Snapshot();
	for (const FFile& File : ActiveFiles)
	{
		if (File.Cache->NeedsReadRetry())
		{
			// Ownership is unknown until recovery; each deferred file must retain the deletion.
			if (!File.Cache->Remove(ID))
			{
				return false;
			}

			FScopeLock Scope(&FilesLock);
			for (FFile& Current : Files)
			{
				if (Current.Cache == File.Cache)
				{
					Current.PermanentFailures.Remove(ID);
				}
			}
		}
	}

	TArray<FAssetSearchCacheRecord> Records;
	TArray<int64> InvalidIDs;
	for (const FFile& File : ActiveFiles)
	{
		if (File.Cache->NeedsReadRetry())
		{
			continue;
		}

		const bool bRead = File.Cache->ReadSelected(MakeArrayView(&ID, 1), Records, InvalidIDs, true);
		if (Records.IsEmpty() && InvalidIDs.IsEmpty())
		{
			if (!bRead)
			{
				return false;
			}
			continue;
		}

		if (!File.Cache->Remove(ID))
		{
			return false;
		}

		FScopeLock Scope(&FilesLock);
		for (FFile& Current : Files)
		{
			if (Current.Cache == File.Cache)
			{
				Current.PermanentFailures.Remove(ID);
			}
		}

		return true;
	}

	return true;
}

bool FSearchCacheCollection::Remove(TConstArrayView<int64> IDs)
{
	const auto RemoveFromFile = [this](const FFile& File, int64 ID)
	{
		if (!File.Cache->Remove(ID))
		{
			return false;
		}

		FScopeLock Scope(&FilesLock);
		for (FFile& Current : Files)
		{
			if (Current.Cache == File.Cache)
			{
				Current.PermanentFailures.Remove(ID);
			}
		}
		return true;
	};

	const TArray<FFile> ActiveFiles = Snapshot();
	for (const FFile& File : ActiveFiles)
	{
		if (File.Cache->NeedsReadRetry())
		{
			// Ownership is unknown until recovery; each deferred file must retain the deletions.
			for (int64 ID : IDs)
			{
				if (!RemoveFromFile(File, ID))
				{
					return false;
				}
			}
		}
	}

	// ReadSelected takes ascending IDs, so one pass over each file finds all of them.
	TArray<int64> Remaining(IDs);
	Remaining.Sort();
	TArray<FAssetSearchCacheRecord> Records;
	TArray<int64> InvalidIDs;
	for (const FFile& File : ActiveFiles)
	{
		if (Remaining.IsEmpty())
		{
			break;
		}
		if (File.Cache->NeedsReadRetry())
		{
			continue;
		}

		const bool bRead = File.Cache->ReadSelected(Remaining, Records, InvalidIDs, true);
		TSet<int64> Found(InvalidIDs);
		for (const FAssetSearchCacheRecord& Record : Records)
		{
			Found.Add(Record.ID);
		}
		for (int64 ID : Found)
		{
			if (!RemoveFromFile(File, ID))
			{
				return false;
			}
		}

		Remaining.RemoveAll([&Found](int64 ID) { return Found.Contains(ID); });
		if (!bRead && !Remaining.IsEmpty())
		{
			return false;
		}
	}

	return true;
}

bool FSearchCacheCollection::SaveFile(const FFile& File, const FString& Destination, TFunctionRef<bool()> ShouldCancel)
{
	const bool bPendingRead = File.Cache->NeedsReadRetry();
	const bool bSaved = File.Cache->Save(Destination, ShouldCancel);
	const bool bRecovered = bPendingRead && !File.Cache->NeedsReadRetry();
	return CompleteSave(File, bSaved, bRecovered, ShouldCancel);
}

bool FSearchCacheCollection::CompleteSave(
	const FFile& File,
	bool bSaved,
	bool bRecovered,
	TFunctionRef<bool()> ShouldCancel)
{
	bool bRefreshFailures = false;
	{
		FScopeLock Scope(&FilesLock);
		for (FFile& Current : Files)
		{
			if (Current.Cache == File.Cache)
			{
				Current.bRefreshFailures |= bRecovered;
				bRefreshFailures = Current.bRefreshFailures;
				break;
			}
		}
	}
	if (bRecovered)
	{
		++ContentRevision;
	}
	if (bSaved && bRefreshFailures)
	{
		// Include edits made while the snapshot was written, rather than restoring stale failure metadata from disk.
		FFile Refreshed = File;
		if (!RefreshPermanentFailures(Refreshed, ShouldCancel))
		{
			return false;
		}
		FScopeLock Scope(&FilesLock);
		for (FFile& Current : Files)
		{
			if (Current.Cache == File.Cache)
			{
				Current.PermanentFailures = MoveTemp(Refreshed.PermanentFailures);
				Current.bRefreshFailures = Refreshed.bRefreshFailures;
				++ContentRevision;
				break;
			}
		}
	}
	return bSaved;
}

uint64 FSearchCacheCollection::GetContentRevision() const
{
	return ContentRevision;
}

bool FSearchCacheCollection::Save(const FString& Destination, TFunctionRef<bool()> ShouldCancel)
{
	ProcessCompletedSaves(true);
	TRACE_CPUPROFILER_EVENT_SCOPE(FSearchCacheCollection::Save);
	FFile Selected;
	{
		FScopeLock Scope(&FilesLock);
		for (const FFile& File : Files)
		{
			if (FPaths::IsSamePath(File.Path, Destination))
			{
				Selected = FFile{File.Path, File.Cache, File.Session};
				break;
			}
		}

		if (!Selected.Cache && !bSplit && !Files.IsEmpty())
		{
			Selected = FFile{Files[0].Path, Files[0].Cache, Files[0].Session};
		}
	}

	if (!Selected.Cache || !SaveFile(Selected, Destination, ShouldCancel))
	{
		return false;
	}

	if (Selected.Session && !Selected.Session->bActive.load(std::memory_order_acquire))
	{
		FScopeLock Scope(&FilesLock);
		Files.RemoveAll([&Selected](const FFile& File) { return File.Cache == Selected.Cache && File.bDetached; });
	}

	return true;
}

FSearchCacheCollection::~FSearchCacheCollection()
{
	SavePipe.WaitUntilEmpty();
}

void FSearchCacheCollection::QueueSave(
	FFile File,
	FString Destination,
	TFunction<bool()> ShouldCancel,
	TFunction<void()> OnCompleted)
{
	FPendingSave Pending;
	Pending.File = MoveTemp(File);
	Pending.Destination = MoveTemp(Destination);
	Pending.Task = SavePipe.Launch(TEXT("SemanticSearchSaveCache"),
		[Cache = Pending.File.Cache, Path = Pending.Destination, ShouldCancel = MoveTemp(ShouldCancel)]()
		{
			const bool bPendingRead = Cache->NeedsReadRetry();
			const bool bSaved = Cache->Save(Path, ShouldCancel);
			return FSaveResult{bSaved, bPendingRead && !Cache->NeedsReadRetry(), !bSaved && ShouldCancel()};
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	PendingSaves.Add(MoveTemp(Pending));
	if (OnCompleted)
	{
		SavePipe.Launch(TEXT("SemanticSearchSaveCompleted"), MoveTemp(OnCompleted), UE::Tasks::ETaskPriority::BackgroundNormal);
	}
}

void FSearchCacheCollection::SaveAsync(const FString& Destination, TFunction<bool()> ShouldCancel, TFunction<void()> OnCompleted)
{
	FScopeLock Scope(&FilesLock);
	const FFile* Selected = Files.FindByPredicate([&Destination](const FFile& File) { return FPaths::IsSamePath(File.Path, Destination); });
	// Like Save, a single unsplit cache can be written to another destination.
	if (!Selected && !bSplit && !Files.IsEmpty())
	{
		Selected = &Files[0];
	}
	if (Selected)
	{
		QueueSave(FFile{Selected->Path, Selected->Cache, Selected->Session}, Destination, MoveTemp(ShouldCancel), MoveTemp(OnCompleted));
	}
}

void FSearchCacheCollection::SaveAllAsync(TFunction<bool()> ShouldCancel, TFunction<void()> OnCompleted)
{
	FScopeLock Scope(&FilesLock);
	for (const FFile& File : Files)
	{
		if (!File.Path.IsEmpty())
		{
			QueueSave(FFile{File.Path, File.Cache, File.Session}, File.Path, ShouldCancel, OnCompleted);
		}
	}
}

void FSearchCacheCollection::ProcessCompletedSaves(bool bWait)
{
	int32 CompletedCount = 0;
	for (FPendingSave& Pending : PendingSaves)
	{
		if (!bWait && !Pending.Task.IsCompleted())
		{
			break;
		}
		const FSaveResult Result = Pending.Task.GetResult();
		++CompletedCount;
		if (!CompleteSave(Pending.File, Result.bSaved, Result.bRecovered, []() { return false; }))
		{
			if (Result.bCanceled)
			{
				UE_LOGF(LogSemanticSearch, Log, "Saving search cache %ls was canceled; retaining pending records for the next save", *Pending.Destination);
			}
			else
			{
				UE_LOGF(LogSemanticSearch, Error, "Could not save search cache %ls; retaining pending records for retry", *Pending.Destination);
			}
			continue;
		}
		if (Pending.File.Session && !Pending.File.Session->bActive.load(std::memory_order_acquire)
			&& !Pending.File.Cache->IsDirty())
		{
			FScopeLock Scope(&FilesLock);
			Files.RemoveAll([&Pending](const FFile& File)
			{
				return File.Cache == Pending.File.Cache && File.Session == Pending.File.Session && File.bDetached;
			});
		}
	}
	PendingSaves.RemoveAt(0, CompletedCount, EAllowShrinking::No);
}

bool FSearchCacheCollection::SaveAll(TFunctionRef<bool()> ShouldCancel)
{
	ProcessCompletedSaves(true);
	TRACE_CPUPROFILER_EVENT_SCOPE(FSearchCacheCollection::SaveAll);
	TArray<FFile> Pending;
	{
		FScopeLock Scope(&FilesLock);
		for (const FFile& File : Files)
		{
			Pending.Add(FFile{File.Path, File.Cache, File.Session});
		}
	}

	bool bSaved = true;
	for (const FFile& File : Pending)
	{
		if (!File.Path.IsEmpty() && !SaveFile(File, File.Path, ShouldCancel))
		{
			bSaved = false;
			continue;
		}
		if (File.Session && !File.Session->bActive.load(std::memory_order_acquire))
		{
			FScopeLock Scope(&FilesLock);
			Files.RemoveAll([&File](const FFile& Candidate) { return Candidate.Cache == File.Cache && Candidate.bDetached; });
		}
	}

	return bSaved;
}

bool FSearchCacheCollection::PruneMissingAssets(TFunctionRef<bool()> ShouldCancel)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	if (!bNeedsPrune || AssetRegistry.IsLoadingAssets() || !AssetRegistry.IsSearchAllAssets())
	{
		return true;
	}

	bool bDeferred = false;
	for (const FFile& File : Snapshot())
	{
		if (File.Cache->NeedsReadRetry())
		{
			bDeferred = true;
			continue;
		}
		// Stage deletions after traversal so each batch does not rebuild a growing list of pending IDs.
		TArray<int64> RemovedIDs;
		const bool bComplete = File.Cache->Enumerate([&File, &AssetRegistry, &ShouldCancel, &bDeferred, &RemovedIDs](const FAssetSearchCacheMetadata& Record)
		{
			if (ShouldCancel())
			{
				return false;
			}
			if (File.Session && (!File.Session->bActive.load(std::memory_order_acquire) || !File.Session->Owns(Record.AssetPath)))
			{
				return true;
			}
			const FString Root = FPackageName::GetPackageMountPoint(Record.AssetPath, false).ToString();
			if (!FPackageName::MountPointExists(Root))
			{
				return true;
			}
			FAssetData Asset;
			const UE::AssetRegistry::EExists Exists = AssetRegistry.TryGetAssetByObjectPath(FSoftObjectPath(Record.AssetPath), Asset);
			if (Exists == UE::AssetRegistry::EExists::Unknown)
			{
				bDeferred = true;
			}
			else if (Exists == UE::AssetRegistry::EExists::DoesNotExist)
			{
				RemovedIDs.Add(Record.ID);
			}
			return true;
		});
		if (!bComplete)
		{
			return false;
		}
		if (File.Session && !File.Session->bActive.load(std::memory_order_acquire))
		{
			continue;
		}
		for (int64 ID : RemovedIDs)
		{
			if (ShouldCancel() || !File.Cache->Remove(ID))
			{
				return false;
			}
			FScopeLock Scope(&FilesLock);
			for (FFile& Current : Files)
			{
				if (Current.Cache == File.Cache)
				{
					Current.PermanentFailures.Remove(ID);
					break;
				}
			}
			++ContentRevision;
		}
	}
	bNeedsPrune = bDeferred;
	return true;
}

bool FSearchCacheCollection::FindRecordsOutsideRoots(const FSearchCacheSessionPtr& Session, TConstArrayView<FString> Roots, TArray<int64>& OutIDs) const
{
	for (const FFile& File : Snapshot())
	{
		if (File.Session == Session)
		{
			const FSearchCacheRoots RootLookup{TArray<FString>(Roots)};
			return File.Cache->Enumerate([&RootLookup, &OutIDs](const FAssetSearchCacheMetadata& Record)
			{
				if (!RootLookup.Contains(Record.AssetPath))
				{
					OutIDs.Add(Record.ID);
				}
				return true;
			});
		}
	}
	return true;
}

bool FSearchCacheCollection::IsDirty() const
{
	for (const FFile& File : Snapshot())
	{
		if (File.Cache->IsDirty())
		{
			return true;
		}
	}

	return false;
}

bool FSearchCacheCollection::AdoptPending(const FSearchCacheCollection& Previous)
{
	ProcessCompletedSaves(true);
	if (!IsCompatible(Previous.Policy))
	{
		return false;
	}

	TArray<FFile> PendingFiles;
	{
		FScopeLock PreviousScope(&Previous.FilesLock);
		PendingFiles = Previous.Files;
	}
	for (const FFile& Pending : PendingFiles)
	{
		if (!Pending.Cache->IsCompatible(Policy) || !Pending.Cache->IsDirty())
		{
			continue;
		}

		FFile Restored = Pending;
		{
			FScopeLock Scope(&FilesLock);
			if (const FFile* Existing = Files.FindByPredicate([&Pending](const FFile& File) { return FPaths::IsSamePath(File.Path, Pending.Path); }))
			{
				Restored.Session = Existing->Session;
			}
		}
		if (!RefreshPermanentFailures(Restored, []() { return false; }))
		{
			return false;
		}

		FScopeLock Scope(&FilesLock);
		FFile* Existing = Files.FindByPredicate([&Pending](const FFile& File) { return FPaths::IsSamePath(File.Path, Pending.Path); });
		if (Existing)
		{
			Existing->Cache = Pending.Cache;
			Existing->PermanentFailures = MoveTemp(Restored.PermanentFailures);
			Existing->bRefreshFailures = Restored.bRefreshFailures;
		}
		else if (Pending.Session)
		{
			Files.Add(MoveTemp(Restored));
		}
		else
		{
			return false;
		}
	}

	bNeedsPrune = true;
	return true;
}

void FSearchCacheCollection::AppendPermanentFailures(TSet<int64>& OutFailures) const
{
	FScopeLock Scope(&FilesLock);
	for (const FFile& File : Files)
	{
		if (!File.Session || File.Session->bActive.load(std::memory_order_acquire))
		{
			OutFailures.Append(File.PermanentFailures);
		}
	}
}

int32 FSearchCacheCollection::GetSelectedCapacity(int32 Count) const
{
	int64 Available = 0;
	for (const FFile& File : Snapshot())
	{
		Available += File.Cache->GetSelectedCapacity(Count);
	}

	return static_cast<int32>(FMath::Min<int64>(Count, Available));
}

bool FSearchCacheCollection::Enumerate(TFunctionRef<bool(const FAssetSearchCacheMetadata&)> Visit) const
{
	for (const FFile& File : Snapshot())
	{
		const bool bEnumerated = File.Cache->Enumerate([&File, &Visit](const FAssetSearchCacheMetadata& Record)
		{
			if (File.Session)
			{
				if (!File.Session->bActive.load(std::memory_order_acquire))
				{
					return false;
				}

				if (!File.Session->Owns(Record.AssetPath))
				{
					return true;
				}
			}
			return Visit(Record);
		});

		if (!bEnumerated)
		{
			return false;
		}
	}
	return true;
}

bool FSearchCacheCollection::Advance(FReadCursor& Cursor) const
{
	if (Cursor.FileIndex == INDEX_NONE)
	{
		Cursor.Files = Snapshot();
		Cursor.FileIndex = 0;
	}
	else if (Cursor.Current.bComplete)
	{
		++Cursor.FileIndex;
		Cursor.Current = {};
	}

	while (Cursor.FileIndex < Cursor.Files.Num()
		&& Cursor.Files[Cursor.FileIndex].Session
		&& !Cursor.Files[Cursor.FileIndex].Session->bActive.load(std::memory_order_acquire))
	{
		++Cursor.FileIndex;
		Cursor.Current = {};
	}
	Cursor.bComplete = Cursor.FileIndex == Cursor.Files.Num();
	Cursor.InvalidIDs.Reset();
	return !Cursor.bComplete;
}

bool FSearchCacheCollection::ReadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> Select, TArray<FAssetSearchCacheRecord>& Records, bool bMetadataOnly) const
{
	Records.Reset();
	if (!Advance(Cursor))
	{
		return true;
	}

	const FFile& File = Cursor.Files[Cursor.FileIndex];
	const bool bRead = File.Cache->ReadBatch(Cursor.Current, Select, Records, bMetadataOnly);
	if (File.Session)
	{
		Records.RemoveAll([&File](const FAssetSearchCacheRecord& Record)
		{
			return !File.Session->bActive.load(std::memory_order_acquire) || !File.Session->Owns(Record.AssetPath);
		});
	}
	Cursor.InvalidIDs = Cursor.Current.InvalidIDs;
	return bRead;
}

bool FSearchCacheCollection::ReadPayloadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> Select, TArray<FAssetSearchCachePayload>& Records) const
{
	Records.Reset();
	if (!Advance(Cursor))
	{
		return true;
	}

	const FFile& File = Cursor.Files[Cursor.FileIndex];
	TFunction<bool(FStringView)> IsPathOwned;
	if (File.Session)
	{
		IsPathOwned = [&File](FStringView Path)
		{
			return File.Session->bActive.load(std::memory_order_acquire) && File.Session->Owns(Path);
		};
	}
	const bool bRead = File.Cache->ReadPayloadBatch(Cursor.Current, Select, Records, MoveTemp(IsPathOwned));
	Cursor.InvalidIDs = Cursor.Current.InvalidIDs;
	return bRead;
}

bool FSearchCacheCollection::ReadSelected(TConstArrayView<int64> SortedIDs, TArray<FAssetSearchCacheRecord>& OutRecords,
	TArray<int64>& OutInvalidIDs, bool bMetadataOnly) const
{
	OutRecords.Reset();
	OutInvalidIDs.Reset();
	bool bComplete = true;
	TArray<FAssetSearchCacheRecord> FileRecords;
	TArray<int64> FileInvalidIDs;
	for (const FFile& File : Snapshot())
	{
		bComplete &= File.Cache->ReadSelected(SortedIDs, FileRecords, FileInvalidIDs, bMetadataOnly);
		for (FAssetSearchCacheRecord& Record : FileRecords)
		{
			if (!File.Session || (File.Session->bActive.load(std::memory_order_acquire) && File.Session->Owns(Record.AssetPath)))
			{
				OutRecords.Add(MoveTemp(Record));
			}
		}
		OutInvalidIDs.Append(FileInvalidIDs);
	}
	return bComplete;
}

}
