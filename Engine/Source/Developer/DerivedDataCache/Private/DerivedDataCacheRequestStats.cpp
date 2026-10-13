// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheRequestStats.h"

#include "Async/UniqueLock.h"
#include "DerivedDataCacheStats.h"
#include "DerivedDataPrivate.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CookStats.h"

namespace UE::DerivedData
{

void PublishVisitStats(FCacheStoreStats& StoreStats, const FCacheStatsVisit& Visit)
{
	const FCacheStoreRequestStats& Stats = Visit.Stats;

	TUniqueLock Lock(StoreStats.Mutex);

	FCacheStatsCounters& Counters = StoreStats.Kinds[Visit.Kind];
	++Counters.CountByStatus[Visit.Status];
	Counters.Sizes += Stats.Sizes;
	Counters.MainThreadTime += Stats.MainThreadTime;
	Counters.OtherThreadTime += Stats.OtherThreadTime;
	Counters.WallTime += Visit.EndTime - Visit.StartTime;
	Counters.QueueTime += Visit.QueueTime;

	if (!Stats.Latency.IsInfinity())
	{
		Counters.LatencyTotal += Stats.Latency;
		++Counters.LatencySamples;
		StoreStats.AverageLatency.Add(Visit.StartTime, Visit.EndTime, Stats.Latency.ToSeconds());
	}

	// Consider only physical reads for query-like operations and physical writes for store-like visits
	// because the minimal write-for-query and read-for-store can artificially lower reported rates.
	switch (Visit.Kind)
	{
	case ECacheStatsRequestKind::Get:
	case ECacheStatsRequestKind::Probe:
	case ECacheStatsRequestKind::Recover:
		if (Stats.Sizes.PhysicalRead)
		{
			StoreStats.AveragePhysicalReadSize.Add(Visit.StartTime, Visit.EndTime, double(Stats.Sizes.PhysicalRead));
		}
		break;
	case ECacheStatsRequestKind::Put:
	case ECacheStatsRequestKind::Replicate:
		if (Stats.Sizes.PhysicalWrite)
		{
			StoreStats.AveragePhysicalWriteSize.Add(Visit.StartTime, Visit.EndTime, double(Stats.Sizes.PhysicalWrite));
		}
		break;
	case ECacheStatsRequestKind::Touch:
		break;
	}

	StoreStats.AverageQueueTime.Add(Visit.StartTime - Visit.QueueTime, Visit.StartTime, Visit.QueueTime.ToSeconds());

#if ENABLE_COOK_STATS
	using FCallStats = FCookStats::CallStats;
	using EHitOrMiss = FCallStats::EHitOrMiss;
	using EStatType = FCallStats::EStatType;

	if (Visit.Status != EStatus::Canceled)
	{
		const bool bIsInGameThread = IsInGameThread();
		const bool bIsPut = IsStoreOp(Visit.Op);
		const EHitOrMiss HitOrMiss = Visit.Status == EStatus::Ok ? EHitOrMiss::Hit : EHitOrMiss::Miss;
		const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle64();
		FCallStats& CallStats = bIsPut ? StoreStats.PutStats : StoreStats.GetStats;
		CallStats.Accumulate(HitOrMiss, EStatType::Counter, 1, bIsInGameThread);
		CallStats.Accumulate(HitOrMiss, EStatType::Cycles, int64(Stats.MainThreadTime.ToSeconds() / SecondsPerCycle), /*bIsInGameThread*/ true);
		CallStats.Accumulate(HitOrMiss, EStatType::Cycles, int64(Stats.OtherThreadTime.ToSeconds() / SecondsPerCycle), /*bIsInGameThread*/ false);
		CallStats.Accumulate(HitOrMiss, EStatType::Bytes, bIsPut ? Stats.Sizes.PhysicalWrite : Stats.Sizes.PhysicalRead, bIsInGameThread);
	}
#endif
}

void PublishBucketVisitStats(FCacheStats& CacheStats, const FCacheBucket Bucket, const FCacheStatsVisit& Visit)
{
	const FCacheStoreRequestStats& Stats = Visit.Stats;
	FCacheBucketStats& BucketStats = CacheStats.GetBucket(Bucket);
	TUniqueLock Lock(BucketStats.Mutex);

	const bool bIsPut = IsStoreOp(Visit.Op);
	FCacheStatsCounters& Counters = bIsPut ? BucketStats.Puts : BucketStats.Gets;
	Counters.Sizes.PhysicalRead += Stats.Sizes.PhysicalRead;
	Counters.Sizes.PhysicalWrite += Stats.Sizes.PhysicalWrite;
	Counters.MainThreadTime += Stats.MainThreadTime;
	Counters.OtherThreadTime += Stats.OtherThreadTime;

#if ENABLE_COOK_STATS
	using FCallStats = FCookStats::CallStats;
	using EHitOrMiss = FCallStats::EHitOrMiss;
	using EStatType = FCallStats::EStatType;

	if (Visit.Status != EStatus::Canceled)
	{
		const EHitOrMiss HitOrMiss = Visit.Status == EStatus::Ok ? EHitOrMiss::Hit : EHitOrMiss::Miss;
		const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle64();
		FCallStats& CallStats = bIsPut ? BucketStats.PutStats : BucketStats.GetStats;
		CallStats.Accumulate(HitOrMiss, EStatType::Cycles, int64(Stats.MainThreadTime.ToSeconds() / SecondsPerCycle), /*bIsInGameThread*/ true);
		CallStats.Accumulate(HitOrMiss, EStatType::Cycles, int64(Stats.OtherThreadTime.ToSeconds() / SecondsPerCycle), /*bIsInGameThread*/ false);
		CallStats.Accumulate(HitOrMiss, EStatType::Bytes, bIsPut ? Stats.Sizes.PhysicalWrite : Stats.Sizes.PhysicalRead, IsInGameThread());
	}
#endif
}

} // UE::DerivedData
