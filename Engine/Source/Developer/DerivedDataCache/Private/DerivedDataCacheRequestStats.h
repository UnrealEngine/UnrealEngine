// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataStats.h"
#include "Misc/MonotonicTime.h"

namespace UE::DerivedData { class FCacheStats; }
namespace UE::DerivedData { class FCacheStoreStats; }

namespace UE::DerivedData
{

struct FCacheVisitFrame
{
	FMonotonicTimePoint StartTime;
	FMonotonicTimeSpan QueueTime;
	FCacheStoreIndex StoreIndex;
	uint8 ValuesVersion = 0;
};

struct FCacheStatsVisit
{
	const FCacheStoreRequestStats& Stats;
	FMonotonicTimePoint StartTime;
	FMonotonicTimePoint EndTime;
	FMonotonicTimeSpan QueueTime;
	FCacheStoreIndex StoreIndex;
	ECacheStoreOp Op{};
	ECacheStatsRequestKind Kind{};
	EStatus Status{};
};

void PublishVisitStats(FCacheStoreStats& StoreStats, const FCacheStatsVisit& Visit);
void PublishBucketVisitStats(FCacheStats& CacheStats, FCacheBucket Bucket, const FCacheStatsVisit& Visit);

} // UE::DerivedData
