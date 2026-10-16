// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "AssetVisibilityFilter.h"
#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "AssetRegistry/AssetData.h"
#include "IO/IoHash.h"
#include "Tasks/Task.h"
#include "TimerManager.h"

#include <atomic>

class UPackage;
class FObjectPostSaveContext;

DECLARE_LOG_CATEGORY_EXTERN(LogSemanticSearch, Log, All);

namespace UE::SemanticSearch::Private
{

class FSemanticSearchModule : public ISemanticSearchModule
{
public:
	static FSemanticSearchModule& Get();

	/** Capture before async work to reject completions from before a feature transition. Any thread. */
	static uint32 GetEnabledStateRevision();

	virtual TSharedPtr<IEmbeddingProvider> GetEmbeddingProvider() const override;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual void RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider, bool bRebuildIndex) override;
	virtual void Initialize() override;
	virtual bool IsInitialized() const override
	{
		return IsEnabled() && bIsInitialized;
	}
	virtual void IndexAsset(const FAssetData& AssetData) override;
	virtual void IndexAssets(TConstArrayView<FAssetData> Assets) override;
	virtual FSemanticSearchIndexStats GetIndexStats() const override;
	virtual void SwitchIndexType(ESemanticSearchIndexType NewType) override;
	virtual void IndexAllAssets(bool bForceBuild = false) override;
	virtual void RetrainIndex() override;
	virtual void CancelIndexing() override;
	virtual void SetIndexingPending() override;
	virtual void ClearIndexingPending() override;
	virtual bool IsIndexingInProgress() const override;
	virtual void SearchAsync(const FString& QueryText, TConstArrayView<float> QueryEmbedding,
		int32 K, TConstArrayView<int64> IDFilter, float DistanceCutoff,
		TFunction<void(TArray<FHybridSearchResult>&&)> Callback) override;

	/** Returns the cached visibility rules, recapturing them if a permission list or alias changed. Game thread only. */
	TSharedRef<const FAssetVisibilityFilter> GetVisibilityFilter();

private:
	void UpdateEnabledState();
	void RegisterCommands();
	void UnregisterCommands();
	[[nodiscard]] static TUniquePtr<FAutoConsoleCommand> CreateCaptureCommand();
	void StartTrackingEvents();
	void StopTrackingEvents();

	TArray<TUniquePtr<FAutoConsoleCommand>> ConsoleCommands;
	TUniquePtr<FAutoConsoleVariableSink> EnabledStateSink;
	bool bFeatureEnabled = false;

	void MarkVisibilityFilterStale() { bVisibilityFilterStale = true; }

	/** The rest of IndexAllAssets, run on the game thread once its asset filter pass has finished. */
	void IndexFilteredAssets(TArray<FAssetData>&& AssetsToIndex, bool bForceBuild, bool bBuildOnMiss);

	void SwitchToFlatIndex();
	void SwitchToQuantizedIndex( ESemanticSearchIndexType NewType, bool bForceTrain = false, 
		bool bFailIfNoCodebook = false, bool bForceBuild = true);
	void TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss);

	/** Load the shipped PQ codebook for this dimension, or return an empty Flat fallback. */
	TSharedPtr<IVectorIndex> CreateShippedVectorIndex(int32 Dimension) const;

	/** Discard the vector index and BM25 state, respecting the target's shipped-codebook policy.
	 *  Other targets reset to Flat and persist that preference. Caller clears LoadedPackageHashes. */
	void RebuildVectorIndexForProvider(int32 NewDimension);

	/** Dispatch a filtered batch to the processor manager (flat or quantized). Extracted from IndexAllAssets
	 *  so the async failed-set filter can call it after the IsFailedAsync callback fires. */
	void IndexAssetsBatch(TArray<FAssetData> AssetsToIndex, bool bBuildOnMiss);

	void OnAssetAdded(const FAssetData& AssetData);
	void OnPackageSaved(const FString& PackageFileName, UPackage* Package, FObjectPostSaveContext ObjectSaveContext);
	void OnPackageSavedDeferred(FName PackageName, FIoHash ExpectedHash, int32 RetryCount);
	void OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath);
	void OnAssetRemoved(const FAssetData& AssetData);
	void OnFilesLoaded();

	void OnIndexingStarted();
	void OnBatchIndexingStarted(int32 Count);
	/** Reason is None on success and on "not-really-failed" outcomes (cancel, cache miss without build);
	 *  PreProcessor / Provider on actual failures. The progress notification splits PreProcessor out of
	 *  "Failed" so the progress chip reconciles with the persistent retryable-only FailedCount. */
	void OnIndexingFinished(bool bSuccess, uint32 Epoch, EAssetIndexFailureReason Reason = EAssetIndexFailureReason::None);
	void UpdateProgressNotification();
	void DismissProgressNotification();
	void ResetProgressState();
	void SaveIndex();

	static FString GetSavedIndexPath();
	static FString GetPreProcessorFailedPath();

	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;

	/** Startup snapshot so rebuilds keep the same quantizer even if the file changes during the session. */
	TArray<uint8> ShippedCodebookData;

	/** True after Initialize() has loaded the index and started the consumer queue. */
	bool bIsInitialized = false;

	FDelegateHandle AssetAddedDelegateHandle;
	FDelegateHandle PackageSavedDelegateHandle;
	FDelegateHandle AssetRenamedDelegateHandle;
	FDelegateHandle AssetRemovedDelegateHandle;
	FDelegateHandle FilesLoadedDelegateHandle;
	FDelegateHandle PreExitDelegateHandle;

	TSharedPtr<const FAssetVisibilityFilter> VisibilityFilter;
	/** Defer Content Browser subscriptions until visibility rules are first requested. */
	bool bTrackVisibilityChanges = false;
	bool bVisibilityFilterStale = true;
	uint32 VisibilityFilterAliasesRevision = 0;
	/** Permission lists whose OnFilterChanged marks VisibilityFilter stale. */
	TArray<TPair<TWeakPtr<FPathPermissionList>, FDelegateHandle>> VisibilityListSubscriptions;

	FProgressNotificationHandle ProgressHandle;
	FProgressNotificationHandle TrainingProgressHandle;
	int32 IndexingTotal = 0;
	int32 IndexingCompleted = 0;
	/** Retryable failures (Provider). Progress chip shows this under "Failed". */
	int32 IndexingFailed = 0;
	/** Pre-processor failures (permanent). Progress chip shows this under "Errors" separately. */
	int32 IndexingPreProcessorFailed = 0;
	uint32 IndexingEpoch = 0;
	/** Incremented by IndexAllAssets, CancelIndexing and shutdown so a background filter pass can tell it is stale. */
	uint32 IndexAllAssetsPass = 0;
	UE::Tasks::FTask IndexAllAssetsFilterTask;
	FTimerHandle DismissTimerHandle;
	FTimerHandle ProgressUpdateTimerHandle;
	FTimerHandle PeriodicSaveTimerHandle;
	FTimerHandle PendingOpTimeoutHandle;

	/** Set synchronously by UI handlers on click; makes bIsIndexing true before async indexing actually
	 *  starts, so buttons disable visibly at click time. Cleared in OnIndexingStarted/OnBatchIndexingStarted,
	 *  by a safety timer, or by ClearIndexingPending. Game-thread only. */
	bool bHasPendingIndexingOp = false;

	/** Guards against concurrent SwitchIndexType calls. Only accessed on game thread. */
	bool bIsSwitchingIndexType = false;


	/** Minimum number of completed indexing operations before auto-saving on dismiss. */
	static constexpr int32 SaveIndexThreshold = 100;

	/** Package hashes loaded from saved index, used for staleness checks during startup. */
	TMap<int64, FIoHash> LoadedPackageHashes;
	TMap<FName, FTimerHandle> PendingPackageSavedTimers;
	bool bFilesLoaded = false;

	/** Tracks whether a batch indexing operation is in flight (thread-safe, Slate-independent). */
	std::atomic<bool> bIndexingInProgress{false};
};
}
