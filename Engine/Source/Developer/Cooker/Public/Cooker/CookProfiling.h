// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ProfilingDebugging/CookStats.h"

#if ENABLE_COOK_STATS

#include "AnalyticsEventAttribute.h"
#include "Containers/Map.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "DerivedDataCacheUsageStats.h"

#define UE_API COOKER_API

namespace CookProfiling
{
	extern const char* AssetTypesToAccumulate[];

	UE_API void CollectAccumulatedDDCStats(
		TArray<FDerivedDataCacheResourceStat> DDCResourceUsageStats,
		TMap<FString, FDerivedDataCacheResourceStat>& StatsPerAssetType);

	UE_API void CollectAttributesForAccumulatedDDCUsageStats(
		TMap<FString, FDerivedDataCacheResourceStat> StatsPerAssetType,
		TArray<FAnalyticsEventAttribute>& Attributes);

	UE_API void GatherAccumulatedDDCStats(
		TArray<FAnalyticsEventAttribute>& Attributes);
}

#undef UE_API

#endif