// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/EnumArray.h"
#include "Containers/SharedString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataStats.h"
#include "Internationalization/Text.h"
#include "Misc/MonotonicTime.h"
#include "ProfilingDebugging/CookStats.h"

namespace UE::DerivedData { class FCacheStats; }

namespace UE::DerivedData
{

class FTimeAveragedStat
{
public:
	void SetPeriod(FMonotonicTimeSpan NewPeriod) { Period = NewPeriod; }

	void Add(FMonotonicTimePoint StartTime, FMonotonicTimePoint EndTime, double Value);

	/** Calculate and return the average rate at the time. Time must be monotonically increasing. */
	double GetRate(FMonotonicTimePoint Time);

	/** Calculate and return the average value at the time. Time must be monotonically increasing. */
	double GetValue(FMonotonicTimePoint Time);

private:
	void Update(FMonotonicTimePoint Time);

	struct FRange
	{
		FMonotonicTimePoint StartTime;
		FMonotonicTimePoint EndTime;
	};

	struct FValue
	{
		FMonotonicTimePoint Time;
		double Value = 0.0;
	};

	/** Period of time that this stat is averaged over. */
	FMonotonicTimeSpan Period;
	/** Time at which the most recent update occurred. */
	FMonotonicTimePoint LastTime;
	/** Ranges of time that have values. */
	TArray<FRange> ActiveRanges;
	/** Values that start later than the most recent update time. */
	TArray<FValue> StartValues;
	/** Values that end later than the most recent update time. */
	TArray<FValue> EndValues;
	/** Average rate from the last update that had values, or 0. */
	double AverageRate = 0.0;
	/** Average value from the last update that had values, or 0. */
	double AverageValue = 0.0;
	/** Sum of values in the period up to the most recent update time. */
	double AccumulatedValue = 0.0;
	/** Number of values within the period at the most recent update time. */
	int32 AccumulatedValueCount = 0;
	/** Whether values have been added since the last update. */
	bool bUpdatePending = false;
	/** Mutex that can be used to synchronize access to the stat from multiple threads. */
	FMutex Mutex;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FCacheBucketStats final
{
public:
	/** Name of the cache bucket. */
	FCacheBucket Bucket;
	/** Counters for the processing of put requests. */
	FCacheStatsCounters Puts;
	/** Counters for the processing of get requests. */
	FCacheStatsCounters Gets;
	/** Sizes of data recovered from other cache stores. */
	FCacheStatsSizes RecoverSizes;
	/** Count of the requests that touched keys in one or more cache stores. */
	uint64 TouchCount = 0;
	/** Mutex that can be used to synchronize access to the cache buckets stats from multiple threads. */
	mutable FMutex Mutex;

#if ENABLE_COOK_STATS
	FCookStats::CallStats GetStats;
	FCookStats::CallStats PutStats;
#endif
};

class FCacheStoreStats final : public ICacheStoreStats
{
public:
	FCacheStoreStats(FCacheStats& CacheStats, ECacheStoreFlags Flags, const FSharedString& Name);

	/** Sets the flags of the associated cache store. */
	void SetFlags(ECacheStoreFlags Flags);

	FSharedString Type;
	FSharedString Name;
	FSharedString Path;
	FText Status;
	ECacheStoreFlags Flags = ECacheStoreFlags::None;
	ECacheStoreStatusCode StatusCode = ECacheStoreStatusCode::None;
	mutable FMutex Mutex;

	TMap<FString, FString> Attributes;

	FCacheStats& CacheStats;

	TEnumArray<FCacheStatsCounters, ECacheStatsRequestKind> Kinds;
	/** Total size of the data in the cache store, ~0ull indicate that the information is not available */
	uint64 TotalPhysicalSize = ~0ull;

	FTimeAveragedStat AverageLatency;
	FTimeAveragedStat AveragePhysicalReadSize;
	FTimeAveragedStat AveragePhysicalWriteSize;
	FTimeAveragedStat AverageQueueTime;

#if ENABLE_COOK_STATS
	FCookStats::CallStats GetStats;
	FCookStats::CallStats PutStats;
#endif

private:
	void SetType(const FSharedString& Type) final;
	void SetPath(const FSharedString& Path) final;
	void SetStatus(ECacheStoreStatusCode StatusCode, const FText& Status) final;
	void SetAttribute(FStringView Key, FStringView Value) final;
	void AddLatency(FMonotonicTimePoint StartTime, FMonotonicTimePoint EndTime, FMonotonicTimeSpan Latency) final;
	double GetAverageLatency() final;
	void SetTotalPhysicalSize(uint64 TotalPhysicalSize) final;
};

class FCacheStats final
{
public:
	TArray<TUniquePtr<FCacheBucketStats>> BucketStats;
	TArray<TUniquePtr<FCacheStoreStats>> StoreStats;
	mutable FMutex Mutex;

	FCacheBucketStats& GetBucket(FCacheBucket Bucket);
};

} // UE::DerivedData
