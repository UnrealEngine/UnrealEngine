// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "AssetRegistry/AssetData.h"
#include "IO/IoHash.h"
#include "TimerManager.h"

class UPackage;
class FObjectPostSaveContext;

DECLARE_LOG_CATEGORY_EXTERN(LogSemanticSearch, Log, All);

namespace UE::SemanticSearch::Private
{

class FSemanticSearchModule : public ISemanticSearchModule
{
public:
	static FSemanticSearchModule& Get();
	virtual TSharedPtr<IEmbeddingProvider> GetEmbeddingProvider() const override;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual void RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider) override;
	virtual void IndexAsset(const FAssetData& AssetData) override;
	virtual void IndexAssets(TConstArrayView<FAssetData> Assets) override;
	virtual FSemanticSearchIndexStats GetIndexStats() const override;
	virtual void SwitchIndexType(ESemanticSearchIndexType NewType) override;
	virtual void IndexAllAssets(bool bForceBuild = false) override;
	virtual void RetrainIndex() override;
	virtual void CancelIndexing() override;
	virtual void SearchAsync(const FString& QueryText, TConstArrayView<float> QueryEmbedding,
		int32 K, TConstArrayView<int64> IDFilter,
		TFunction<void(TArray<FHybridSearchResult>&&)> Callback) override;

private:
	void SwitchToFlatIndex();
	void SwitchToQuantizedIndex(ESemanticSearchIndexType NewType, bool bForceTrain = false);
	void TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss);

	void OnAssetAdded(const FAssetData& AssetData);
	void OnPackageSaved(const FString& PackageFileName, UPackage* Package, FObjectPostSaveContext ObjectSaveContext);
	void OnPackageSavedDeferred(FName PackageName, FIoHash ExpectedHash, int32 RetryCount);
	void OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath);
	void OnAssetRemoved(const FAssetData& AssetData);
	void OnFilesLoaded();

	void OnIndexingStarted();
	void OnBatchIndexingStarted(int32 Count);
	void OnIndexingFinished(bool bSuccess, uint32 Epoch);
	void UpdateProgressNotification();
	void DismissProgressNotification();
	void ResetProgressState();
	void SaveIndex();

	static FString GetSavedIndexPath();

	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;
	FDelegateHandle AssetAddedDelegateHandle;
	FDelegateHandle PackageSavedDelegateHandle;
	FDelegateHandle AssetRenamedDelegateHandle;
	FDelegateHandle AssetRemovedDelegateHandle;
	FDelegateHandle FilesLoadedDelegateHandle;
	FDelegateHandle PreExitDelegateHandle;

	FProgressNotificationHandle ProgressHandle;
	int32 IndexingTotal = 0;
	int32 IndexingCompleted = 0;
	int32 IndexingFailed = 0;
	uint32 IndexingEpoch = 0;
	FTimerHandle DismissTimerHandle;
	FTimerHandle ProgressUpdateTimerHandle;
	FTimerHandle PeriodicSaveTimerHandle;

	/** Guards against concurrent SwitchIndexType calls. Only accessed on game thread. */
	bool bIsSwitchingIndexType = false;


	/** Minimum number of completed indexing operations before auto-saving on dismiss. */
	static constexpr int32 SaveIndexThreshold = 100;

	/** Package hashes loaded from saved index, used for staleness checks during startup. */
	TMap<int64, FIoHash> LoadedPackageHashes;
	TMap<FName, FTimerHandle> PendingPackageSavedTimers;
	bool bFilesLoaded = false;
};
}
