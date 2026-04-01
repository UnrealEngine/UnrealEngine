// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "AssetRegistry/AssetData.h"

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
	virtual void SetVectorIndex(TSharedPtr<IVectorIndex> InIndex) override;
	virtual void IndexAsset(const FAssetData& AssetData) override;

private:
	static bool IsInIndexedFolder(const FAssetData& AssetData);
	void TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss);

	void OnAssetAdded(const FAssetData& AssetData);
	void OnAssetUpdatedOnDisk(const FAssetData& AssetData);
	void OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath);
	void OnAssetRemoved(const FAssetData& AssetData);

	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;
	FDelegateHandle AssetAddedDelegateHandle;
	FDelegateHandle AssetUpdatedOnDiskDelegateHandle;
	FDelegateHandle AssetRenamedDelegateHandle;
	FDelegateHandle AssetRemovedDelegateHandle;
};
}
