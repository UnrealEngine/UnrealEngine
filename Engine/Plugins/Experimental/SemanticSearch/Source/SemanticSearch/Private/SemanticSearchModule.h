// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "CoreMinimal.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "AssetRegistry/AssetData.h"
#include "IO/IoHash.h"
#include "TimerManager.h"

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

private:
	void TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss);

	void OnAssetAdded(const FAssetData& AssetData);
	void OnAssetUpdatedOnDisk(const FAssetData& AssetData);
	void OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath);
	void OnAssetRemoved(const FAssetData& AssetData);
	void OnFilesLoaded();

	void OnIndexingStarted();
	void OnIndexingFinished(bool bSuccess);
	void UpdateProgressNotification();
	void DismissProgressNotification();
	void SaveIndex();

	static FString GetSavedIndexPath();

	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;
	FDelegateHandle AssetAddedDelegateHandle;
	FDelegateHandle AssetUpdatedOnDiskDelegateHandle;
	FDelegateHandle AssetRenamedDelegateHandle;
	FDelegateHandle AssetRemovedDelegateHandle;
	FDelegateHandle FilesLoadedDelegateHandle;
	FDelegateHandle PreExitDelegateHandle;

	FProgressNotificationHandle ProgressHandle;
	int32 IndexingTotal = 0;
	int32 IndexingCompleted = 0;
	int32 IndexingFailed = 0;
	FTimerHandle DismissTimerHandle;
	FTimerHandle PeriodicSaveTimerHandle;

	/** Package hashes loaded from saved index, used for staleness checks during startup. */
	TMap<int64, FIoHash> LoadedPackageHashes;
};
}
