// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/SharedString.h"
#include "Containers/Array.h"
#include "Containers/Queue.h"
#include "Containers/UnrealString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include <atomic>

namespace UE::SemanticSearch
{

class IAssetProcessor;

namespace Private
{
/**
 * We use a guid in the cpp file to track the version of the data. Make sure to change the guid if those are modified (this will invalidate all the cached data)
 */

struct FEmbeddingDerivedData
{
	TArray<float> Embedding;
};

struct FQuantizedEmbeddingDerivedData
{
	TArray<uint8> QuantizedEmbedding;
};

struct FCaptionDerivedData
{
	FString Caption;
	TArray<FString> Keywords;
};

class FSemanticSearchBuildCacheTask : public DerivedData::FRequestOwner
{
public:
	// InKey must not be empty — passing an empty key will crash. Use GenerateCacheKey and validate before calling.
	static TSharedPtr<FSemanticSearchBuildCacheTask> Create(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InKey);
	static TSharedPtr<FSemanticSearchBuildCacheTask> Create(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InKey);

	FSemanticSearchBuildCacheTask(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InAssetKey);

	void GetEmbeddingData(TUniqueFunction<void (FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage)>&& InOnDataAvailable, bool bBuildOnMiss = true);
	void GetCaptionData(TUniqueFunction<void (FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)>&& InOnDataAvailable);

	void CacheData();

	static DerivedData::FCacheKey GenerateCacheKey(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor);
	static DerivedData::FCacheBucket GetCacheKeyBucket(const TSharedRef<IAssetProcessor>& InAssetProcessor);

private:

	void BuildDerivedData();
	void BroadcastQueuedRequests(FEmbeddingDerivedData&& EmbeddingData, FCaptionDerivedData&& CaptionData, FString&& ErrorMessage);
	void BroadcastQueuedCaptionRequest(FCaptionDerivedData&& CaptionData, FString&& ErrorMessage);
	void BroadcastQueuedEmbeddingRequest(FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage);

	TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> NoLock_GetCaptionRequests();
	TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> NoLock_GetEmbeddingRequest();


	TSharedRef<const FAssetData> Asset;
	TSharedRef<IAssetProcessor> AssetProcessor;
	DerivedData::FCacheKey AssetKey;
	FSharedString DDCRequestName;

	// Acs has a lock for the IsBuildingDerivedData flag but also avoid race condition with the queued Requests
	FRWLock IsBuildingDerivedDataLock;
	bool bIsBuildingDerivedData = false;
	TQueue<TUniqueFunction<void (FEmbeddingDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedEmbeddingRequests;
	TQueue<TUniqueFunction<void (FCaptionDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedCaptionRequests;
	std::atomic<bool> HasActiveEmbeddingRequest = false;
	std::atomic<bool> HasActiveCaptionRequest = false;
};
}
}
