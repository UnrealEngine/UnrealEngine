// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "IO/IoHash.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FArchive;

namespace UE::SemanticSearch
{

enum class EAssetSearchCacheOpenResult : uint8
{
	Success,
	NotFound,
	Invalid,
	ReadError,
	Canceled
};

struct FAssetSearchCachePolicy
{
	uint8 IndexType = 0;
	int32 Dimension = 0;
	int32 VectorBytes = 0;
	TArray<uint8> Codebook;
	FIoHash CodebookHash;
};

struct FAssetSearchCacheMetadata
{
	int64 ID = 0;
	FString AssetPath;
	FIoHash PackageHash;
	bool bHasVector = false;
	bool bHasText = false;
	bool bPermanentFailure = false;
};

struct FAssetSearchCacheRecord : FAssetSearchCacheMetadata
{
	TArray<uint8> Vector;
	TArray<uint8> Text;
};

/** Payload views remain valid until the cursor is read again or reset. */
struct FAssetSearchCachePayload
{
	int64 ID = 0;
	TConstArrayView<uint8> Vector;
	TConstArrayView<uint8> Text;
};

/** One sequential file for the codebook and records. Only pending changes retain payloads. */
class FAssetSearchCache
{
public:
	FAssetSearchCache();
	~FAssetSearchCache();

	/** Validate framing and read the policy, optionally collecting failures. Validate payload checksums only when selected.
	 * OutResult distinguishes a cache that can be rebuilt from a read error that must preserve the existing file.
	 * IsFailureCurrent runs under the cache lock and must not call back into this cache. */
	bool Open(
		const FString& InPath,
		FAssetSearchCachePolicy& OutPolicy,
		TSet<int64>* OutPermanentFailures = nullptr,
		TFunctionRef<bool()> ShouldCancel = []() { return false; },
		EAssetSearchCacheOpenResult* OutResult = nullptr,
		TFunctionRef<bool(const FAssetSearchCacheMetadata&)> IsFailureCurrent = [](const FAssetSearchCacheMetadata&) { return true; });
	/** Start an empty cache at InPath, or use a temporary file when InPath is empty.
	 * bRetryRead preserves an unreadable original until a save can reopen it and merge pending changes. */
	void Create(const FString& InPath, const FAssetSearchCachePolicy& InPolicy, bool bRetryRead = false);
	/** Preserve deferred read recovery when replacing the in-memory cache policy. */
	bool NeedsReadRetry() const;
	bool Put(const FAssetSearchCacheRecord& Record);
	bool Remove(int64 ID);

	/** Resumable traversal, retaining no per-record disk locations. Use a fresh cursor for each pass. */
	struct FReadCursor
	{
		bool bComplete = false;
		TArray<int64> InvalidIDs;

	private:
		friend class FAssetSearchCache;
		int64 LastID = -1;
		int64 Offset = 0;
		int64 PreviousDiskID = -1;
		uint64 FileRevision = MAX_uint64;
		uint64 UpdateRevision = MAX_uint64;
		int32 Remaining = 0;
		TArray<int64> PendingIDs;
		struct FBufferedRecord
		{
			int64 ID;
			int32 Offset;
			int32 Size;
		};
		TArray<uint8> Buffer;
		TArray<FBufferedRecord> BufferedRecords;
		int32 PendingIndex = 0;
	};

	/**
	 * Read a bounded batch, skipping unselected payloads. ShouldRead must not call back into this cache.
	 * An empty batch may precede completion. InvalidIDs identifies selected damaged records; false
	 * means traversal failed. Saves restart the disk pass after the last visited ID.
	 */
	bool ReadBatch(FReadCursor& Cursor,
		TFunctionRef<bool(int64)> ShouldRead,
		TArray<FAssetSearchCacheRecord>& OutRecords,
		bool bMetadataOnly = false) const;
	/** Read selected payload views. Paths are decoded only when IsPathOwned is supplied. Views borrow the cursor's bounded buffer. */
	bool ReadPayloadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> ShouldRead,
		TArray<FAssetSearchCachePayload>& OutRecords, TFunction<bool(FStringView)> IsPathOwned = {}) const;
	/**
	 * Read records by exact ID without traversing the file. A persisted miss costs no I/O, and a hit reads
	 * at most one checkpoint interval of records. SortedIDs must be sorted and unique; records are returned
	 * in ID order and pending updates take precedence. Selected damaged records are reported in OutInvalidIDs.
	 * Returns false when persisted records could not be read or remain unknown until a deferred read succeeds,
	 * so an ID missing from OutRecords is then not proof of absence. Hold time is proportional to the selection.
	 */
	bool ReadSelected(TConstArrayView<int64> SortedIDs, TArray<FAssetSearchCacheRecord>& OutRecords,
		TArray<int64>& OutInvalidIDs, bool bMetadataOnly = false) const;
	/** Cap a selection's capacity hint by the number of potentially cached records. */
	int32 GetSelectedCapacity(int32 SelectedCount) const;
	/** Visit metadata without loading vectors or postings. Return false to cancel enumeration. */
	bool Enumerate(TFunctionRef<bool(const FAssetSearchCacheMetadata&)> Visit) const;
	/** Stream a snapshot with the cache lock released during the file rewrite. Concurrent updates remain dirty.
	 * A clean same-path save does no I/O. */
	bool Save(const FString& Destination, TFunctionRef<bool()> ShouldCancel = []() { return false; });
	bool IsDirty() const;
	/** True when reopening would discard staged additions or deletions. */
	bool HasPendingUpdates() const;
	bool IsCompatible(const FAssetSearchCachePolicy& ExpectedPolicy) const;

private:
	struct FUpdate
	{
		// An empty payload is a pending deletion, never a persisted record.
		TArray<uint8> Bytes;
		uint64 Revision = 0;
	};

	using FUpdateRef = TSharedRef<const FUpdate, ESPMode::ThreadSafe>;

	/**
	 * Persisted IDs in file order with byte-spaced read positions, describing the same file as RecordsOffset
	 * and PersistedCount. About 8 bytes per record; no per-record offsets or metadata are retained.
	 */
	struct FLookupIndex
	{
		struct FCheckpoint
		{
			int32 Ordinal = 0;
			int64 Offset = 0;
		};

		TArray<int64> IDs;
		TArray<FCheckpoint> Checkpoints;

		void Add(int64 ID, int64 Offset);
	};

	bool EnsureReaderLocked() const;
	bool ReadBatchLocked(
		FReadCursor& Cursor,
		TFunctionRef<bool(int64)> ShouldRead,
		bool bMetadataOnly,
		TArray<FAssetSearchCacheRecord>* OutRecords) const;
	bool SaveLocked(const FString& Destination, TFunctionRef<bool()> ShouldCancel = []() { return false; }, TDynamicUniqueLock<FCriticalSection>* LockScope = nullptr);
	bool MakeRoomForUpdateLocked(int64 AdditionalBytes);
	void CloseLocked();

	mutable FCriticalSection Lock;
	FString Path;
	FAssetSearchCachePolicy Policy;
	mutable TUniquePtr<FArchive> Reader;
	int64 RecordsOffset = 0;
	int32 PersistedCount = 0;
	FLookupIndex LookupIndex;
	uint64 FileRevision = 0;
	uint64 UpdateRevision = 0;
	TMap<int64, FUpdateRef> Updates;
	int64 PendingPayloadBytes = 0;
	bool bTemporary = false;
	bool bPendingRead = false;
};

}
