// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetSearchCache.h"
#include "Containers/StringView.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::SemanticSearch
{

/** A request keeps its original session even if the same project is reopened. */
struct FSearchCacheSession
{
	FString Path;
	std::atomic<bool> bActive{true};
	std::atomic<bool> bMountFailed{false};

	bool Owns(FStringView AssetPath) const;
	TArray<FString> GetRoots() const;
	/** Keep roots owned until project close so in-flight requests retain their original destination.
	 * Removed plugin roots remain reserved; overlapping project mounts are rejected until close. */
	bool AddRoots(TArray<FString> InRoots);

private:
	mutable FRWLock RootsLock;
	TArray<FString> Roots;
};

using FSearchCacheSessionPtr = TSharedPtr<FSearchCacheSession, ESPMode::ThreadSafe>;

/** Worker-owned persistence; snapshots allow a concurrent visibility scan. */
class FSearchCacheCollection
{
public:
	bool Open(
		const FString& Path,
		FAssetSearchCachePolicy& OutPolicy,
		TSet<int64>* OutFailures,
		EAssetSearchCacheOpenResult* OutResult = nullptr);

	void Create(const FString& Path, const FAssetSearchCachePolicy& InPolicy);
	/** Invalidate active records for an explicit rebuild, retaining destinations and detached save retries. */
	void Reset(const FAssetSearchCachePolicy& InPolicy);
	bool OpenSplit(const FString& BasePath, TArray<FString> BaseRoots, TFunctionRef<bool()> ShouldCancel);
	bool Mount(FSearchCacheSessionPtr Session, TFunctionRef<bool()> ShouldCancel);
	TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> Detach(const FSearchCacheSessionPtr& Session);
	bool Put(const FAssetSearchCacheRecord& Record);
	bool Remove(int64 ID);
	bool Remove(FStringView AssetPath, int64 ID);
	bool Save(const FString& Destination, TFunctionRef<bool()> ShouldCancel = []() { return false; });
	bool SaveAll(TFunctionRef<bool()> ShouldCancel = []() { return false; });
	bool IsDirty() const;
	/** Once per mount, prune confirmed missing assets after registry discovery. Unmounted roots are retained. */
	bool PruneMissingAssets(TFunctionRef<bool()> ShouldCancel);
	/** Worker-side revision changes when recovered records or deferred failure metadata become available. */
	uint64 GetContentRevision() const;
	/** Restore deltas retained by a disabled instance after its asynchronous save failed. */
	bool AdoptPending(const FSearchCacheCollection& Previous);
	void AppendPermanentFailures(TSet<int64>& OutFailures) const;
	int32 GetSelectedCapacity(int32 Count) const;
	bool Enumerate(TFunctionRef<bool(const FAssetSearchCacheMetadata&)> Visit) const;

	struct FFile
	{
		FString Path;
		TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> Cache;
		FSearchCacheSessionPtr Session;
		TSet<int64> PermanentFailures;
		bool bDetached = false;
		bool bRefreshFailures = false;
	};

	struct FReadCursor
	{
		bool bComplete = false;
		TArray<int64> InvalidIDs;
		TArray<FFile> Files;
		FAssetSearchCache::FReadCursor Current;
		int32 FileIndex = INDEX_NONE;
	};

	bool ReadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> Select, TArray<FAssetSearchCacheRecord>& Records, bool bMetadataOnly = false) const;
	bool ReadPayloadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> Select, TArray<FAssetSearchCachePayload>& Records) const;

private:
	TArray<FFile> Snapshot() const;
	bool Advance(FReadCursor& Cursor) const;
	bool IsCompatible(const FAssetSearchCachePolicy& Other) const;
	TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> FindOwner(FStringView AssetPath) const;
	bool OpenOrCreate(FFile& File, TFunctionRef<bool()> ShouldCancel);
	bool SaveFile(const FFile& File, const FString& Destination, TFunctionRef<bool()> ShouldCancel);

	mutable FCriticalSection FilesLock;
	TArray<FFile> Files;
	FAssetSearchCachePolicy Policy;
	TArray<FString> BaseRoots;
	bool bSplit = false;
	bool bNeedsPrune = true;
	uint64 ContentRevision = 0;
};

}
