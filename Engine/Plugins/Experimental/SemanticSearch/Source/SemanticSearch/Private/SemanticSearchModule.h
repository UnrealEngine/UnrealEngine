// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "CoreMinimal.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "AssetRegistry/AssetData.h"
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
	static bool IsInIndexedFolder(const FAssetData& AssetData);
	void TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss);

	void OnAssetAdded(const FAssetData& AssetData);
	void OnAssetUpdatedOnDisk(const FAssetData& AssetData);
	void OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath);
	void OnAssetRemoved(const FAssetData& AssetData);

	void OnIndexingStarted();
	void OnIndexingFinished(bool bSuccess);
	void UpdateProgressNotification();
	void DismissProgressNotification();

	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;
	FDelegateHandle AssetAddedDelegateHandle;
	FDelegateHandle AssetUpdatedOnDiskDelegateHandle;
	FDelegateHandle AssetRenamedDelegateHandle;
	FDelegateHandle AssetRemovedDelegateHandle;

	FProgressNotificationHandle ProgressHandle;
	int32 IndexingTotal = 0;
	int32 IndexingCompleted = 0;
	int32 IndexingFailed = 0;
	FTimerHandle DismissTimerHandle;
};
}
