// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreGlobals.h"
#include "MemoryUsageInfoProvider.h"
#include "HAL/LowLevelMemTracker.h"
#include "Misc/OutputDeviceRedirector.h"

#if ENABLE_LOW_LEVEL_MEM_TRACKER

class MEMORYUSAGEQUERIES_API FMemoryUsageInfoProviderLLM : public IMemoryUsageInfoProvider
{
public:
	virtual bool IsProviderAvailable() const override;
	virtual uint64 GetAssetMemoryUsage(FName Asset) const override;
	virtual uint64 GetAssetsMemoryUsage(const TSet<FName>& Assets) const override;
	virtual void GetAllAssetsWithSize(TMap<FName, uint64>& OutAssets) const override;
	virtual uint64 GetAssetsMemoryUsageWithSize(const TSet<FName>& Assets, TMap<FName, uint64>& OutSizes) const override;
	virtual void GetFilteredTagsWithSize(TMap<FName, uint64>& OutTags, ELLMTracker Tracker, ELLMTagSet TagSet, TArray<FLLMTagSetAllocationFilter>& Filters) const;
};

#endif // ENABLE_LOW_LEVEL_MEM_TRACKER
