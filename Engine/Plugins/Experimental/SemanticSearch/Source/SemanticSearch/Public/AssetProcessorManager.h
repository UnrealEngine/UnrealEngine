// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StripedMap.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "DerivedDataCacheKey.h"
#include "HAL/CriticalSection.h"
#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IVectorIndex.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::SemanticSearch
{

namespace Private
{
class FSemanticSearchBuildCacheTask;
}

struct FAssetCaptionResult
{
	FString Caption;
	TArray<FString> Keywords;
};

struct FAssetEmbeddingResult
{
	TArray<float> Embedding;
};

class FAssetProcessorManager
{
public:

	SEMANTICSEARCH_API static FAssetProcessorManager& Get();

	SEMANTICSEARCH_API bool StarCachingAsset(FAssetData&& InAssetData);
	SEMANTICSEARCH_API bool GetCaptionData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetCaptionResult&&, FString&&)>&& InOnDataAvailable);
	SEMANTICSEARCH_API bool GetEmbeddingData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetEmbeddingResult&&, FString&&)>&& InOnDataAvailable, bool bBuildOnMiss = true);

	SEMANTICSEARCH_API void SetVectorIndex(TSharedPtr<IVectorIndex> InIndex);
	SEMANTICSEARCH_API TSharedPtr<IVectorIndex> GetVectorIndex() const;

	template<typename FAssetProcessor>
	void RegisterAssetProcessor();

	template<typename FAssetProcessor>
	void UnregisterAssetProcessor();


private:

	FAssetProcessorManager();
	~FAssetProcessorManager();

	SEMANTICSEARCH_API void RegisterAssetProcessor(TSharedRef<IAssetProcessor>&& AssetProcessor);
	SEMANTICSEARCH_API void UnregisterAssetProcessor(UClass& Class);
	void InvalidAssetChildClassesCache(UClass& Class);

	bool GetOrCreateTask(const FAssetData& InAssetData, TFunctionRef<void(const TSharedRef<Private::FSemanticSearchBuildCacheTask>&)> InApply);

	void OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementObjects);
	void OnModuleUnloaded(TConstArrayView<UPackage*> UnloadingPackages);
	void OnHotReloadComplete();

	FDelegateHandle OnObjectsReinstancedHandle;
	FDelegateHandle OnModuleUnloadedHandle;
	FDelegateHandle OnHotReloadCompleteHandle;

	FRWLock AssetTypeToProcessorLock;
	TMap<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>> AssetTypeToProcessor;

	TStripedMap<32, DerivedData::FCacheKey, TSharedRef<Private::FSemanticSearchBuildCacheTask>> BuildsJobs;

	TSharedPtr<IVectorIndex> VectorIndex;
};

template<typename FAssetProcessor>
void FAssetProcessorManager::RegisterAssetProcessor()
{
	static_assert(TIsDerivedFrom<FAssetProcessor, IAssetProcessor>::Value, "Asset Processors must derive from IAssetProcessor");
	RegisterAssetProcessor(MakeShared<FAssetProcessor>());
}

template<typename FAssetProcessor>
void FAssetProcessorManager::UnregisterAssetProcessor()
{
	static_assert(TIsDerivedFrom<FAssetProcessor, IAssetProcessor>::Value, "Asset Processors must derive from IAssetProcessor");
	FAssetProcessor AssetProcessor;
	UnregisterAssetProcessor(AssetProcessor.SupportDerivedClasses(), AssetProcessor.GetSupportedClass());
}

}