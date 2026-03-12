// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/Queue.h"
#include "Containers/UnrealString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"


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

struct FCaptionDerivedData
{
	FString Caption;
	TArray<FString> Keywords;
};

class FSemanticSearchBuildCacheTask : public DerivedData::FRequestOwner
{
public:
	FSemanticSearchBuildCacheTask(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor);
	FSemanticSearchBuildCacheTask(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor);

	void GetEmbeddingData(TUniqueFunction<void (FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage)>&& InOnDataAvailable);
	void GetCaptionData(TUniqueFunction<void (FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)>&& InOnDataAvailable);

private:
	DerivedData::FCacheKey GenerateCacheKey() const;

	void BuildDerivedData();
	void BroadcastQueuedRequests(FEmbeddingDerivedData&& EmbeddingData, FCaptionDerivedData&& CaptionData, FString&& ErrorMessage);

	TSharedRef<const FAssetData> Asset;
	TSharedRef<IAssetProcessor> AssetProcessor;
	DerivedData::FCacheKey AssetKey;

	// Acs has a lock for the IsBuildingDerivedData flag but also avoid race condition with the queued Requests
	FRWLock IsBuildingDerivedDataLock;
	bool bIsBuildingDerivedData = false;
	TQueue<TUniqueFunction<void (FEmbeddingDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedEmbeddingRequests;
	TQueue<TUniqueFunction<void (FCaptionDerivedData&&, FString&&)>, EQueueMode::Mpsc> QueuedCaptionRequests;
};
}
}
