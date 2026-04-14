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
#include "IO/IoHash.h"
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

struct FAssetQuantizedEmbeddingResult
{
	TArray<uint8> QuantizedCodes;
};

class FAssetProcessorManager
{
public:

	SEMANTICSEARCH_API static FAssetProcessorManager& Get();

	SEMANTICSEARCH_API bool StarCachingAsset(FAssetData&& InAssetData);
	SEMANTICSEARCH_API bool GetCaptionData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetCaptionResult&&, FString&&)>&& InOnDataAvailable);
	SEMANTICSEARCH_API bool GetEmbeddingData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetEmbeddingResult&&, FString&&)>&& InOnDataAvailable, bool bBuildOnMiss = true);
	SEMANTICSEARCH_API bool GetQuantizedEmbeddingData(const FAssetData& InAssetData, const FIoHash& CodebookHash,
		TUniqueFunction<void(FAssetQuantizedEmbeddingResult&&, FString&&)>&& InOnDataAvailable, bool bBuildOnMiss = true);

	/** Returns the processor for the asset's class. May return null. */
	SEMANTICSEARCH_API TSharedPtr<IAssetProcessor> GetProcessorForAsset(const FAssetData& InAssetData) const;

	/** Returns the total number of supported assets in indexed folders. Cached; invalidated on asset registry changes. */
	SEMANTICSEARCH_API int32 GetSupportedAssetCount() const;

	/** Force-invalidate the supported asset count cache (e.g. when IndexedPaths changes). */
	SEMANTICSEARCH_API void InvalidateSupportedAssetCount();

	/** Clear all cached build tasks. Necessary before re-indexing to ensure fresh DDC lookups. */
	SEMANTICSEARCH_API void ClearBuildCache();

	template<typename FAssetProcessor>
	void RegisterAssetProcessor();

	template<typename FAssetProcessor>
	void UnregisterAssetProcessor();


private:

	FAssetProcessorManager();
	~FAssetProcessorManager();

	SEMANTICSEARCH_API void RegisterAssetProcessor(TSharedRef<IAssetProcessor>&& AssetProcessor);
	SEMANTICSEARCH_API void UnregisterAssetProcessor(UClass& Class);
	void PopulateChildClassesCache(UClass& Class, TSharedPtr<IAssetProcessor> Processor);
	int32 ComputeSupportedAssetCount() const;
	void InvalidateSupportedAssetCount(const FAssetData&);

	bool GetOrCreateTask(const FAssetData& InAssetData, TFunctionRef<void(const TSharedRef<Private::FSemanticSearchBuildCacheTask>&)> InApply);

	void OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementObjects);
	void OnModuleUnloaded(TConstArrayView<UPackage*> UnloadingPackages);
	void OnHotReloadComplete();

	FDelegateHandle OnObjectsReinstancedHandle;
	FDelegateHandle OnModuleUnloadedHandle;
	FDelegateHandle OnHotReloadCompleteHandle;
	FDelegateHandle OnAssetAddedHandle;
	FDelegateHandle OnAssetRemovedHandle;

	mutable TAtomic<int32> CachedSupportedAssetCount{-1};
	mutable FRWLock AssetTypeToProcessorLock;
	TMap<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>> AssetTypeToProcessor;

	TStripedMap<32, DerivedData::FCacheKey, TSharedRef<Private::FSemanticSearchBuildCacheTask>> BuildsJobs;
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
	UnregisterAssetProcessor(AssetProcessor.GetSupportedClass());
}

}