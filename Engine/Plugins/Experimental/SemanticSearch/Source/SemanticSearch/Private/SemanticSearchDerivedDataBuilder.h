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
#include "IO/IoHash.h"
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

	/** Retrieve quantized embedding data from DDC. On miss, builds by fetching the float embedding and quantizing. */
	void GetQuantizedEmbeddingData(const FIoHash& CodebookHash,
		TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)>&& InOnDataAvailable,
		bool bBuildOnMiss = true);

	void CacheData();

	static DerivedData::FCacheKey GenerateCacheKey(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor);
	static DerivedData::FCacheKey GenerateQuantizedCacheKey(const DerivedData::FCacheKey& BaseCacheKey, const FIoHash& CodebookHash);
	static DerivedData::FCacheBucket GetCacheKeyBucket(const TSharedRef<IAssetProcessor>& InAssetProcessor);

private:

	void BuildDerivedData();
	void BuildQuantizedDerivedData(const FIoHash& CodebookHash, bool bBuildOnMiss);
	void BroadcastQueuedRequests(FEmbeddingDerivedData&& EmbeddingData, FCaptionDerivedData&& CaptionData, FString&& ErrorMessage);
	void BroadcastQueuedCaptionRequest(FCaptionDerivedData&& CaptionData, FString&& ErrorMessage);
	void BroadcastQueuedEmbeddingRequest(FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage);
	void BroadcastQueuedQuantizedRequest(FQuantizedEmbeddingDerivedData&& QuantizedData, FString&& ErrorMessage);

	TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> NoLock_GetCaptionRequests();
	TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> NoLock_GetEmbeddingRequest();
	TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)> NoLock_GetQuantizedRequests();


	TSharedRef<const FAssetData> Asset;
	TSharedRef<IAssetProcessor> AssetProcessor;
	DerivedData::FCacheKey AssetKey;
	FSharedString DDCRequestName;

	// Acs has a lock for the IsBuildingDerivedData flag but also avoid race condition with the queued Requests
	FRWLock IsBuildingDerivedDataLock;
	bool bIsBuildingDerivedData = false;
	TQueue<TUniqueFunction<void (FEmbeddingDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedEmbeddingRequests;
	TQueue<TUniqueFunction<void (FCaptionDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedCaptionRequests;
	TQueue<TUniqueFunction<void (FQuantizedEmbeddingDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedQuantizedRequests;
	std::atomic<bool> HasActiveEmbeddingRequest = false;
	std::atomic<bool> HasActiveCaptionRequest = false;
	std::atomic<bool> HasActiveQuantizedRequest = false;
};
}
}
