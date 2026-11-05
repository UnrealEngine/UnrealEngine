// Copyright Epic Games, Inc. All Rights Reserved.

#include "HybridSearchIndex.h"
#include "SearchCacheCollection.h"
#include "UObject/SoftObjectPath.h"

#include "SemanticSearchModule.h"
#include "SemanticSearchIndexing.h"
#include "ISemanticSearchModule.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetVisibilityFilter.h"
#include "Algo/BinarySearch.h"
#include "Misc/ScopeLock.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Tasks/Task.h"
#include "Hash/Blake3.h"
#include "Implementations/SemanticSearchImplementationUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IQuantizedVectorIndex.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/SemanticSearchSettings.h"
#include "TextIndex/BM25Index.h"
#include "UserAssetTagEditorUtilities.h"
#include "VectorIndex/VectorIndexFactory.h"

#include "Containers/HashTable.h"
#include "Containers/Queue.h"
#include "Misc/TVariant.h"

#include <atomic>

namespace UE::SemanticSearch
{

// --- Command queue internals ---

struct FMutationAdd
{
	FAssetData Asset;
	TArray<float> Embedding;
	FString Caption;
	TArray<FString> Keywords;
	FIoHash PackageHash;
	uint32 IndexId;
	FSearchCacheSessionPtr Session;
};

struct FMutationAddQuantized
{
	FAssetData Asset;
	TArray<uint8> QuantizedCodes;
	FString Caption;
	TArray<FString> Keywords;
	FIoHash PackageHash;
	uint32 IndexId;
	FSearchCacheSessionPtr Session;
};

struct FMutationMarkFailed
{
	FAssetData Asset;
	EAssetIndexFailureReason Reason;
	FIoHash PackageHash;
	uint32 IndexId;
	FSearchCacheSessionPtr Session;
};

struct FMutationSetRetryScope
{
	TUniqueFunction<bool(const FAssetData&)> IsInScope;
};

struct FMutationClearFailed
{
	int64 AssetId;
};

struct FMutationPurgePreProcessorFailedNotIn
{
	TUniqueFunction<bool(int64)> IsValidID;
};

struct FMutationRemoveAsset
{
	FAssetData Asset;
};

struct FMutationRemovePath
{
	FString AssetPath;
};

struct FMutationRemoveId
{
	int64 AssetId;
};

struct FMutationSetVectorIndex
{
	TSharedPtr<IVectorIndex> NewVectorIndex;
};

struct FMutationClearBM25 {};

struct FMutationResetBM25AndFailed {};

struct FMutationSave
{
	FString FilePath;
	TArray<FString> IndexedPaths;
	uint32 IndexId;
};

struct FMutationOpenCaches
{
	FString BasePath;
	TArray<FString> BaseRoots;
};

struct FMutationMountCache
{
	FSearchCacheSessionPtr Session;
};

struct FMutationUnmountCache
{
	FSearchCacheSessionPtr Session;
	uint32 Revision;
};

struct FMutationSaveCaches {};
struct FMutationRestoreCaches {};

using FPendingMutation = TVariant<
	FMutationOpenCaches,
	FMutationMountCache,
	FMutationUnmountCache,
	FMutationSaveCaches,
	FMutationRestoreCaches,
	FMutationAdd,
	FMutationAddQuantized,
	FMutationMarkFailed,
	FMutationSetRetryScope,
	FMutationClearFailed,
	FMutationPurgePreProcessorFailedNotIn,
	FMutationRemoveAsset,
	FMutationRemovePath,
	FMutationRemoveId,
	FMutationSetVectorIndex,
	FMutationClearBM25,
	FMutationResetBM25AndFailed,
	FMutationSave>;

struct FPendingSearch
{
	uint32 EnabledStateRevision = 0;
	uint32 VisibilityRevision = 0;
	uint32 AssetMetadataRevision = 0;
	FString QueryText;
	TArray<float> QueryEmbedding;
	int32 K = 0;
	TArray<int64> IDFilter;
	float DistanceCutoff = TNumericLimits<float>::Max();
	TFunction<void(TArray<FHybridSearchResult>&&)> Callback;
};

struct FPendingQuantize
{
	TArray<float> Embedding;
	TFunction<void(TArray<uint8>&&, bool bSuccess)> Callback;
};

struct FPendingContains
{
	TArray<int64> IDs;
	TFunction<void(TSet<int64>&&)> Callback;
};

struct FPendingExtractTraining
{
	TArray<int64> CandidateIDs;
	TFunction<void(TArray<int64>&&, TArray<float>&&, int32)> Callback;
};

struct FPendingIsFailed
{
	TArray<int64> IDs;
	TFunction<void(TSet<int64>&&)> Callback;
};

struct FPendingIsRetryableFailed
{
	TArray<int64> IDs;
	TFunction<void(TSet<int64>&&)> Callback;
};

using FPendingQuery = TVariant<
	FPendingSearch,
	FPendingQuantize,
	FPendingContains,
	FPendingExtractTraining,
	FPendingIsFailed,
	FPendingIsRetryableFailed>;

/** Immutable snapshot of index stats. Consumer thread builds a new instance and swaps the pointer. */
struct FCachedIndexStats
{
	int32 VectorCount = 0;
	int32 BM25Count = 0;
	int32 Dimension = 0;
	int64 EstimatedVectorMemoryBytes = 0;
	int64 EstimatedBM25MemoryBytes = 0;
	bool bIsTrained = false;
	bool bSupportsQuantization = false;
	bool bIsInitialized = false;
	bool bIsLoading = false;
	int32 FailedCount = 0;
	int32 FailedInRetryScopeCount = 0;
	int32 PreProcessorFailedCount = 0;
	FIoHash CodebookHash;
};

struct FVisibilityRefresh
{
	TSharedPtr<const TArray<int64>> IDs;
	uint32 Revision = 0;
	uint32 CacheGeneration = 0;
	std::atomic<bool> bComplete{false};
};

struct FCachedRecordBatch
{
	TArray<FAssetSearchCachePayload> Records;
	TArray<int64> IDs;
	TArray<int64> ReplacedIDs;
	TArray<float> Vectors;
	TArray<uint8> Codes;
	TArray<FBM25Index::FDocument> Documents;
};

struct FRetiredSearchCache
{
	TSharedPtr<FSearchCacheCollection, ESPMode::ThreadSafe> Cache;
	UE::Tasks::FTask Task;
};

struct FCommandQueueData
{
	TArray<TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>> RetiredCaches;
	TQueue<FPendingMutation, EQueueMode::Mpsc> PendingMutations;
	FCriticalSection SearchSubmissionLock;
	TQueue<FPendingQuery, EQueueMode::Mpsc> PendingQueries;
	TArray<FPendingQuery> DeferredSearches;
	std::atomic<bool> bTaskInFlight{false};
	std::atomic<bool> bShutdownRequested{false};
	std::atomic<bool> bDiscardMutations{false};
	std::atomic<bool> bPriorityBoostRequested{false};
	std::atomic<bool> bSaveCompletionPending{false};
	mutable FCriticalSection CachedStatsLock;
	TSharedPtr<const FCachedIndexStats, ESPMode::ThreadSafe> CachedStats;
	FCriticalSection VisibilityLock;
	TSharedPtr<const FAssetVisibilityFilter> PendingVisibility;
	std::atomic<bool> bVisibilityUpdatePending{false};
	TSharedPtr<FVisibilityRefresh> VisibilityRefresh;
	UE::Tasks::FTask VisibilityTask;
	FSearchCacheCollection::FReadCursor ResidentReadCursor;
	FCachedRecordBatch ResidentBatch;
	int32 ResidentReadRetries = 0;
	struct FTextUpdate
	{
		int64 ID;
		TArray<uint8> Text;
	};
	TArray<FTextUpdate> TextUpdates;
	int64 TextUpdateBytes = 0;

	void FlushTextUpdates(FBM25Index& Index)
	{
		if (!TextUpdates.IsEmpty())
		{
			TArray<FBM25Index::FDocument, TInlineAllocator<256>> Documents;
			for (const FTextUpdate& Update : TextUpdates)
			{
				Documents.Add({Update.ID, Update.Text});
			}
			Index.AddDocuments(Documents);
			TextUpdates.Reset();
			TextUpdateBytes = 0;
		}
	}

	FCriticalSection AssetMetadataLock;
	TMap<int64, FAssetData> PendingAssetMetadata;
	std::atomic<bool> bAssetMetadataPending{false};
	std::atomic<bool> bAssetMetadataOverflow{false};
};

// --- End command queue internals ---

FHybridSearchIndex& FHybridSearchIndex::Get()
{
	static FHybridSearchIndex Instance;
	return Instance;
}

FHybridSearchIndex::FHybridSearchIndex()
	: BM25Index(MakeUnique<FBM25Index>())
	, QueueData(MakeUnique<FCommandQueueData>())
{
}

FHybridSearchIndex::~FHybridSearchIndex()
{
	StopCommandQueue();
	// Save callbacks can still reference QueueData after their file write has finished.
	AssetCache.Reset();
	for (const TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>& Retired : QueueData->RetiredCaches)
	{
		Retired->Task.Wait();
	}
	QueueData->RetiredCaches.Empty();
}

// --- Command queue methods ---

void FHybridSearchIndex::StartCommandQueue()
{
	QueueData->PendingMutations.Enqueue(FPendingMutation(TInPlaceType<FMutationRestoreCaches>{}));
	QueueData->bShutdownRequested.store(false, std::memory_order_release);
	EnsureProcessingTask();
}

void FHybridSearchIndex::StopCommandQueue()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::StopCommandQueue);
	{
		FScopeLock Lock(&QueueData->SearchSubmissionLock);
		QueueData->bShutdownRequested.store(true, std::memory_order_release);
	}
	while (QueueData->bTaskInFlight.load(std::memory_order_acquire))
	{
		FPlatformProcess::YieldThread();
	}
	QueueData->VisibilityTask.Wait();
	QueueData->ResidentReadCursor = {};
	QueueData->ResidentBatch = {};
}

void FHybridSearchIndex::Shutdown()
{
	Unload();
	for (const TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>& Retired : QueueData->RetiredCaches)
	{
		Retired->Task.Wait();
		if (Retired->Cache && !Retired->Cache->SaveAll())
		{
			UE_LOGF(LogSemanticSearch, Error, "Search cache shutdown could not save pending changes");
		}
	}
	QueueData->RetiredCaches.Empty();
}

bool FHybridSearchIndex::Unload()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::Unload);
	check(IsInGameThread());
	InvalidateIndexId();
	StopCommandQueue();
	bInitialized.store(false, std::memory_order_release);
	++CacheGeneration;

	FPendingMutation Mutation;
	while (QueueData->PendingMutations.Dequeue(Mutation))
	{
	}
	for (FPendingQuery& Deferred : QueueData->DeferredSearches)
	{
		QueueData->PendingQueries.Enqueue(MoveTemp(Deferred));
	}
	QueueData->DeferredSearches.Empty();
	FPendingQuery Query;
	while (QueueData->PendingQueries.Dequeue(Query))
	{
		AsyncTask(ENamedThreads::GameThread, [Canceled = MoveTemp(Query)]() mutable
		{
			if (FPendingSearch* Search = Canceled.TryGet<FPendingSearch>())
			{
				Search->Callback({});
			}
			else if (FPendingQuantize* Quantize = Canceled.TryGet<FPendingQuantize>())
			{
				Quantize->Callback({}, false);
			}
			else if (FPendingContains* Contains = Canceled.TryGet<FPendingContains>())
			{
				Contains->Callback({});
			}
			else if (FPendingExtractTraining* Extract = Canceled.TryGet<FPendingExtractTraining>())
			{
				Extract->Callback({}, {}, 0);
			}
			else if (FPendingIsFailed* Failed = Canceled.TryGet<FPendingIsFailed>())
			{
				Failed->Callback({});
			}
			else if (FPendingIsRetryableFailed* Retryable = Canceled.TryGet<FPendingIsRetryableFailed>())
			{
				Retryable->Callback({});
			}
		});
	}
	QueueData->VisibilityTask = {};
	QueueData->VisibilityRefresh.Reset();
	{
		FScopeLock Lock(&QueueData->VisibilityLock);
		QueueData->PendingVisibility.Reset();
	}
	{
		FScopeLock Lock(&QueueData->AssetMetadataLock);
		QueueData->PendingAssetMetadata.Empty();
	}
	QueueData->bVisibilityUpdatePending = false;
	QueueData->bAssetMetadataPending = false;
	QueueData->bAssetMetadataOverflow = false;
	QueueData->bDiscardMutations = false;
	QueueData->bPriorityBoostRequested = false;
	QueueData->bSaveCompletionPending = false;
	PendingResidentIDs.Reset();
	VisibleAssetIDs.Reset();
	ActiveVisibilityFilter.Reset();
	PendingVisibilityUpdates.Empty();
	IsInRetryScope = nullptr;
	FailedAssets.Empty();
	FailedInRetryScopeCount = 0;
	PreProcessorFailedAssets.Empty();
	bVisibilityDirty = false;
	AppliedVisibilityRevision = VisibilityRevision.load(std::memory_order_acquire);

	TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe> Retired = MakeShared<FRetiredSearchCache, ESPMode::ThreadSafe>();
	Retired->Cache = MoveTemp(AssetCache);
	Retired->Task = UE::Tasks::Launch(TEXT("SemanticSearchUnload"),
		[Retired, Vectors = MoveTemp(VectorIndex), Text = MoveTemp(BM25Index)]() mutable
		{
			Vectors.Reset();
			Text.Reset();
			if (!Retired->Cache || Retired->Cache->SaveAll())
			{
				Retired->Cache.Reset();
			}
			else
			{
				UE_LOGF(LogSemanticSearch, Error, "Search cache unload save failed; retaining pending changes for retry");
			}
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	QueueData->RetiredCaches.Add(Retired);
	BM25Index = MakeUnique<FBM25Index>();
	CachePath.Empty();
	UpdateCachedStats();
	return true;
}

void FHybridSearchIndex::EnsureProcessingTask(UE::Tasks::ETaskPriority Priority)
{
	if (QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
	{
		return;
	}

	bool bExpected = false;
	if (QueueData->bTaskInFlight.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
	{
		UE::Tasks::Launch(TEXT("HybridSearchProcess"),
			[this]() { ProcessCommandBatch(); },
			Priority);
	}
	else if (Priority < UE::Tasks::ETaskPriority::BackgroundNormal)
	{
		// Task already in flight at lower priority  - request a boosted re-launch after it completes
		QueueData->bPriorityBoostRequested.store(true, std::memory_order_release);
	}
}

namespace
{
	FSoftObjectPath GetCachedAssetPath(FStringView Path)
	{
		int32 DotIndex = INDEX_NONE;
		if (Path.StartsWith(TEXT("/")) && Path.FindChar(TEXT('.'), DotIndex))
		{
			const FStringView AssetName = Path.RightChop(DotIndex + 1);
			if (!AssetName.IsEmpty() && !AssetName.Contains(TEXT(".")) && !Path.Contains(TEXT(":")))
			{
				// Registry assets already own these names. Do not intern names for stale cache entries.
				const FName Package(Path.Left(DotIndex), FNAME_Find);
				const FName Asset(AssetName, FNAME_Find);
				return Package.IsNone() || Asset.IsNone() ? FSoftObjectPath() : FSoftObjectPath(FTopLevelAssetPath(Package, Asset));
			}
		}
		return FSoftObjectPath(Path);
	}

	bool ScanCachedRecords(
		FSearchCacheCollection& Cache,
		TFunctionRef<bool(int64)> ShouldRead,
		TFunctionRef<void(TArray<FAssetSearchCacheRecord>&)> VisitBatch,
		const std::atomic<bool>& bShutdownRequested,
		bool bMetadataOnly = false)
	{
		FSearchCacheCollection::FReadCursor Cursor;
		TArray<FAssetSearchCacheRecord> Records;
		while (!Cursor.bComplete && !bShutdownRequested.load(std::memory_order_acquire) && !IsEngineExitRequested())
		{
			const bool bRead = Cache.ReadBatch(Cursor, ShouldRead, Records, bMetadataOnly);
			for (int64 ID : Cursor.InvalidIDs)
			{
				Cache.Remove(ID);
			}
			VisitBatch(Records);
			if (!bRead)
			{
				return false;
			}
		}
		return Cursor.bComplete;
	}

	bool IsCachedPackageCurrent(const FAssetSearchCacheMetadata& Metadata, FName PackageName = NAME_None)
	{
		if (Metadata.PackageHash == FIoHash())
		{
			return true;
		}
		if (PackageName.IsNone())
		{
			PackageName = GetCachedAssetPath(Metadata.AssetPath).GetLongPackageFName();
		}
		const TOptional<FAssetPackageData> PackageData = IAssetRegistry::GetChecked().GetAssetPackageDataCopy(PackageName);
		return PackageData && PackageData->GetPackageSavedHash() == Metadata.PackageHash;
	}

	bool IsCachedRecordCurrent(const FAssetSearchCacheMetadata& Metadata, bool bRequireText)
	{
		return Metadata.bHasVector && (!bRequireText || Metadata.bHasText) && IsCachedPackageCurrent(Metadata);
	}

	void AddCachedRecords(
		IVectorIndex& VectorIndex,
		FBM25Index& BM25Index,
		TConstArrayView<FAssetSearchCachePayload> Records,
		bool bHybridEnabled,
		FCachedRecordBatch& Batch)
	{
		TArray<int64>& IDs = Batch.IDs;
		TArray<int64>& ReplacedIDs = Batch.ReplacedIDs;
		TArray<float>& Vectors = Batch.Vectors;
		TArray<uint8>& Codes = Batch.Codes;
		IDs.Reset(Records.Num());
		ReplacedIDs.Reset();
		Vectors.Reset();
		Codes.Reset();
		Batch.Documents.Reset(Records.Num());
		const int32 Dimension = VectorIndex.GetDimension();
		const bool bQuantized = VectorIndex.SupportsQuantization();
		int32 ExpectedVectorBytes = Dimension * sizeof(float);
		if (bQuantized)
		{
			ExpectedVectorBytes = static_cast<IQuantizedVectorIndex&>(VectorIndex).GetCodeSize();
		}
		int32 VectorBytes = 0;
		for (const FAssetSearchCachePayload& Record : Records)
		{
			VectorBytes += Record.Vector.Num();
		}

		if (bQuantized)
		{
			Codes.Reserve(VectorBytes);
		}
		else
		{
			Vectors.Reserve(VectorBytes / sizeof(float));
		}

		for (const FAssetSearchCachePayload& Record : Records)
		{
			if (Record.Vector.Num() == ExpectedVectorBytes)
			{
				IDs.Add(Record.ID);
				if (VectorIndex.Contains(Record.ID))
				{
					ReplacedIDs.Add(Record.ID);
				}
				if (bQuantized)
				{
					Codes.Append(Record.Vector);
				}
				else
				{
					const int32 Offset = Vectors.AddUninitialized(Dimension);
					FMemory::Memcpy(Vectors.GetData() + Offset, Record.Vector.GetData(), Record.Vector.Num());
				}
			}
			if (bHybridEnabled && !Record.Text.IsEmpty())
			{
				Batch.Documents.Add(FBM25Index::FDocument{Record.ID, Record.Text});
			}
		}

		BM25Index.AddDocuments(Batch.Documents);

		if (!ReplacedIDs.IsEmpty())
		{
			VectorIndex.Remove(ReplacedIDs);
		}

		if (!IDs.IsEmpty())
		{
			if (bQuantized)
			{
				static_cast<IQuantizedVectorIndex&>(VectorIndex).AddQuantized(IDs, Codes);
			}
			else
			{
				VectorIndex.Add(IDs, Vectors);
			}
		}
	}

	void AppendUserAssetTags(const FAssetData& Asset, TArray<FString>& InOutKeywords)
	{
		for (const auto& Pair : Asset.TagsAndValues)
		{
			const FString Key = Pair.Key.ToString();
			if (Key.StartsWith(UE::UserAssetTags::UAT_METADATA_PREFIX))
			{
				InOutKeywords.Add(Key.RightChop(UE::UserAssetTags::UAT_METADATA_PREFIX.Len()));
			}
		}
	}
}

void FHybridSearchIndex::Add(FAssetData Asset, TArray<float> Embedding, FString Caption, TArray<FString> Keywords, uint32 InIndexId)
{
	const FIoHash PackageHash = Private::GetPackageSavedHash(Asset.PackageName);
	AddForSession(MoveTemp(Asset), MoveTemp(Embedding), MoveTemp(Caption), MoveTemp(Keywords), PackageHash, InIndexId, nullptr);
}

void FHybridSearchIndex::AddQuantized(FAssetData Asset, TArray<uint8> Codes, FString Caption, TArray<FString> Keywords, uint32 InIndexId)
{
	const FIoHash PackageHash = Private::GetPackageSavedHash(Asset.PackageName);
	AddQuantizedForSession(MoveTemp(Asset), MoveTemp(Codes), MoveTemp(Caption), MoveTemp(Keywords), PackageHash, InIndexId, nullptr);
}

void FHybridSearchIndex::MarkFailed(FAssetData Asset, EAssetIndexFailureReason Reason, uint32 InIndexId)
{
	const FIoHash PackageHash = Private::GetPackageSavedHash(Asset.PackageName);
	MarkFailedForSession(MoveTemp(Asset), Reason, PackageHash, InIndexId, nullptr);
}

void FHybridSearchIndex::OpenProjectCaches(FString BasePath, TArray<FString> BaseRoots)
{
	QueueData->PendingMutations.Enqueue(FPendingMutation(TInPlaceType<FMutationOpenCaches>{}, MoveTemp(BasePath), MoveTemp(BaseRoots)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::MountProjectCache(FSearchCacheSessionPtr Session)
{
	Session->bMountFailed.store(false, std::memory_order_release);
	QueueData->PendingMutations.Enqueue(FPendingMutation(TInPlaceType<FMutationMountCache>{}, MoveTemp(Session)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::UnmountProjectCache(FSearchCacheSessionPtr Session)
{
	Session->bActive.store(false, std::memory_order_release);
	const uint32 Revision = VisibilityRevision.fetch_add(1, std::memory_order_acq_rel) + 1;
	QueueData->PendingMutations.Enqueue(FPendingMutation(TInPlaceType<FMutationUnmountCache>{}, MoveTemp(Session), Revision));
	EnsureProcessingTask();
}

void FHybridSearchIndex::SaveProjectCaches()
{
	QueueData->PendingMutations.Enqueue(FPendingMutation(TInPlaceType<FMutationSaveCaches>{}));
	EnsureProcessingTask();
}

void FHybridSearchIndex::AddForSession(FAssetData Asset, TArray<float> Embedding,
	FString Caption, TArray<FString> Keywords, const FIoHash& PackageHash, uint32 InIndexId, FSearchCacheSessionPtr Session)
{
	// Short-circuit stale callbacks (captured IndexId from before a CancelIndexing / switch).
	// The consumer re-checks as a backstop for the tiny producer/consumer race window.
	if (InIndexId != GetIndexId() || (Session && !Session->bActive.load(std::memory_order_acquire)))
	{
		return;
	}
	AppendUserAssetTags(Asset, Keywords);
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationAdd>{},
			MoveTemp(Asset), MoveTemp(Embedding), MoveTemp(Caption), MoveTemp(Keywords), PackageHash, InIndexId, MoveTemp(Session)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::AddQuantizedForSession(FAssetData Asset, TArray<uint8> QuantizedCodes,
	FString Caption, TArray<FString> Keywords, const FIoHash& PackageHash, uint32 InIndexId, FSearchCacheSessionPtr Session)
{
	if (InIndexId != GetIndexId() || (Session && !Session->bActive.load(std::memory_order_acquire)))
	{
		return;
	}
	AppendUserAssetTags(Asset, Keywords);
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationAddQuantized>{},
			MoveTemp(Asset), MoveTemp(QuantizedCodes), MoveTemp(Caption), MoveTemp(Keywords), PackageHash, InIndexId, MoveTemp(Session)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::MarkFailedForSession(FAssetData Asset, EAssetIndexFailureReason Reason, const FIoHash& PackageHash, uint32 InIndexId, FSearchCacheSessionPtr Session)
{
	if (InIndexId != GetIndexId() || (Session && !Session->bActive.load(std::memory_order_acquire)))
	{
		return;
	}
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationMarkFailed>{}, MoveTemp(Asset), Reason, PackageHash, InIndexId, MoveTemp(Session)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::SetRetryScope(TUniqueFunction<bool(const FAssetData&)> IsInScope)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationSetRetryScope>{}, MoveTemp(IsInScope)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::ClearFailedState(int64 AssetId)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationClearFailed>{}, AssetId));
	EnsureProcessingTask();
}

void FHybridSearchIndex::PurgePreProcessorFailedNotIn(TSet<int64> ValidIDs)
{
	PurgePreProcessorFailedNotIn([ValidIDs = MoveTemp(ValidIDs)](int64 ID)
	{
		return ValidIDs.Contains(ID);
	});
}

void FHybridSearchIndex::PurgePreProcessorFailedNotIn(TUniqueFunction<bool(int64)> IsValidID)
{
	check(IsValidID);
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationPurgePreProcessorFailedNotIn>{}, MoveTemp(IsValidID)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::Remove(FAssetData Asset)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationRemoveAsset>{}, MoveTemp(Asset)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::RemoveByPath(FString AssetPath)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationRemovePath>{}, MoveTemp(AssetPath)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::RemoveById(int64 AssetId)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationRemoveId>{}, AssetId));
	EnsureProcessingTask();
}

void FHybridSearchIndex::SetVectorIndex(TSharedPtr<IVectorIndex> NewIndex)
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationSetVectorIndex>{}, MoveTemp(NewIndex)));
	EnsureProcessingTask();
}

void FHybridSearchIndex::ClearBM25()
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationClearBM25>{}));
	EnsureProcessingTask();
}

void FHybridSearchIndex::Save(FString FilePath, uint32 InIndexId)
{
	if (InIndexId != GetIndexId() || QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
	{
		return;
	}
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationSave>{},
			MoveTemp(FilePath), ISemanticSearchModule::GetIndexedPaths(), InIndexId));
	EnsureProcessingTask();
}

void FHybridSearchIndex::SetAssetVisibilityFilter(TSharedRef<const FAssetVisibilityFilter> Visibility)
{
	check(IsInGameThread());
	{
		FScopeLock Lock(&QueueData->VisibilityLock);
		if (QueueData->PendingVisibility == Visibility)
		{
			return;
		}
		QueueData->PendingVisibility = MoveTemp(Visibility);
		VisibilityRevision.fetch_add(1, std::memory_order_acq_rel);
	}

	QueueData->bVisibilityUpdatePending.store(true, std::memory_order_release);
	EnsureProcessingTask();
}

void FHybridSearchIndex::UpdateAssetMetadata(TConstArrayView<FAssetData> Assets)
{
	if (Assets.IsEmpty() || !bInitialized.load(std::memory_order_acquire) || QueueData->bShutdownRequested.load(std::memory_order_acquire))
	{
		return;
	}

	{
		FScopeLock Lock(&QueueData->AssetMetadataLock);
		constexpr int32 MaxPendingMetadata = 1024;
		const int32 PendingCount = QueueData->PendingAssetMetadata.Num();
		QueueData->PendingAssetMetadata.Reserve(PendingCount + FMath::Min(Assets.Num(), MaxPendingMetadata - PendingCount));
		for (const FAssetData& Asset : Assets)
		{
			const int64 ID = GetAssetIndexID(Asset);
			if (QueueData->PendingAssetMetadata.Num() < MaxPendingMetadata || QueueData->PendingAssetMetadata.Contains(ID))
			{
				QueueData->PendingAssetMetadata.Add(ID, Asset);
			}
			else
			{
				// A burst must not retain unbounded registry metadata or lose access-specifier changes.
				QueueData->bAssetMetadataOverflow.store(true, std::memory_order_release);
			}
		}
		AssetMetadataRevision.fetch_add(1, std::memory_order_acq_rel);
		QueueData->bAssetMetadataPending.store(true, std::memory_order_release);
	}

	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::ProcessAssetMetadataUpdates()
{
	if (!QueueData->bAssetMetadataPending.load(std::memory_order_acquire))
	{
		return;
	}

	TMap<int64, FAssetData> Updates;
	{
		FScopeLock Lock(&QueueData->AssetMetadataLock);
		Updates = MoveTemp(QueueData->PendingAssetMetadata);
		QueueData->bAssetMetadataPending.store(false, std::memory_order_release);
	}

	if (AssetCache && !Updates.IsEmpty())
	{
		// Access stays revoked unless the scan confirms that the changed record is current and visible.
		for (const TPair<int64, FAssetData>& Update : Updates)
		{
			PendingVisibilityUpdates.Add(Update.Key, false);
		}
		ScanCachedRecords(*AssetCache,
			[&Updates](int64 ID) { return Updates.Contains(ID); },
			[this, &Updates](TArray<FAssetSearchCacheRecord>& Records)
			{
				for (const FAssetSearchCacheRecord& Record : Records)
				{
					if (Record.bHasVector || Record.bHasText)
					{
						const FAssetData& Asset = Updates.FindChecked(Record.ID);
						if (IsCachedPackageCurrent(Record, Asset.PackageName))
						{
							UpdateAssetVisibility(Asset);
						}
						else
						{
							PendingVisibilityUpdates.Add(Record.ID, false);
						}
					}
				}
			}, QueueData->bShutdownRequested, true);
	}
	else if (!AssetCache)
	{
		for (const TPair<int64, FAssetData>& Update : Updates)
		{
			if (IsCached(Update.Key))
			{
				UpdateAssetVisibility(Update.Value);
			}
		}
	}
}

TSharedPtr<const TArray<int64>> FHybridSearchIndex::BuildVisibleAssetIDs(
	const FAssetVisibilityFilter& Visibility,
	FSearchCacheCollection& Cache,
	uint32 Revision,
	uint64 Generation) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::BuildVisibleAssetIDs);
	if (Revision != VisibilityRevision.load(std::memory_order_acquire)
		|| Generation != CacheGeneration.load(std::memory_order_acquire)
		|| QueueData->bShutdownRequested.load(std::memory_order_acquire))
	{
		return nullptr;
	}

	TSharedRef<TArray<int64>> IDs = MakeShared<TArray<int64>>();
	FAssetVisibilityFilter::FQueryCache QueryCache;
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	const bool bComplete = Cache.Enumerate([this, &Visibility, &QueryCache, &AssetRegistry, &IDs, Revision, Generation](const FAssetSearchCacheMetadata& Metadata)
	{
		if (Revision != VisibilityRevision.load(std::memory_order_acquire)
			|| Generation != CacheGeneration.load(std::memory_order_acquire)
			|| QueueData->bShutdownRequested.load(std::memory_order_acquire))
		{
			return false;
		}
		if (Metadata.bHasVector || Metadata.bHasText)
		{
			const FAssetData Asset = AssetRegistry.GetAssetByObjectPath(GetCachedAssetPath(Metadata.AssetPath), true);
			if (Asset.IsValid() && Visibility.IsVisible(Asset, &QueryCache)
				&& IsCachedPackageCurrent(Metadata, Asset.PackageName))
			{
				IDs->Add(Metadata.ID);
			}
		}
		return true;
	});

	if (!bComplete || Revision != VisibilityRevision.load(std::memory_order_acquire)
		|| Generation != CacheGeneration.load(std::memory_order_acquire)
		|| QueueData->bShutdownRequested.load(std::memory_order_acquire))
	{
		return nullptr;
	}

	IDs->Sort();
	return IDs;
}

void FHybridSearchIndex::RefreshAssetVisibility()
{
	QueueData->bVisibilityUpdatePending.exchange(false, std::memory_order_acq_rel);
	if (QueueData->VisibilityRefresh)
	{
		if (!QueueData->VisibilityRefresh->bComplete.load(std::memory_order_acquire))
		{
			return;
		}

		FVisibilityRefresh& Refresh = *QueueData->VisibilityRefresh;
		if (Refresh.Revision == VisibilityRevision.load(std::memory_order_acquire)
			&& Refresh.CacheGeneration == CacheGeneration)
		{
			if (!Refresh.IDs)
			{
				UE_LOGF(LogSemanticSearch, Warning, "Could not select cached assets; clearing resident search data until the next visibility refresh");
				Refresh.IDs = MakeShared<TArray<int64>>();
			}
			BeginResidentLoad(Refresh.IDs, Refresh.Revision);
		}
		QueueData->VisibilityRefresh.Reset();
	}

	bool bFilterChanged = false;
	if (AppliedVisibilityRevision != VisibilityRevision.load(std::memory_order_acquire))
	{
		FScopeLock Scope(&QueueData->VisibilityLock);
		bFilterChanged = ActiveVisibilityFilter != QueueData->PendingVisibility;
	}

	// Project removals advance the revision to reject stale queries; their queued commands update membership.
	if ((bFilterChanged && !PendingResidentIDs) || bVisibilityDirty)
	{
		TSharedPtr<const FAssetVisibilityFilter> Visibility;
		uint32 Revision;
		{
			FScopeLock Scope(&QueueData->VisibilityLock);
			Visibility = QueueData->PendingVisibility;
			Revision = VisibilityRevision.load(std::memory_order_acquire);
		}

		if (!Visibility)
		{
			return;
		}

		ActiveVisibilityFilter = Visibility;
		PendingVisibilityUpdates.Reset();
		PendingResidentIDs.Reset();
		QueueData->ResidentReadCursor = {};
		QueueData->ResidentBatch = {};
		bVisibilityDirty = false;

		if (!AssetCache)
		{
			VisibleAssetIDs.Reset();
			AppliedVisibilityRevision = Revision;
			UpdateCachedStats();
			return;
		}

		TSharedRef<FVisibilityRefresh> Refresh = MakeShared<FVisibilityRefresh>();
		Refresh->Revision = Revision;
		Refresh->CacheGeneration = CacheGeneration;
		QueueData->VisibilityRefresh = Refresh;
		QueueData->VisibilityTask = UE::Tasks::Launch(TEXT("SemanticSearchRefreshVisibility"),
			[this, Refresh, Visibility, Cache = AssetCache]()
			{
				Refresh->IDs = BuildVisibleAssetIDs(*Visibility, *Cache, Refresh->Revision, Refresh->CacheGeneration);
				Refresh->bComplete.store(true, std::memory_order_release);
				QueueData->bVisibilityUpdatePending.store(true, std::memory_order_release);
				EnsureProcessingTask();
			}, UE::Tasks::ETaskPriority::BackgroundNormal);
		UpdateCachedStats();
	}
}

void FHybridSearchIndex::BeginResidentLoad(TSharedPtr<const TArray<int64>> IDs, uint32 Revision)
{
	if (!AssetCache || !VectorIndex)
	{
		return;
	}

	TArray<int64> Evicted;
	if (VisibleAssetIDs)
	{
		for (int64 ID : *VisibleAssetIDs)
		{
			if (Algo::BinarySearch(*IDs, ID) == INDEX_NONE)
			{
				Evicted.Add(ID);
			}
		}
	}

	RemoveResidentAssets(Evicted);
	const int32 SelectedCapacity = AssetCache->GetSelectedCapacity(IDs->Num());
	ReserveVectorIndex(*VectorIndex, SelectedCapacity);
	BM25Index->ReserveDocuments(SelectedCapacity);
	VisibleAssetIDs = IDs;
	PendingResidentIDs = MoveTemp(IDs);
	QueueData->ResidentReadCursor = {};
	QueueData->ResidentBatch = {};
	QueueData->ResidentReadRetries = 0;
	ResidentLoadRevision = Revision;
}

void FHybridSearchIndex::LoadCachedAssets(TConstArrayView<int64> IDs)
{
	if (!AssetCache || !VectorIndex || IDs.IsEmpty())
	{
		return;
	}

	TArray<int64> RequestedIDs(IDs);
	RequestedIDs.Sort();
	FCachedRecordBatch Batch;
	FSearchCacheCollection::FReadCursor Cursor;
	while (!Cursor.bComplete && !QueueData->bShutdownRequested.load(std::memory_order_acquire) && !IsEngineExitRequested())
	{
		const bool bRead = AssetCache->ReadPayloadBatch(Cursor,
			[&RequestedIDs](int64 ID) { return Algo::BinarySearch(RequestedIDs, ID) != INDEX_NONE; },
			Batch.Records);

		for (int64 ID : Cursor.InvalidIDs)
		{
			AssetCache->Remove(ID);
		}

		AddCachedRecords(*VectorIndex, *BM25Index, Batch.Records, IsHybridEnabled(), Batch);
		if (!bRead)
		{
			break;
		}
	}
}

void FHybridSearchIndex::LoadResidentBatch()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::LoadResidentBatch);
	if (!PendingResidentIDs)
	{
		return;
	}

	if (ResidentLoadRevision != VisibilityRevision.load(std::memory_order_acquire))
	{
		PendingResidentIDs.Reset();
		QueueData->ResidentReadCursor = {};
		QueueData->ResidentBatch = {};
		bVisibilityDirty = true;
		return;
	}

	if (QueueData->bShutdownRequested.load(std::memory_order_acquire))
	{
		return;
	}

	FSearchCacheCollection::FReadCursor& Cursor = QueueData->ResidentReadCursor;
	if (PendingResidentIDs->IsEmpty())
	{
		Cursor.bComplete = true;
	}
	else
	{
		TArray<FAssetSearchCachePayload>& Records = QueueData->ResidentBatch.Records;
		const bool bRead = AssetCache->ReadPayloadBatch(Cursor,
			[this](int64 ID) { return !IsCached(ID) && Algo::BinarySearch(*PendingResidentIDs, ID) != INDEX_NONE; },
			Records);

		for (int64 ID : Cursor.InvalidIDs)
		{
			// Only selected, damaged records are invalidated; an interrupted scan is not a cache miss.
			AssetCache->Remove(ID);
		}

		AddCachedRecords(*VectorIndex, *BM25Index, Records, IsHybridEnabled(), QueueData->ResidentBatch);
		if (!bRead)
		{
			if (QueueData->ResidentReadRetries++ == 0)
			{
				Cursor = {};
				return;
			}
			UE_LOGF(LogSemanticSearch, Warning, "Could not finish reading the asset search cache after retry; clearing resident data until the next visibility refresh");
			RemoveResidentAssets(*PendingResidentIDs);
			VisibleAssetIDs = MakeShared<TArray<int64>>();
			Cursor.bComplete = true;
		}
	}

	if (Cursor.bComplete)
	{
		PendingResidentIDs.Reset();
		QueueData->ResidentReadCursor = {};
		QueueData->ResidentBatch = {};
		AppliedVisibilityRevision = ResidentLoadRevision;
		BM25Index->Shrink();
		VectorIndex->Shrink();
	}

	UpdateCachedStats();
}

void FHybridSearchIndex::RemoveResidentAssets(TConstArrayView<int64> IDs)
{
	TArray<int64> ResidentVectors;
	for (int64 ID : IDs)
	{
		if (VectorIndex && VectorIndex->Contains(ID))
		{
			ResidentVectors.Add(ID);
		}
	}

	if (!ResidentVectors.IsEmpty())
	{
		VectorIndex->Remove(ResidentVectors);
	}

	BM25Index->Remove(IDs);
}

void FHybridSearchIndex::UpdateAssetVisibility(const FAssetData& Asset)
{
	if (ActiveVisibilityFilter.IsValid())
	{
		PendingVisibilityUpdates.Add(GetAssetIndexID(Asset), ActiveVisibilityFilter->IsVisible(Asset));
	}
}

void FHybridSearchIndex::ApplyAssetVisibilityUpdates()
{
	if (!VisibleAssetIDs || PendingVisibilityUpdates.IsEmpty())
	{
		PendingVisibilityUpdates.Reset();
		return;
	}

	TArray<int64> Evicted;
	TArray<int64> Added;
	for (const TPair<int64, bool>& Update : PendingVisibilityUpdates)
	{
		if (!Update.Value)
		{
			if ((VectorIndex && VectorIndex->Contains(Update.Key)) || BM25Index->Contains(Update.Key))
			{
				Evicted.Add(Update.Key);
			}
		}
		else if (AssetCache && (!VectorIndex || !VectorIndex->Contains(Update.Key)))
		{
			Added.Add(Update.Key);
		}
	}

	if (!Evicted.IsEmpty())
	{
		RemoveResidentAssets(Evicted);
		BM25Index->Shrink();
		if (VectorIndex)
		{
			VectorIndex->Shrink();
		}
	}

	LoadCachedAssets(Added);
	TSharedRef<TArray<int64>> IDs = MakeShared<TArray<int64>>();
	IDs->Reserve(VisibleAssetIDs->Num() + PendingVisibilityUpdates.Num());
	for (int64 ID : *VisibleAssetIDs)
	{
		const bool* bVisible = PendingVisibilityUpdates.Find(ID);
		if (!bVisible || *bVisible)
		{
			IDs->Add(ID);
		}
	}

	bool bAddedVisibleID = false;
	for (const TPair<int64, bool>& Update : PendingVisibilityUpdates)
	{
		if (Update.Value && Algo::BinarySearch(*VisibleAssetIDs, Update.Key) == INDEX_NONE)
		{
			IDs->Add(Update.Key);
			bAddedVisibleID = true;
		}
	}

	if (bAddedVisibleID)
	{
		IDs->Sort();
	}

	VisibleAssetIDs = MoveTemp(IDs);
	PendingVisibilityUpdates.Reset();
	UpdateCachedStats();
}

TSharedPtr<const TArray<int64>> FHybridSearchIndex::RestrictSearchIDs(TArray<int64> IDFilter) const
{
	if (!VisibleAssetIDs)
	{
		return MakeShared<TArray<int64>>(MoveTemp(IDFilter));
	}

	if (IDFilter.IsEmpty())
	{
		return VisibleAssetIDs->IsEmpty() ? nullptr : VisibleAssetIDs;
	}

	IDFilter.RemoveAll([this](int64 ID)
	{
		return Algo::BinarySearch(*VisibleAssetIDs, ID) == INDEX_NONE;
	});

	// An empty filter means unrestricted to both search backends.
	if (IDFilter.IsEmpty())
	{
		return nullptr;
	}

	return MakeShared<TArray<int64>>(MoveTemp(IDFilter));
}

void FHybridSearchIndex::SearchAsync(FString QueryText, TArray<float> QueryEmbedding,
	int32 K, TArray<int64> IDFilter, float DistanceCutoff,
	TFunction<void(TArray<FHybridSearchResult>&&)> Callback)
{
	if (!ISemanticSearchModule::IsEnabled() || !bInitialized.load(std::memory_order_acquire))
	{
		UE_CLOGF(!ISemanticSearchModule::IsEnabled(), LogSemanticSearch, Warning, "SearchAsync rejected: semantic search is disabled.");
		AsyncTask(ENamedThreads::GameThread, [Callback = MoveTemp(Callback)]() mutable
		{
			Callback({});
		});
		return;
	}

	if (IsInGameThread())
	{
		Private::FSemanticSearchModule::Get().GetVisibilityFilter();
	}

	FPendingSearch PendingSearch;
	PendingSearch.VisibilityRevision = VisibilityRevision.load(std::memory_order_acquire);
	PendingSearch.AssetMetadataRevision = AssetMetadataRevision.load(std::memory_order_acquire);
	PendingSearch.EnabledStateRevision = Private::FSemanticSearchModule::GetEnabledStateRevision();
	PendingSearch.QueryText = MoveTemp(QueryText);
	PendingSearch.QueryEmbedding = MoveTemp(QueryEmbedding);
	PendingSearch.K = K;
	PendingSearch.IDFilter = MoveTemp(IDFilter);
	PendingSearch.DistanceCutoff = DistanceCutoff;
	PendingSearch.Callback = [this, Callback = MoveTemp(Callback), Revision = PendingSearch.EnabledStateRevision,
		PermissionsRevision = PendingSearch.VisibilityRevision, MetadataRevision = PendingSearch.AssetMetadataRevision]
		(TArray<FHybridSearchResult>&& Results) mutable
		{
			if (ISemanticSearchModule::IsEnabled() && Revision == Private::FSemanticSearchModule::GetEnabledStateRevision())
			{
				Private::FSemanticSearchModule::Get().GetVisibilityFilter();
			}
			if (!ISemanticSearchModule::IsEnabled() || Revision != Private::FSemanticSearchModule::GetEnabledStateRevision()
				|| PermissionsRevision != VisibilityRevision.load(std::memory_order_acquire)
				|| MetadataRevision != AssetMetadataRevision.load(std::memory_order_acquire))
			{
				Results.Reset();
			}
			Callback(MoveTemp(Results));
		};

	{
		FScopeLock Lock(&QueueData->SearchSubmissionLock);
		if (QueueData->bShutdownRequested.load(std::memory_order_acquire))
		{
			AsyncTask(ENamedThreads::GameThread, [Callback = MoveTemp(PendingSearch.Callback)]() mutable
			{
				Callback({});
			});
			return;
		}
		QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingSearch>{}, MoveTemp(PendingSearch)));
	}

	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::QuantizeAsync(TArray<float> Embedding,
	TFunction<void(TArray<uint8>&&, bool)> Callback)
{
	FPendingQuantize Pending;
	Pending.Embedding = MoveTemp(Embedding);
	Pending.Callback = MoveTemp(Callback);

	QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingQuantize>{}, MoveTemp(Pending)));
	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::ContainsAsync(TArray<int64> IDs,
	TFunction<void(TSet<int64>&&)> Callback)
{
	FPendingContains Pending;
	Pending.IDs = MoveTemp(IDs);
	Pending.Callback = MoveTemp(Callback);

	QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingContains>{}, MoveTemp(Pending)));
	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::ExtractEmbeddingsAsync(TArray<int64> CandidateIDs,
	TFunction<void(TArray<int64>&&, TArray<float>&&, int32)> Callback)
{
	FPendingExtractTraining Pending;
	Pending.CandidateIDs = MoveTemp(CandidateIDs);
	Pending.Callback = MoveTemp(Callback);

	QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingExtractTraining>{}, MoveTemp(Pending)));
	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::IsFailedAsync(TArray<int64> IDs,
	TFunction<void(TSet<int64>&&)> Callback)
{
	FPendingIsFailed Pending;
	Pending.IDs = MoveTemp(IDs);
	Pending.Callback = MoveTemp(Callback);

	QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingIsFailed>{}, MoveTemp(Pending)));
	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::IsRetryableFailedAsync(TArray<int64> IDs,
	TFunction<void(TSet<int64>&&)> Callback)
{
	FPendingIsRetryableFailed Pending;
	Pending.IDs = MoveTemp(IDs);
	Pending.Callback = MoveTemp(Callback);

	QueueData->PendingQueries.Enqueue(FPendingQuery(TInPlaceType<FPendingIsRetryableFailed>{}, MoveTemp(Pending)));
	EnsureProcessingTask(UE::Tasks::ETaskPriority::Normal);
}

void FHybridSearchIndex::DiscardPendingMutations()
{
	QueueData->bDiscardMutations.store(true, std::memory_order_release);
}

void FHybridSearchIndex::ProcessCommandBatch()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::ProcessCommandBatch);

	if (QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
	{
		// Unload completes pending searches after the consumer has stopped.
		FPendingMutation DiscardedMutation;
		while (QueueData->PendingMutations.Dequeue(DiscardedMutation))
		{
		}
		QueueData->bTaskInFlight.store(false, std::memory_order_release);
		return;
	}

	for (const TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>& Retired : QueueData->RetiredCaches)
	{
		while (!Retired->Task.IsCompleted())
		{
			if (QueueData->bShutdownRequested.load(std::memory_order_acquire))
			{
				QueueData->bTaskInFlight.store(false, std::memory_order_release);
				return;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
	}

	uint32 BatchMetadataRevision;
	{
		FScopeLock Lock(&QueueData->AssetMetadataLock);
		BatchMetadataRevision = AssetMetadataRevision.load(std::memory_order_acquire);
		bVisibilityDirty |= QueueData->bAssetMetadataOverflow.exchange(false, std::memory_order_acq_rel);
	}

	uint64 CacheContentRevision = AssetCache ? AssetCache->GetContentRevision() : 0;
	const auto ApplyCompletedCacheSaves = [this, &CacheContentRevision]()
	{
		QueueData->bSaveCompletionPending.store(false, std::memory_order_release);
		if (AssetCache)
		{
			AssetCache->ProcessCompletedSaves();
			if (AssetCache->GetContentRevision() != CacheContentRevision)
			{
				CacheContentRevision = AssetCache->GetContentRevision();
				PreProcessorFailedAssets.Reset();
				AssetCache->AppendPermanentFailures(PreProcessorFailedAssets);
				++CacheGeneration;
				bVisibilityDirty = true;
				UpdateCachedStats();
			}
		}
	};
	const auto OnCacheSaveCompleted = [this]()
	{
		FScopeLock Lock(&QueueData->SearchSubmissionLock);
		QueueData->bSaveCompletionPending.store(true, std::memory_order_release);
		EnsureProcessingTask();
	};
	ApplyCompletedCacheSaves();
	RefreshAssetVisibility();
	LoadResidentBatch();
	ProcessAssetMetadataUpdates();
	if (!QueueData->VisibilityRefresh && !PendingResidentIDs)
	{
		ApplyAssetVisibilityUpdates();
	}

	// Collected all async read event
	FGraphEventArray PendingIndexReadEvents;

	for (FPendingQuery& Deferred : QueueData->DeferredSearches)
	{
		QueueData->PendingQueries.Enqueue(MoveTemp(Deferred));
	}
	QueueData->DeferredSearches.Reset();

	// --- High priority: drain and process all queued queries ---
	{
		// TODO: Hold containment queries behind pending cache mounts to avoid redundant indexing on cache misses.
		TArray<FPendingContains> ContainsRequests;
		FPendingQuery Query;
		while (QueueData->PendingQueries.Dequeue(Query))
		{
			if (FPendingSearch* Search = Query.TryGet<FPendingSearch>())
			{
				if (Search->VisibilityRevision == VisibilityRevision.load(std::memory_order_acquire)
					&& Search->AssetMetadataRevision == AssetMetadataRevision.load(std::memory_order_acquire)
					&& (Search->AssetMetadataRevision != BatchMetadataRevision
						|| Search->VisibilityRevision != AppliedVisibilityRevision || QueueData->VisibilityRefresh || PendingResidentIDs))
				{
					QueueData->DeferredSearches.Add(MoveTemp(Query));
					continue;
				}

				TSharedPtr<const TArray<int64>> SearchIDs = RestrictSearchIDs(MoveTemp(Search->IDFilter));
				if (!SearchIDs || Search->VisibilityRevision != VisibilityRevision.load(std::memory_order_acquire)
					|| Search->AssetMetadataRevision != AssetMetadataRevision.load(std::memory_order_acquire)
					|| !ISemanticSearchModule::IsEnabled() || Search->EnabledStateRevision != Private::FSemanticSearchModule::GetEnabledStateRevision())
				{
					AsyncTask(ENamedThreads::GameThread, [Callback = MoveTemp(Search->Callback)]() mutable
					{
						Callback({});
					});
					continue;
				}

				SearchDirect(
					MoveTemp(Search->QueryText),
					MoveTemp(Search->QueryEmbedding),
					Search->K,
					SearchIDs.ToSharedRef(),
					Search->DistanceCutoff,
					&PendingIndexReadEvents,
					[Callback = MoveTemp(Search->Callback)](TArray<FHybridSearchResult>&& Results) mutable
					{
						AsyncTask(ENamedThreads::GameThread,
							[Callback = MoveTemp(Callback), Results = MoveTemp(Results)]() mutable
							{
								Callback(MoveTemp(Results));
							});
					});
			}
			else if (FPendingQuantize* Quantize = Query.TryGet<FPendingQuantize>())
			{
				TArray<uint8> QuantizedCodes;
				bool bSuccess = false;

				if (VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained())
				{
					auto* QuantizedIdx = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get());
					QuantizedCodes = QuantizedIdx->Quantize(Quantize->Embedding);
					bSuccess = true;
				}

				Quantize->Callback(MoveTemp(QuantizedCodes), bSuccess);
			}
			else if (FPendingContains* ContainsReq = Query.TryGet<FPendingContains>())
			{
				ContainsRequests.Add(MoveTemp(*ContainsReq));
			}
			else if (FPendingExtractTraining* Extract = Query.TryGet<FPendingExtractTraining>())
			{
				TArray<int64> FoundIDs;
				TArray<float> FoundVectors;
				int32 Dim = VectorIndex ? VectorIndex->GetDimension() : 0;

				if (VectorIndex && AssetCache && !Extract->CandidateIDs.IsEmpty())
				{
					Extract->CandidateIDs.Sort();
					ScanCachedRecords(*AssetCache,
						[Extract](int64 ID) { return Algo::BinarySearch(Extract->CandidateIDs, ID) != INDEX_NONE; },
						[this, Dim, &FoundIDs, &FoundVectors](TArray<FAssetSearchCacheRecord>& Records)
						{
							for (const FAssetSearchCacheRecord& Record : Records)
							{
								TArray<float> Embedding;
								if (Record.bHasVector && IsCachedPackageCurrent(Record))
								{
									if (VectorIndex->SupportsQuantization())
									{
										static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->Decode(Record.Vector, Embedding);
									}
									else if (Record.Vector.Num() == Dim * sizeof(float))
									{
										Embedding.SetNumUninitialized(Dim);
										FMemory::Memcpy(Embedding.GetData(), Record.Vector.GetData(), Record.Vector.Num());
									}
								}
								if (Embedding.Num() == Dim)
								{
									FoundIDs.Add(Record.ID);
									FoundVectors.Append(Embedding);
								}
							}
						}, QueueData->bShutdownRequested);
				}
				else if (VectorIndex && !AssetCache)
				{
					// Commandlets keep vectors resident without creating a disk cache.
					TArray<float> Embedding;
					for (int64 ID : Extract->CandidateIDs)
					{
						if (QueueData->bShutdownRequested.load(std::memory_order_acquire))
						{
							break;
						}
						if (VectorIndex->TryGetEmbedding(ID, Embedding) && Embedding.Num() == Dim)
						{
							FoundIDs.Add(ID);
							FoundVectors.Append(Embedding);
						}
					}
				}

				TFunction<void(TArray<int64>&&, TArray<float>&&, int32)> Callback = MoveTemp(Extract->Callback);
				AsyncTask(ENamedThreads::GameThread,
					[Callback = MoveTemp(Callback), FoundIDs = MoveTemp(FoundIDs), FoundVectors = MoveTemp(FoundVectors), Dim]() mutable
					{
						Callback(MoveTemp(FoundIDs), MoveTemp(FoundVectors), Dim);
					});
			}
			else if (FPendingIsFailed* IsFailedReq = Query.TryGet<FPendingIsFailed>())
			{
				// Returns the UNION of retryable and pre-processor failed IDs — used by skip-on-retry
				// paths that treat any failure as "don't attempt again during this session".
				TSet<int64> FailedIDs;
				for (int64 ID : IsFailedReq->IDs)
				{
					if (FailedAssets.Contains(ID) || PreProcessorFailedAssets.Contains(ID))
					{
						FailedIDs.Add(ID);
					}
				}

				TFunction<void(TSet<int64>&&)> Callback = MoveTemp(IsFailedReq->Callback);
				AsyncTask(ENamedThreads::GameThread,
					[Callback = MoveTemp(Callback), FailedIDs = MoveTemp(FailedIDs)]() mutable
					{
						Callback(MoveTemp(FailedIDs));
					});
			}
			else if (FPendingIsRetryableFailed* IsRetryableReq = Query.TryGet<FPendingIsRetryableFailed>())
			{
				// Returns only retryable failures (excludes pre-processor). Used by the "Retry failed"
				// button so permanent failures never loop into a retry that will re-fail.
				TSet<int64> FailedIDs;
				for (int64 ID : IsRetryableReq->IDs)
				{
					if (FailedAssets.Contains(ID))
					{
						FailedIDs.Add(ID);
					}
				}

				TFunction<void(TSet<int64>&&)> Callback = MoveTemp(IsRetryableReq->Callback);
				AsyncTask(ENamedThreads::GameThread,
					[Callback = MoveTemp(Callback), FailedIDs = MoveTemp(FailedIDs)]() mutable
					{
						Callback(MoveTemp(FailedIDs));
					});
			}
		}
		if (!ContainsRequests.IsEmpty())
		{
			// Asset-change events can enqueue many single-ID requests; scan once for the entire drain.
			TArray<int64> RequestedIDs;
			for (const FPendingContains& Request : ContainsRequests)
			{
				RequestedIDs.Append(Request.IDs);
			}

			RequestedIDs.Sort();
			TArray<int64> FoundIDs;
			if (AssetCache && !RequestedIDs.IsEmpty())
			{
				ScanCachedRecords(*AssetCache,
					[&RequestedIDs](int64 ID) { return Algo::BinarySearch(RequestedIDs, ID) != INDEX_NONE; },
					[this, &FoundIDs](TArray<FAssetSearchCacheRecord>& Records)
					{
						for (const FAssetSearchCacheRecord& Record : Records)
						{
							if (IsCachedRecordCurrent(Record, IsHybridEnabled()))
							{
								FoundIDs.Add(Record.ID);
							}
						}
					}, QueueData->bShutdownRequested, true);
			}
			else if (!AssetCache)
			{
				for (int64 ID : RequestedIDs)
				{
					if (IsCached(ID))
					{
						FoundIDs.Add(ID);
					}
				}
			}

			FoundIDs.Sort();
			RequestedIDs.Empty();
			for (FPendingContains& Request : ContainsRequests)
			{
				TSet<int64> ContainedIDs;
				for (int64 ID : Request.IDs)
				{
					if (Algo::BinarySearch(FoundIDs, ID) != INDEX_NONE)
					{
						ContainedIDs.Add(ID);
					}
				}
				AsyncTask(ENamedThreads::GameThread,
					[Callback = MoveTemp(Request.Callback), ContainedIDs = MoveTemp(ContainedIDs)]() mutable
					{
						Callback(MoveTemp(ContainedIDs));
					});
			}
		}
	}

	// --- Normal priority: drain and batch process mutations ---

	if (PendingIndexReadEvents.Num() > 0)
	{
		// Make sure all read event are finish before executing any queued modifications
		FTaskGraphInterface::Get().WaitUntilTasksComplete(PendingIndexReadEvents, ENamedThreads::AnyBackgroundHiPriTask);
		PendingIndexReadEvents.Reset();
	}

	const bool bDiscardIndexing = QueueData->bDiscardMutations.exchange(false, std::memory_order_acquire);
	{
		TArray<FPendingMutation, TInlineAllocator<64>> Mutations;
		{
			FPendingMutation Mutation;
			while (Mutations.Num() < 256 && QueueData->PendingMutations.Dequeue(Mutation))
			{
				if (!bDiscardIndexing
					|| (!Mutation.IsType<FMutationAdd>()
						&& !Mutation.IsType<FMutationAddQuantized>()
						&& !Mutation.IsType<FMutationMarkFailed>()))
				{
					Mutations.Add(MoveTemp(Mutation));
				}
			}
		}

		if (Mutations.Num() > 0)
		{
			bool bChanged = false;

			TArray<FMutationSave> DeferredSaves;
			// Apply commands in queue order so a later removal cannot resurrect an earlier add.
			for (int32 CommandIndex = 0; CommandIndex < Mutations.Num(); ++CommandIndex)
			{
				FPendingMutation& Command = Mutations[CommandIndex];
				if (QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
				{
					break;
				}

				if (!Command.IsType<FMutationAdd>() && !Command.IsType<FMutationAddQuantized>())
				{
					QueueData->FlushTextUpdates(*BM25Index);
				}

				if (Command.IsType<FMutationRestoreCaches>())
				{
					for (int32 RetiredIndex = QueueData->RetiredCaches.Num() - 1; RetiredIndex >= 0; --RetiredIndex)
					{
						const TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>& Retired = QueueData->RetiredCaches[RetiredIndex];
						// A rapid re-enable must not read a file while the preceding unload replaces it.
						while (!Retired->Task.IsCompleted() && !QueueData->bShutdownRequested.load(std::memory_order_acquire))
						{
							FPlatformProcess::SleepNoStats(0.001f);
						}
						if (!Retired->Task.IsCompleted())
						{
							break;
						}
						if (!Retired->Cache || (AssetCache && AssetCache->AdoptPending(*Retired->Cache)))
						{
							QueueData->RetiredCaches.RemoveAt(RetiredIndex);
						}
					}

					if (AssetCache)
					{
						PreProcessorFailedAssets.Reset();
						AssetCache->AppendPermanentFailures(PreProcessorFailedAssets);
					}
					bVisibilityDirty = true;
				}
				else if (FMutationOpenCaches* Open = Command.TryGet<FMutationOpenCaches>())
				{
					if (AssetCache && AssetCache->OpenSplit(Open->BasePath, MoveTemp(Open->BaseRoots), [this]() { return QueueData->bShutdownRequested.load(std::memory_order_acquire); }))
					{
						CachePath = MoveTemp(Open->BasePath);
						PreProcessorFailedAssets.Reset();
						AssetCache->AppendPermanentFailures(PreProcessorFailedAssets);
						++CacheGeneration;
						bVisibilityDirty = true;
					}
					else
					{
						UE_LOGF(LogSemanticSearch, Error, "Could not open the base search cache: %ls", *Open->BasePath);
					}
				}
				else if (FMutationMountCache* Mount = Command.TryGet<FMutationMountCache>())
				{
					if (AssetCache && Mount->Session->bActive.load(std::memory_order_acquire))
					{
						if (!AssetCache->Mount(Mount->Session, [this, Session = Mount->Session]() { return !Session->bActive.load(std::memory_order_acquire) || QueueData->bShutdownRequested.load(std::memory_order_acquire); }))
						{
							if (Mount->Session->bActive.load(std::memory_order_acquire) && !QueueData->bShutdownRequested.load(std::memory_order_acquire))
							{
								UE_LOGF(LogSemanticSearch, Error, "Could not attach project search cache: %ls", *Mount->Session->Path);
							}
						}

						PreProcessorFailedAssets.Reset();
						AssetCache->AppendPermanentFailures(PreProcessorFailedAssets);
						++CacheGeneration;
						bVisibilityDirty = true;
					}
				}
				else if (FMutationUnmountCache* Unmount = Command.TryGet<FMutationUnmountCache>())
				{
					if (AssetCache)
					{
						const TSharedPtr<FAssetSearchCache, ESPMode::ThreadSafe> Detached = AssetCache->Detach(Unmount->Session);
						if (Detached)
						{
							TArray<int64> Evicted;
							const bool bComplete = Detached->Enumerate([this, &Evicted, Session = Unmount->Session](const FAssetSearchCacheMetadata& Record)
							{
								if (QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
								{
									return false;
								}

								if (Session->Owns(Record.AssetPath))
								{
									if ((VectorIndex && VectorIndex->Contains(Record.ID)) || BM25Index->Contains(Record.ID))
									{
										Evicted.Add(Record.ID);
									}
									if (VisibleAssetIDs && Algo::BinarySearch(*VisibleAssetIDs, Record.ID) != INDEX_NONE)
									{
										PendingVisibilityUpdates.Add(Record.ID, false);
									}
									RemoveRetryableFailureDirect(Record.ID);
									PreProcessorFailedAssets.Remove(Record.ID);
								}
								return true;
							});

							RemoveResidentAssets(Evicted);
							bVisibilityDirty |= !bComplete;
						}

						TArray<int64> FailedIDs;
						for (const TPair<int64, FRetryableFailure>& Failed : FailedAssets)
						{
							if (Unmount->Session->Owns(Failed.Value.Asset.PackageName.ToString()))
							{
								FailedIDs.Add(Failed.Key);
							}
						}

						for (int64 ID : FailedIDs)
						{
							RemoveRetryableFailureDirect(ID);
						}

						if (Detached)
						{
							AssetCache->SaveAsync(Unmount->Session->Path, []() { return false; }, OnCacheSaveCompleted);
						}

						++CacheGeneration;
						// Stable base membership survives project removal; overlapping permission loads still restart.
						bVisibilityDirty |= QueueData->VisibilityRefresh.IsValid() || PendingResidentIDs.IsValid()
							|| AppliedVisibilityRevision + 1 != Unmount->Revision;
						if (!bVisibilityDirty)
						{
							AppliedVisibilityRevision = Unmount->Revision;
						}

						if (!bVisibilityDirty && Detached)
						{
							BM25Index->Shrink();
							if (VectorIndex)
							{
								VectorIndex->Shrink();
							}
						}
					}
				}
				else if (Command.IsType<FMutationSaveCaches>())
				{
					const auto ShouldCancel = [this]() { return QueueData->bShutdownRequested.load(std::memory_order_acquire); };
					if (AssetCache)
					{
						if (AssetCache->PruneMissingAssets(ShouldCancel))
						{
							AssetCache->SaveAllAsync([]() { return false; }, OnCacheSaveCompleted);
						}
						else
						{
							UE_LOGF(LogSemanticSearch, Error, "Search caches could not be pruned; retaining pending records for retry");
						}
					}
				}
				else if (FMutationSetVectorIndex* SetIndex = Command.TryGet<FMutationSetVectorIndex>())
				{
					SetVectorIndexDirect(MoveTemp(SetIndex->NewVectorIndex));
				}
				else if (Command.IsType<FMutationClearBM25>())
				{
					GetBM25Index().Clear();
				}
				else if (Command.IsType<FMutationResetBM25AndFailed>())
				{
					GetBM25Index().Clear();
					FailedAssets.Empty();
					FailedInRetryScopeCount = 0;
					PurgePreProcessorFailedNotInDirect([](int64) { return false; });
				}
				else if (FMutationSetRetryScope* Scope = Command.TryGet<FMutationSetRetryScope>())
				{
					SetRetryScopeDirect(MoveTemp(Scope->IsInScope));
				}
				else if (FMutationSave* SaveCmd = Command.TryGet<FMutationSave>())
				{
					if (SaveCmd->IndexId == GetIndexId())
					{
						DeferredSaves.RemoveAll([SaveCmd](const FMutationSave& Previous) { return FPaths::IsSamePath(Previous.FilePath, SaveCmd->FilePath); });
						DeferredSaves.Add(MoveTemp(*SaveCmd));
					}
				}
				else if (FMutationRemoveAsset* RemoveAsset = Command.TryGet<FMutationRemoveAsset>())
				{
					RemoveDirect(RemoveAsset->Asset);
				}
				else if (FMutationRemovePath* RemovePath = Command.TryGet<FMutationRemovePath>())
				{
					RemoveDirect(RemovePath->AssetPath);
				}
				else if (FMutationRemoveId* RemoveId = Command.TryGet<FMutationRemoveId>())
				{
					RemoveDirect(RemoveId->AssetId);
				}
				else if (FMutationAdd* AddCmd = Command.TryGet<FMutationAdd>())
				{
					if (AddCmd->IndexId == GetIndexId()
						&& (!AddCmd->Session || AddCmd->Session->bActive.load(std::memory_order_acquire))
						&& Private::GetPackageSavedHash(AddCmd->Asset.PackageName) == AddCmd->PackageHash)
					{
						AddDirect(AddCmd->Asset, AddCmd->Embedding, AddCmd->Caption, AddCmd->Keywords, AddCmd->PackageHash);
					}
				}
				else if (FMutationAddQuantized* QuantizedAdd = Command.TryGet<FMutationAddQuantized>())
				{
					if (QuantizedAdd->IndexId == GetIndexId()
						&& (!QuantizedAdd->Session || QuantizedAdd->Session->bActive.load(std::memory_order_acquire))
						&& Private::GetPackageSavedHash(QuantizedAdd->Asset.PackageName) == QuantizedAdd->PackageHash)
					{
						AddQuantizedDirect(QuantizedAdd->Asset, QuantizedAdd->QuantizedCodes, QuantizedAdd->Caption, QuantizedAdd->Keywords, QuantizedAdd->PackageHash);
					}
				}
				else if (FMutationMarkFailed* Failed = Command.TryGet<FMutationMarkFailed>())
				{
					TMap<int64, FAssetSearchCacheMetadata> PermanentFailures;
					do
					{
						if (Failed->IndexId == GetIndexId()
							&& (!Failed->Session || Failed->Session->bActive.load(std::memory_order_acquire))
							&& Private::GetPackageSavedHash(Failed->Asset.PackageName) == Failed->PackageHash)
						{
							if (IsPreProcessorFailure(Failed->Reason))
							{
								FAssetSearchCacheMetadata& Failure = PermanentFailures.Add(GetAssetIndexID(Failed->Asset));
								Failure.ID = GetAssetIndexID(Failed->Asset);
								Failure.AssetPath = Failed->Asset.GetObjectPathString();
								Failure.PackageHash = Failed->PackageHash;
								Failure.bPermanentFailure = true;
							}
							MarkFailedDirect(MoveTemp(Failed->Asset), Failed->Reason);
						}

						if (CommandIndex + 1 == Mutations.Num() || !Mutations[CommandIndex + 1].IsType<FMutationMarkFailed>())
						{
							break;
						}

						Failed = Mutations[++CommandIndex].TryGet<FMutationMarkFailed>();
					} while (!QueueData->bShutdownRequested.load(std::memory_order_acquire));

					PersistPermanentFailures(MoveTemp(PermanentFailures));
				}
				else if (FMutationClearFailed* Clear = Command.TryGet<FMutationClearFailed>())
				{
					TSet<int64> ClearedIDs;
					do
					{
						RemoveRetryableFailureDirect(Clear->AssetId);
						ClearedIDs.Add(Clear->AssetId);
						if (CommandIndex + 1 == Mutations.Num() || !Mutations[CommandIndex + 1].IsType<FMutationClearFailed>())
						{
							break;
						}
						Clear = Mutations[++CommandIndex].TryGet<FMutationClearFailed>();
					} while (!QueueData->bShutdownRequested.load(std::memory_order_acquire));

					PurgePreProcessorFailedNotInDirect([&ClearedIDs](int64 ID) { return !ClearedIDs.Contains(ID); });
				}
				else if (FMutationPurgePreProcessorFailedNotIn* Purge = Command.TryGet<FMutationPurgePreProcessorFailedNotIn>())
				{
					PurgePreProcessorFailedNotInDirect(Purge->IsValidID);
				}
				bChanged = true;
			}
			QueueData->FlushTextUpdates(*BM25Index);
			if (!QueueData->VisibilityRefresh && !PendingResidentIDs)
			{
				ApplyAssetVisibilityUpdates();
			}

			for (FMutationSave& SaveCmd : DeferredSaves)
			{
				if (SaveCmd.IndexId != GetIndexId() || QueueData->bShutdownRequested.load(std::memory_order_acquire) || IsEngineExitRequested())
				{
					continue;
				}
				if (AssetCache && AssetCache->IsDirty() && !PreProcessorFailedAssets.IsEmpty())
				{
					TSet<int64> StaleFailures;
					ScanCachedRecords(*AssetCache,
						[this](int64 ID) { return PreProcessorFailedAssets.Contains(ID); },
						[&SaveCmd, &StaleFailures](TArray<FAssetSearchCacheRecord>& Records)
						{
							for (const FAssetSearchCacheRecord& Record : Records)
							{
								const FAssetData Asset = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(Record.AssetPath), true);
								if (!Asset.IsValid() || Asset.IsRedirector()
									|| !ISemanticSearchModule::IsInIndexedFolder(Asset.PackageName.ToString(), SaveCmd.IndexedPaths))
								{
									StaleFailures.Add(Record.ID);
								}
							}
						}, QueueData->bShutdownRequested, true);
					PurgePreProcessorFailedNotInDirect([&StaleFailures](int64 ID) { return !StaleFailures.Contains(ID); });
				}

				bChanged = true;
				if (AssetCache)
				{
					const auto ShouldCancel = [this, SavedIndexId = SaveCmd.IndexId]()
					{
						return QueueData->bShutdownRequested.load(std::memory_order_acquire)
							|| IsEngineExitRequested() || SavedIndexId != GetIndexId();
					};
					const bool bSaved = AssetCache->PruneMissingAssets(ShouldCancel) && AssetCache->Save(SaveCmd.FilePath, ShouldCancel);
					if (!bSaved)
					{
						UE_LOGF(LogSemanticSearch, Error, "Asset search cache save did not complete: %ls", *SaveCmd.FilePath);
					}
				}

			}

			if (bChanged)
			{
				UpdateCachedStats();
			}
		}
	}

	ApplyCompletedCacheSaves();

	// Consume the priority boost flag before releasing
	const bool bBoost = QueueData->bPriorityBoostRequested.exchange(false, std::memory_order_acquire);

	const bool bContinueLoading = PendingResidentIDs || (bVisibilityDirty && ActiveVisibilityFilter);
	const bool bReadyDeferredSearch = !QueueData->DeferredSearches.IsEmpty()
		&& !QueueData->VisibilityRefresh && !PendingResidentIDs
		&& AppliedVisibilityRevision == VisibilityRevision.load(std::memory_order_acquire);

	// Release the in-flight flag before checking for new work
	QueueData->bTaskInFlight.store(false, std::memory_order_release);

	// If new work arrived while we were processing, or a priority boost was requested, re-launch
	if (!QueueData->PendingMutations.IsEmpty() || !QueueData->PendingQueries.IsEmpty() || bBoost
		|| bContinueLoading
		|| bReadyDeferredSearch
		|| QueueData->bVisibilityUpdatePending.load(std::memory_order_acquire)
		|| QueueData->bAssetMetadataPending.load(std::memory_order_acquire)
		|| QueueData->bAssetMetadataOverflow.load(std::memory_order_acquire)
		|| QueueData->bSaveCompletionPending.load(std::memory_order_acquire))
	{
		EnsureProcessingTask(bBoost ? UE::Tasks::ETaskPriority::Normal : UE::Tasks::ETaskPriority::BackgroundNormal);
	}
}

// --- End command queue methods ---

void FHybridSearchIndex::EnsureInitialized(int32 EmbeddingDimension, TSharedPtr<IVectorIndex> InitialIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::EnsureInitialized);
	if (bInitialized.load(std::memory_order_relaxed) || EmbeddingDimension <= 0)
	{
		return;
	}

	if (InitialIndex)
	{
		check(InitialIndex->GetDimension() == EmbeddingDimension);
		SetVectorIndexDirect(MoveTemp(InitialIndex));
		UpdateCachedStats();
		return;
	}

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();

	ESemanticSearchIndexType Type = Settings ? Settings->IndexType : ESemanticSearchIndexType::Flat;
	const FString CodebookPath = GetCodebookPath(Type);

	if (!CodebookPath.IsEmpty())
	{
		TArray<uint8> CodebookData;
		if (FPaths::FileExists(CodebookPath) &&
			FFileHelper::LoadFileToArray(CodebookData, *CodebookPath))
		{
			VectorIndex = DeserializeCodebook(Type, CodebookData, EmbeddingDimension);
			if (VectorIndex)
			{
				UE_LOGF(LogSemanticSearch, Log, "Loaded codebook from %ls", *CodebookPath);
				bInitialized.store(true, std::memory_order_release);
				InitializeDiskCache();
				UpdateCachedStats();
				return;
			}
		}
	}

	UE_LOGF(LogSemanticSearch, Display, "No codebook found, creating flat index");
	Type = ESemanticSearchIndexType::Flat;
	VectorIndex = CreateVectorIndex(Type, EmbeddingDimension, Settings);
	USemanticSearchSettings* MutableSettings = GetMutableDefault<USemanticSearchSettings>();
	MutableSettings->IndexType = Type;
	MutableSettings->SaveConfig();
	bInitialized.store(true, std::memory_order_release);
	InitializeDiskCache();
	UpdateCachedStats();
}

TSharedPtr<IVectorIndex> FHybridSearchIndex::GetVectorIndex() const
{
	return VectorIndex;
}

void FHybridSearchIndex::SetVectorIndexDirect(TSharedPtr<IVectorIndex> NewIndex)
{
	++CacheGeneration;
	QueueData->VisibilityTask.Wait();
	QueueData->VisibilityRefresh.Reset();
	bVisibilityDirty = true;
	PendingResidentIDs.Reset();
	QueueData->ResidentReadCursor = {};
	QueueData->ResidentBatch = {};
	VisibleAssetIDs = MakeShared<TArray<int64>>();
	PendingVisibilityUpdates.Empty();
	BM25Index->Clear();
	PreProcessorFailedAssets.Empty();
	VectorIndex = MoveTemp(NewIndex);
	InitializeDiskCache();
	if (VectorIndex)
	{
		bInitialized.store(true, std::memory_order_release);
	}
	// Note: IndexId is NOT changed here. The caller (CancelIndexing) is responsible
	// for calling InvalidateIndexId() before enqueuing SetVectorIndex, so the game
	// thread can capture the correct IndexId for subsequent TriggerIndexing calls.
}

uint32 FHybridSearchIndex::GetIndexId() const
{
	return IndexId.load(std::memory_order_acquire);
}

void FHybridSearchIndex::InvalidateIndexId()
{
	IndexId.store(FGuid::NewGuid().A, std::memory_order_release);
}

bool FHybridSearchIndex::IsHybridEnabled() const
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	return Settings && Settings->bEnableHybridSearch;
}

FBM25Index& FHybridSearchIndex::GetBM25Index()
{
	return *BM25Index;
}

void FHybridSearchIndex::ResetBM25AndFailedState()
{
	QueueData->PendingMutations.Enqueue(
		FPendingMutation(TInPlaceType<FMutationResetBM25AndFailed>{}));
	EnsureProcessingTask();
}

void FHybridSearchIndex::UpdateCachedStats()
{
	TSharedRef<FCachedIndexStats, ESPMode::ThreadSafe> NewStats = MakeShared<FCachedIndexStats, ESPMode::ThreadSafe>();
	NewStats->bIsInitialized = bInitialized.load(std::memory_order_relaxed);
	NewStats->bIsLoading = NewStats->bIsInitialized
		&& AssetCache
		&& (bVisibilityDirty || QueueData->VisibilityRefresh || PendingResidentIDs || AppliedVisibilityRevision != VisibilityRevision.load(std::memory_order_acquire));
	if (VectorIndex)
	{
		NewStats->VectorCount = static_cast<int32>(VectorIndex->GetCount());
		NewStats->Dimension = VectorIndex->GetDimension();
		NewStats->bIsTrained = VectorIndex->IsTrained();
		NewStats->EstimatedVectorMemoryBytes = VectorIndex->EstimateMemoryBytes();
		NewStats->bSupportsQuantization = VectorIndex->SupportsQuantization();
		if (VectorIndex->SupportsQuantization() && VectorIndex->IsTrained())
		{
			NewStats->CodebookHash = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->GetCodebookHash();
		}
	}
	NewStats->BM25Count = static_cast<int32>(BM25Index->GetCount());
	NewStats->EstimatedBM25MemoryBytes = BM25Index->EstimateMemoryBytes();
	NewStats->FailedCount = FailedAssets.Num();
	NewStats->FailedInRetryScopeCount = FailedInRetryScopeCount;
	NewStats->PreProcessorFailedCount = PreProcessorFailedAssets.Num();

	bool bLoadingChanged;
	{
		FScopeLock Lock(&QueueData->CachedStatsLock);
		bLoadingChanged = (QueueData->CachedStats && QueueData->CachedStats->bIsLoading) != NewStats->bIsLoading;
		QueueData->CachedStats = NewStats;
	}

	if (bLoadingChanged)
	{
		AsyncTask(ENamedThreads::GameThread, [this, Revision = Private::FSemanticSearchModule::GetEnabledStateRevision()]()
		{
			if (ISemanticSearchModule::IsEnabled() && Revision == Private::FSemanticSearchModule::GetEnabledStateRevision())
			{
				OnIndexChangedDelegate.Broadcast(true);
			}
		});
	}
}

FSemanticSearchIndexStats FHybridSearchIndex::GetCachedIndexStats() const
{
	TSharedPtr<const FCachedIndexStats, ESPMode::ThreadSafe> Cached;
	{
		FScopeLock Lock(&QueueData->CachedStatsLock);
		Cached = QueueData->CachedStats;
	}
	FSemanticSearchIndexStats Stats;
	if (Cached)
	{
		Stats.VectorCount = Cached->VectorCount;
		Stats.BM25Count = Cached->BM25Count;
		Stats.Dimension = Cached->Dimension;
		Stats.EstimatedVectorMemoryBytes = Cached->EstimatedVectorMemoryBytes;
		Stats.EstimatedBM25MemoryBytes = Cached->EstimatedBM25MemoryBytes;
		Stats.bIsTrained = Cached->bIsTrained;
		Stats.bSupportsQuantization = Cached->bSupportsQuantization;
		Stats.IndexType = Cached->bSupportsQuantization ? ESemanticSearchIndexType::PQ : ESemanticSearchIndexType::Flat;
		Stats.bIsInitialized = Cached->bIsInitialized;
		Stats.bIsLoading = Cached->bIsLoading;
		Stats.FailedCount = Cached->FailedCount;
		Stats.FailedInRetryScopeCount = Cached->FailedInRetryScopeCount;
		Stats.PreProcessorFailedCount = Cached->PreProcessorFailedCount;
	}
	return Stats;
}

FIoHash FHybridSearchIndex::GetCachedCodebookHash() const
{
	TSharedPtr<const FCachedIndexStats, ESPMode::ThreadSafe> Cached;
	{
		FScopeLock Lock(&QueueData->CachedStatsLock);
		Cached = QueueData->CachedStats;
	}
	return Cached ? Cached->CodebookHash : FIoHash();
}

void FHybridSearchIndex::MarkFailedDirect(FAssetData&& Asset, EAssetIndexFailureReason Reason)
{
	const int64 AssetID = GetAssetIndexID(Asset);
	// Drops any previous entry, either to move it to the permanent bucket or to refresh its asset data.
	RemoveRetryableFailureDirect(AssetID);
	if (IsPreProcessorFailure(Reason))
	{
		PreProcessorFailedAssets.Add(AssetID);
	}
	else
	{
		const bool bInRetryScope = !IsInRetryScope || IsInRetryScope(Asset);
		FailedAssets.Add(AssetID, FRetryableFailure{MoveTemp(Asset), bInRetryScope});
		FailedInRetryScopeCount += bInRetryScope ? 1 : 0;
	}
}

void FHybridSearchIndex::PersistPermanentFailures(TMap<int64, FAssetSearchCacheMetadata> Failures)
{
	if (!AssetCache || Failures.IsEmpty())
	{
		return;
	}

	const bool bComplete = ScanCachedRecords(*AssetCache,
		[&Failures](int64 ID) { return Failures.Contains(ID); },
		[this, &Failures](TArray<FAssetSearchCacheRecord>& Records)
		{
			for (FAssetSearchCacheRecord& Record : Records)
			{
				const FAssetSearchCacheMetadata Failure = Failures.FindAndRemoveChecked(Record.ID);
				const bool bSameVersion = Record.PackageHash == Failure.PackageHash;
				if (!bSameVersion)
				{
					// Payloads from another version must not acquire this failure's package hash.
					Record = {};
					static_cast<FAssetSearchCacheMetadata&>(Record) = Failure;
				}

				if (!bSameVersion || !Record.bPermanentFailure)
				{
					Record.bPermanentFailure = true;
					if (!AssetCache->Put(Record))
					{
						UE_LOGF(LogSemanticSearch, Warning, "Could not persist search failure for %ls", *Record.AssetPath);
					}
				}
			}
		}, QueueData->bShutdownRequested);

	if (bComplete)
	{
		// Missing IDs are known only after a successful scan. Never overwrite unseen payloads after an I/O failure.
		for (const TPair<int64, FAssetSearchCacheMetadata>& Pair : Failures)
		{
			FAssetSearchCacheRecord Record;
			static_cast<FAssetSearchCacheMetadata&>(Record) = Pair.Value;
			if (!AssetCache->Put(Record))
			{
				UE_LOGF(LogSemanticSearch, Warning, "Could not persist search failure for %ls", *Record.AssetPath);
			}
		}
	}
}

void FHybridSearchIndex::RemoveRetryableFailureDirect(int64 AssetID)
{
	// Every successful add lands here and almost always misses, so look up before touching the entry.
	if (const FRetryableFailure* Failure = FailedAssets.Find(AssetID))
	{
		FailedInRetryScopeCount -= Failure->bInRetryScope ? 1 : 0;
		FailedAssets.Remove(AssetID);
	}
}

void FHybridSearchIndex::SetRetryScopeDirect(TUniqueFunction<bool(const FAssetData&)>&& IsInScope)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FHybridSearchIndex::SetRetryScopeDirect);
	IsInRetryScope = MoveTemp(IsInScope);
	FailedInRetryScopeCount = 0;
	for (TPair<int64, FRetryableFailure>& Pair : FailedAssets)
	{
		Pair.Value.bInRetryScope = !IsInRetryScope || IsInRetryScope(Pair.Value.Asset);
		FailedInRetryScopeCount += Pair.Value.bInRetryScope ? 1 : 0;
	}
}

void FHybridSearchIndex::PurgePreProcessorFailedNotInDirect(TFunctionRef<bool(int64)> IsValidID)
{
	TSet<int64> Removed;
	for (int64 ID : PreProcessorFailedAssets)
	{
		if (!IsValidID(ID))
		{
			Removed.Add(ID);
		}
	}

	if (Removed.IsEmpty())
	{
		return;
	}

	for (int64 ID : Removed)
	{
		PreProcessorFailedAssets.Remove(ID);
	}

	if (AssetCache)
	{
		ScanCachedRecords(*AssetCache,
			[&Removed](int64 ID) { return Removed.Contains(ID); },
			[this](TArray<FAssetSearchCacheRecord>& Records)
			{
				for (FAssetSearchCacheRecord& Record : Records)
				{
					if (Record.bPermanentFailure)
					{
						Record.bPermanentFailure = false;
						if (Record.bHasVector || Record.bHasText)
						{
							AssetCache->Put(Record);
						}
						else
						{
							AssetCache->Remove(Record.ID);
						}
					}
				}
			}, QueueData->bShutdownRequested);
	}
}

int64 GetAssetIndexID(FStringView AssetPath)
{
	FBlake3 Hasher;
	Hasher.Update(AssetPath.GetData(), AssetPath.Len() * sizeof(TCHAR));
	FBlake3Hash Hash = Hasher.Finalize();
	int64 Result;
	FMemory::Memcpy(&Result, Hash.GetBytes(), sizeof(int64));
	// Ensure non-negative (FAISS uses -1 as sentinel)
	return Result & 0x7FFFFFFFFFFFFFFF;
}

int64 GetAssetIndexID(const FAssetData& Asset)
{
	return GetAssetIndexID(Asset.GetObjectPathString());
}

void FHybridSearchIndex::InitializeDiskCache()
{
	if (!VectorIndex || IsRunningCommandlet())
	{
		return;
	}

	FAssetSearchCachePolicy Policy;
	Policy.Dimension = VectorIndex->GetDimension();
	Policy.VectorBytes = Policy.Dimension * sizeof(float);
	if (VectorIndex->SupportsQuantization())
	{
		const IQuantizedVectorIndex& Quantized = *static_cast<IQuantizedVectorIndex*>(VectorIndex.Get());
		Policy.IndexType = static_cast<uint8>(ESemanticSearchIndexType::PQ);
		Policy.VectorBytes = Quantized.GetCodeSize();
		if (Quantized.IsTrained())
		{
			Policy.Codebook = Quantized.SerializeCodebook();
			Policy.CodebookHash = Quantized.GetCodebookHash();
		}
	}

	if (AssetCache)
	{
		AssetCache->Reset(Policy);
	}
	else
	{
		AssetCache = MakeShared<FSearchCacheCollection, ESPMode::ThreadSafe>();
		AssetCache->Create(CachePath, Policy);
	}
}

void FHybridSearchIndex::CacheRecord(const FAssetData& Asset, TConstArrayView<float> Embedding, TConstArrayView<uint8> Codes,
	FStringView Caption, TConstArrayView<FString> Keywords, const FIoHash& PackageHash)
{
	const int64 ID = GetAssetIndexID(Asset);
	FAssetSearchCacheRecord Record;
	Record.ID = ID;
	Record.AssetPath = Asset.GetObjectPathString();
	Record.PackageHash = PackageHash;
	if (!Codes.IsEmpty())
	{
		Record.Vector.Append(Codes);
	}
	else if (VectorIndex && VectorIndex->SupportsQuantization() && !Embedding.IsEmpty())
	{
		Record.Vector = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->Quantize(Embedding);
	}
	else
	{
		Record.Vector.Append(reinterpret_cast<const uint8*>(Embedding.GetData()), Embedding.Num() * sizeof(float));
	}

	if (IsHybridEnabled())
	{
		Record.Text = FBM25Index::BuildDocument(Record.AssetPath, Caption, Keywords);
	}

	if (AssetCache && !AssetCache->Put(Record))
	{
		UE_LOGF(LogSemanticSearch, Error, "Failed to store cached search data for %ls", *Record.AssetPath);
		return;
	}

	bool bVisible = true;
	if (ActiveVisibilityFilter)
	{
		// Registry snapshots include metadata updates without querying live UObjects on the worker.
		const FAssetData CurrentAsset = IAssetRegistry::GetChecked().GetAssetByObjectPath(GetCachedAssetPath(Record.AssetPath), true);
		bVisible = CurrentAsset.IsValid() && ActiveVisibilityFilter->IsVisible(CurrentAsset);
		PendingVisibilityUpdates.Add(ID, bVisible);
	}

	if (bVisible)
	{
		if (VectorIndex && !Record.Vector.IsEmpty())
		{
			if (VectorIndex->Contains(ID))
			{
				// TODO: Batch replacement IDs per mutation drain to avoid repeated FAISS removal scans.
				VectorIndex->Remove(ID);
			}

			if (VectorIndex->SupportsQuantization())
			{
				static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->AddQuantized(ID, Record.Vector);
			}
			else
			{
				VectorIndex->Add(ID, Embedding);
			}
		}

		if (!Record.Text.IsEmpty())
		{
			// Keep replacement IDs unique and bound retained documents between mutation barriers.
			if (QueueData->TextUpdates.Num() == 256
				|| QueueData->TextUpdateBytes + Record.Text.Num() > 1024 * 1024
				|| QueueData->TextUpdates.ContainsByPredicate([ID](const FCommandQueueData::FTextUpdate& Update) { return Update.ID == ID; }))
			{
				QueueData->FlushTextUpdates(*BM25Index);
			}
			QueueData->TextUpdateBytes += Record.Text.Num();
			QueueData->TextUpdates.Add({ID, MoveTemp(Record.Text)});
		}
	}
	else
	{
		QueueData->FlushTextUpdates(*BM25Index);
		RemoveResidentAssets(MakeArrayView(&ID, 1));
	}
	RemoveRetryableFailureDirect(ID);
	PreProcessorFailedAssets.Remove(ID);
}

void FHybridSearchIndex::AddDirect(const FAssetData& Asset, TConstArrayView<float> Embedding,
	FStringView Caption, TConstArrayView<FString> Keywords, const FIoHash& PackageHash)
{
	if (!Embedding.IsEmpty())
	{
		EnsureInitialized(Embedding.Num());
	}

	CacheRecord(Asset, Embedding, {}, Caption, Keywords, PackageHash);
}

void FHybridSearchIndex::AddQuantizedDirect(const FAssetData& Asset, TConstArrayView<uint8> QuantizedCodes,
	FStringView Caption, TConstArrayView<FString> Keywords, const FIoHash& PackageHash)
{
	check(VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained());
	CacheRecord(Asset, {}, QuantizedCodes, Caption, Keywords, PackageHash);
}

bool FHybridSearchIndex::IsCached(int64 ID) const
{
	return VectorIndex && VectorIndex->Contains(ID) && (!IsHybridEnabled() || BM25Index->Contains(ID));
}

void FHybridSearchIndex::RemoveDirect(const FAssetData& Asset)
{
	RemoveDirect(Asset.GetObjectPathString());
}

void FHybridSearchIndex::RemoveDirect(FStringView AssetPath)
{
	const int64 ID = GetAssetIndexID(AssetPath);
	if (AssetCache)
	{
		AssetCache->Remove(AssetPath, ID);
	}
	PendingVisibilityUpdates.Add(ID, false);
	RemoveResidentAssets(MakeArrayView(&ID, 1));
	RemoveRetryableFailureDirect(ID);
	PreProcessorFailedAssets.Remove(ID);
}

void FHybridSearchIndex::RemoveDirect(int64 AssetID)
{
	if (ActiveVisibilityFilter.IsValid())
	{
		PendingVisibilityUpdates.Add(AssetID, false);
	}

	RemoveResidentAssets(MakeArrayView(&AssetID, 1));
	if (AssetCache)
	{
		AssetCache->Remove(AssetID);
	}

	RemoveRetryableFailureDirect(AssetID);
	PreProcessorFailedAssets.Remove(AssetID);
}

void FHybridSearchIndex::SearchDirect(
	FString QueryText,
	TArray<float> QueryEmbedding,
	int32 K,
	TSharedRef<const TArray<int64>> SharedIDFilter,
	float DistanceCutoff,
	FGraphEventArray* OutIndexReadEvents,
	TFunction<void(TArray<FHybridSearchResult>&&)> Continuation) const
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	const int32 RRFk = Settings ? Settings->RRFConstant : 60;
	const int32 Oversample = Settings ? Settings->RRFOversample : 3;

	// Fetch more candidates than K from each source for better fusion.
	const int32 FetchK = K * Oversample;

	const bool bWantsVector = VectorIndex && QueryEmbedding.Num() > 0;
	const bool bWantsText = IsHybridEnabled() && QueryText.Len() > 0;

	if (!bWantsVector && !bWantsText)
	{
		Continuation(TArray<FHybridSearchResult>{});
		return;
	}

	struct FSearchState
	{
		TArray<FSearchResult> VectorResults;
		TArray<FBM25Result> TextResults;
		// The search try to reuse the larger buffer when doing the sort of the fusion ranking to reduce the physical page miss
		TArray<uint32> VectorScratch;
		TArray<uint32> TextScratch;
		TFunction<void(TArray<FHybridSearchResult>&&)> Continuation;
		int32 K = 0;
		int32 RRFk = 0;
		int32 NumDispatch = 0;

		// Populated by the first search that finished
		bool bFirstWasVector = false;
		int32 N1 = 0;

		TArray<FHybridSearchResult> Results;
		FHashTable IDTable;

		// Pre-created in the dispatch code below so it exists before either
		// continuation runs. First arriver dispatches SeedFusionTable task that calls
		// DispatchSubsequents() at end. Second arriver passes this in prereqs.
		FGraphEventRef FusionTableSeededEvent;

		std::atomic<int32> Pending{0};
	};
	using FSharedState = TSharedPtr<FSearchState, ESPMode::ThreadSafe>;

	// Single-source path: only one of vector/text was dispatched. No fusion.
	auto EmitSingleSourceResults = [](FSharedState State)
	{
		const int32 LocalK = State->K;
		const int32 LocalRRFk = State->RRFk;
		TArray<FSearchResult>& VectorResults = State->VectorResults;
		TArray<FBM25Result>& TextResults = State->TextResults;

		if (VectorResults.Num() == 0 && TextResults.Num() == 0)
		{
			State->Continuation(TArray<FHybridSearchResult>{});
			return;
		}

		if (TextResults.Num() == 0)
		{
			TArray<FHybridSearchResult> Results;
			Results.Reserve(FMath::Min(LocalK, VectorResults.Num()));
			for (int32 i = 0; i < VectorResults.Num() && i < LocalK; ++i)
			{
				FHybridSearchResult R;
				R.ID = VectorResults[i].ID;
				R.VectorDistance = VectorResults[i].Distance;
				R.RRFScore = 1.0f / (LocalRRFk + i + 1);
				Results.Add(R);
			}
			State->Continuation(MoveTemp(Results));
			return;
		}

		// VectorResults empty, TextResults non-empty.
		TArray<FHybridSearchResult> Results;
		Results.Reserve(FMath::Min(LocalK, TextResults.Num()));
		for (int32 i = 0; i < TextResults.Num() && i < LocalK; ++i)
		{
			FHybridSearchResult R;
			R.ID = TextResults[i].ID;
			R.BM25Score = TextResults[i].Score;
			R.RRFScore = 1.0f / (LocalRRFk + i + 1);
			Results.Add(R);
		}
		State->Continuation(MoveTemp(Results));
	};

	// SeedFusionTable: insert the FIRST search list into Results+IDTable.
	auto SeedFusionTable = [](FSharedState State)
	{
		const int32 N1 = State->N1;
		const int32 LocalRRFk = State->RRFk;
		const bool bFirstIsVector = State->bFirstWasVector;

		// IDTable sized for exactly N1 writers
		const uint32 IDTableHashSize = FMath::Max(32u, FMath::RoundUpToPowerOfTwo(static_cast<uint32>(FMath::Max(N1, 1))));
		State->IDTable.Clear(IDTableHashSize, static_cast<uint32>(N1));

		// Reserve up to N1 + N2 in MergeAndRank (we don't know N2 here yet).
		// For now size to N1; MergeAndRank will grow once second arriver lands.
		State->Results.SetNumUninitialized(N1);

		if (N1 == 0)
		{
			// Nothing to do — MergeAndRank will rebuild Results from second list.
			State->FusionTableSeededEvent->DispatchSubsequents();
			return;
		}

		constexpr int32 FusionMinBatchSize = 8192;

		TArray<FHybridSearchResult>& Results = State->Results;
		FHashTable& IDTable = State->IDTable;

		if (bFirstIsVector)
		{
			TArray<FSearchResult>& VectorResults = State->VectorResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: Seed (vector)"),
				N1, FusionMinBatchSize,
				[&Results, &IDTable, &VectorResults, LocalRRFk](int32 i)
				{
					const int64 ID = VectorResults[i].ID;
					FHybridSearchResult& R = Results[i];
					R.ID = ID;
					R.VectorDistance = VectorResults[i].Distance;
					R.BM25Score = -1.0f;
					R.RRFScore = 1.0f / (LocalRRFk + i + 1);
					IDTable.Add_Concurrent(::GetTypeHash(ID), static_cast<uint32>(i));
				});
		}
		else
		{
			TArray<FBM25Result>& TextResults = State->TextResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: Seed (text)"),
				N1, FusionMinBatchSize,
				[&Results, &IDTable, &TextResults, LocalRRFk](int32 i)
				{
					const int64 ID = TextResults[i].ID;
					FHybridSearchResult& R = Results[i];
					R.ID = ID;
					R.VectorDistance = -1.0f;
					R.BM25Score = TextResults[i].Score;
					R.RRFScore = 1.0f / (LocalRRFk + i + 1);
					IDTable.Add_Concurrent(::GetTypeHash(ID), static_cast<uint32>(i));
				});
		}

		State->FusionTableSeededEvent->DispatchSubsequents();
	};

	// MergeAndRank: Start when the second search is finished and the SeedFusionTable has been done
	auto MergeAndRank = [](FSharedState State)
	{
		const int32 LocalK = State->K;
		const int32 LocalRRFk = State->RRFk;
		const int32 N1 = State->N1;
		const bool bSecondIsVector = !State->bFirstWasVector;
		const int32 N2 = bSecondIsVector ? State->VectorResults.Num() : State->TextResults.Num();

		// Edge case: second arriver was empty
		if (N2 == 0)
		{
			TArray<FHybridSearchResult>& Results = State->Results;
			if (Results.Num() > LocalK)
			{
				Results.SetNum(LocalK);
			}
			State->Continuation(MoveTemp(Results));
			return;
		}

		
		TArray<FHybridSearchResult>& Results = State->Results;
		FHashTable& IDTable = State->IDTable;

		TArray<int32> MissL2Idx;
		MissL2Idx.SetNumUninitialized(N2);
		std::atomic<int32> MissCount{0};

		constexpr int32 FusionMinBatchSize = 8192;

		// Merge result that are present for both search
		if (bSecondIsVector)
		{
			TArray<FSearchResult>& VectorResults = State->VectorResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: phase 2 (vector find)"),
				N2, FusionMinBatchSize,
				[&Results, &IDTable, &VectorResults, &MissL2Idx, &MissCount, LocalRRFk](int32 i)
				{
					const int64 ID = VectorResults[i].ID;
					const uint32 Key = ::GetTypeHash(ID);
					int32 HitIdx = -1;
					for (uint32 j = IDTable.First(Key); IDTable.IsValid(j); j = IDTable.Next(j))
					{
						if (Results[j].ID == ID)
						{
							HitIdx = static_cast<int32>(j);
							break;
						}
					}
					if (HitIdx >= 0)
					{
						FHybridSearchResult& R = Results[HitIdx];
						R.VectorDistance = VectorResults[i].Distance;
						R.RRFScore += 1.0f / (LocalRRFk + i + 1);
					}
					else
					{
						const int32 Slot = MissCount.fetch_add(1, std::memory_order_relaxed);
						MissL2Idx[Slot] = i;
					}
				});
		}
		else
		{
			TArray<FBM25Result>& TextResults = State->TextResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: phase 2 (text find)"),
				N2, FusionMinBatchSize,
				[&Results, &IDTable, &TextResults, &MissL2Idx, &MissCount, LocalRRFk](int32 i)
				{
					const int64 ID = TextResults[i].ID;
					const uint32 Key = ::GetTypeHash(ID);
					int32 HitIdx = -1;
					for (uint32 j = IDTable.First(Key); IDTable.IsValid(j); j = IDTable.Next(j))
					{
						if (Results[j].ID == ID)
						{
							HitIdx = static_cast<int32>(j);
							break;
						}
					}
					if (HitIdx >= 0)
					{
						FHybridSearchResult& R = Results[HitIdx];
						R.BM25Score = TextResults[i].Score;
						R.RRFScore += 1.0f / (LocalRRFk + i + 1);
					}
					else
					{
						const int32 Slot = MissCount.fetch_add(1, std::memory_order_relaxed);
						MissL2Idx[Slot] = i;
					}
				});
		}



		const int32 ActualMissCount = MissCount.load(std::memory_order_relaxed);
		Results.SetNumUninitialized(N1 + ActualMissCount);

		// Write the search result that are unique to the second search
		if (bSecondIsVector)
		{
			TArray<FSearchResult>& VectorResults = State->VectorResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: phase 3 (vector miss)"),
				ActualMissCount, FusionMinBatchSize,
				[&Results, &VectorResults, &MissL2Idx, N1, LocalRRFk](int32 m)
				{
					const int32 i = MissL2Idx[m];
					FHybridSearchResult& R = Results[N1 + m];
					R.ID = VectorResults[i].ID;
					R.VectorDistance = VectorResults[i].Distance;
					R.BM25Score = -1.0f;
					R.RRFScore = 1.0f / (LocalRRFk + i + 1);
				});
		}
		else
		{
			TArray<FBM25Result>& TextResults = State->TextResults;
			ParallelFor(TEXT("FHybridSearchIndex::SearchDirect Fusion: phase 3 (text miss)"),
				ActualMissCount, FusionMinBatchSize,
				[&Results, &TextResults, &MissL2Idx, N1, LocalRRFk](int32 m)
				{
					const int32 i = MissL2Idx[m];
					FHybridSearchResult& R = Results[N1 + m];
					R.ID = TextResults[i].ID;
					R.VectorDistance = -1.0f;
					R.BM25Score = TextResults[i].Score;
					R.RRFScore = 1.0f / (LocalRRFk + i + 1);
				});
		}

		// Sort descending by RRF score. Reuse the biggest buffer
		TArray<uint32>& FusionScratch = (State->VectorScratch.Num() >= State->TextScratch.Num())
			? State->VectorScratch
			: State->TextScratch;
		Private::RadixSort(Results, FusionScratch, [](const FHybridSearchResult& R) { return R.RRFScore; }, /*bDescending*/ true);

		if (Results.Num() > LocalK)
		{
			Results.SetNum(LocalK);
		}

		State->Continuation(MoveTemp(Results));
	};

	FSharedState State = MakeShared<FSearchState, ESPMode::ThreadSafe>();
	State->Continuation = MoveTemp(Continuation);
	State->K = K;
	State->RRFk = RRFk;
	State->NumDispatch = (bWantsVector ? 1 : 0) + (bWantsText ? 1 : 0);

	// Pre-create the FusionTableSeeded event ONLY for the two-source case.
	if (State->NumDispatch >= 2)
	{
		State->FusionTableSeededEvent = FGraphEvent::CreateGraphEvent();
	}

	State->Pending.store(State->NumDispatch, std::memory_order_release);

	// Dispatch helper for an arriver: branches on NumDispatch / PrevPending.
	auto OnArrival = [EmitSingleSourceResults, SeedFusionTable, MergeAndRank](FSharedState State, bool bIsVector)
	{
		const int32 PrevPending = State->Pending.fetch_sub(1, std::memory_order_acq_rel);

		if (State->NumDispatch == 1)
		{
			// Only one source dispatched — single-source fast path, no fusion.
			EmitSingleSourceResults(State);
			return;
		}

		// NumDispatch == 2.
		if (PrevPending == 2)
		{
			State->bFirstWasVector = bIsVector;
			State->N1 = bIsVector ? State->VectorResults.Num() : State->TextResults.Num();

			Private::RunOrDispatchIndexWorker(
				[State, SeedFusionTable]() { SeedFusionTable(State); });
		}
		else
		{
			FGraphEventArray Prereqs;
			Prereqs.Add(State->FusionTableSeededEvent);
			Private::RunOrDispatchIndexWorker(
				[State, MergeAndRank]() { MergeAndRank(State); },
				&Prereqs);
		}
	};


	if (bWantsVector)
	{
		FGraphEventRef VectorIndexReadEvent;
		if (OutIndexReadEvents)
		{
			VectorIndexReadEvent = FGraphEvent::CreateGraphEvent();
			OutIndexReadEvents->Add(VectorIndexReadEvent);
		}
		VectorIndex->Search(QueryEmbedding, FetchK, SharedIDFilter, DistanceCutoff, State->VectorScratch,
			MoveTemp(VectorIndexReadEvent),
			[State, OnArrival](TArray<FSearchResult>&& Out)
			{
				State->VectorResults = MoveTemp(Out);
				OnArrival(State, /*bIsVector*/ true);
			});
	}

	if (bWantsText)
	{
		FGraphEventRef BM25IndexReadEvent;
		if (OutIndexReadEvents)
		{
			BM25IndexReadEvent = FGraphEvent::CreateGraphEvent();
			OutIndexReadEvents->Add(BM25IndexReadEvent);
		}
		// TODO: Move into game thread safe function
		const int32 MinShouldMatchPercent = Settings ? Settings->BM25MinShouldMatchPercent : 75;
		BM25Index->Search(QueryText, FetchK, SharedIDFilter, State->TextScratch,
			MoveTemp(BM25IndexReadEvent),
			MinShouldMatchPercent,
			[State, OnArrival](TArray<FBM25Result>&& Out)
			{
				State->TextResults = MoveTemp(Out);
				OnArrival(State, /*bIsVector*/ false);
			});
	}
}

FString FHybridSearchIndex::GetCodebookPath(ESemanticSearchIndexType Type)
{
	const FString Filename = GetCodebookFilename(Type);
	if (Filename.IsEmpty())
	{
		return FString();
	}
	return FPaths::ProjectConfigDir() / TEXT("SemanticSearch") / Filename;
}

bool FHybridSearchIndex::LoadFromFile(const FString& FilePath, const IVectorIndex* ExpectedIndex)
{
	// TODO: Give non-shipped-codebook startup an asynchronous load path; rapid re-enable can wait here for the previous save.
	for (const TSharedRef<FRetiredSearchCache, ESPMode::ThreadSafe>& Retired : QueueData->RetiredCaches)
	{
		Retired->Task.Wait();
	}

	const bool bInitialLoad = !bInitialized.load(std::memory_order_acquire);
	if (bInitialLoad)
	{
		CachePath = FilePath;
	}

	if (IsRunningCommandlet())
	{
		return false;
	}

	TSharedPtr<FSearchCacheCollection, ESPMode::ThreadSafe> Cache = MakeShared<FSearchCacheCollection, ESPMode::ThreadSafe>();
	FAssetSearchCachePolicy Policy;
	TSet<int64> PermanentFailures;
	EAssetSearchCacheOpenResult Result;
	if (!Cache->Open(FilePath, Policy, &PermanentFailures, &Result))
	{
		if (bInitialLoad && Result == EAssetSearchCacheOpenResult::ReadError)
		{
			AssetCache = MoveTemp(Cache);
		}
		return false;
	}

	const ESemanticSearchIndexType Type = static_cast<ESemanticSearchIndexType>(Policy.IndexType);
	if (ExpectedIndex && (ExpectedIndex->GetDimension() != Policy.Dimension
		|| ExpectedIndex->SupportsQuantization() != (Type == ESemanticSearchIndexType::PQ)
		|| (ExpectedIndex->SupportsQuantization()
			&& static_cast<const IQuantizedVectorIndex*>(ExpectedIndex)->GetCodebookHash() != Policy.CodebookHash)))
	{
		return false;
	}

	if (!ExpectedIndex && Type != USemanticSearchSettings::Get()->IndexType)
	{
		return false;
	}

	TSharedPtr<IVectorIndex> EmptyIndex = Type == ESemanticSearchIndexType::PQ
		? DeserializeCodebook(Type, Policy.Codebook, Policy.Dimension)
		: CreateVectorIndex(Type, Policy.Dimension, USemanticSearchSettings::Get());

	if (!EmptyIndex)
	{
		return false;
	}
	if (Type == ESemanticSearchIndexType::PQ)
	{
		const IQuantizedVectorIndex& QuantizedIndex = static_cast<const IQuantizedVectorIndex&>(*EmptyIndex);
		if (QuantizedIndex.GetCodebookHash() != Policy.CodebookHash || QuantizedIndex.GetCodeSize() != Policy.VectorBytes)
		{
			return false;
		}
	}
	else if (Policy.VectorBytes != Policy.Dimension * sizeof(float))
	{
		return false;
	}

	CachePath = FilePath;
	VectorIndex = MoveTemp(EmptyIndex);
	BM25Index->Clear();
	AssetCache = MoveTemp(Cache);
	PreProcessorFailedAssets = MoveTemp(PermanentFailures);
	VisibleAssetIDs = MakeShared<TArray<int64>>();
	bVisibilityDirty = true;
	bInitialized.store(true, std::memory_order_release);
	UpdateCachedStats();
	return true;
}

} // namespace UE::SemanticSearch
