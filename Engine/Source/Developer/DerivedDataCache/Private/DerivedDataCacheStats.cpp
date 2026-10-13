// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheStats.h"

#include "Algo/BinarySearch.h"
#include "DerivedDataPrivate.h"
#include "Logging/StructuredLog.h"

namespace UE::DerivedData
{

void FTimeAveragedStat::Add(FMonotonicTimePoint StartTime, FMonotonicTimePoint EndTime, double Value)
{
	checkf(StartTime <= EndTime, TEXT("StartTime %.3f is later than EndTime %.3f."), StartTime.ToSeconds(), EndTime.ToSeconds());

	TUniqueLock Lock(Mutex);

	if (EndTime <= LastTime - Period)
	{
		// Ignore because the value ended before the active time window.
		return;
	}
	else
	{
		// Queue to subtract when EndTime leaves the active time window.
		const int32 Index = Algo::LowerBoundBy(EndValues, EndTime, &FValue::Time);
		EndValues.Insert({EndTime, Value}, Index);
	}

	if (StartTime < LastTime)
	{
		// Accumulate immediately because the value is within the active time window.
		AccumulatedValue += Value;
		++AccumulatedValueCount;
	}
	else
	{
		// Queue to add when StartTime enters the active time window.
		const int32 Index = Algo::LowerBoundBy(StartValues, StartTime, &FValue::Time);
		StartValues.Insert({StartTime, Value}, Index);
	}

	const int32 Count = ActiveRanges.Num();
	const int32 StartIndex = Algo::LowerBoundBy(ActiveRanges, StartTime, &FRange::EndTime);
	if (StartIndex == Count)
	{
		// StartTime is later than existing ranges. Add a new range.
		ActiveRanges.Add({StartTime, EndTime});
	}
	else
	{
		FRange& StartRange = ActiveRanges[StartIndex];
		if (EndTime < StartRange.StartTime)
		{
			// EndTime is earlier than existing ranges. Add a new range.
			ActiveRanges.Insert({StartTime, EndTime}, StartIndex);
		}
		else if (StartTime != EndTime)
		{
			// Extend the existing range earlier to include StartTime.
			StartRange.StartTime = FMath::Min(StartTime, StartRange.StartTime);

			// Extend the existing range later to include EndTime.
			const int32 EndIndex = Algo::LowerBoundBy(ActiveRanges, EndTime, &FRange::StartTime) - 1;
			StartRange.EndTime = FMath::Max(EndTime, ActiveRanges[EndIndex].EndTime);

			// Remove any ranges that have been subsumed by this range.
			ActiveRanges.RemoveAt(StartIndex + 1, EndIndex - StartIndex, EAllowShrinking::No);
		}
	}

	// Avoid unbounded growth by updating when behind by more than one period.
	if (LastTime + Period < EndTime)
	{
		Update(EndTime);
	}
	else
	{
		bUpdatePending = true;
	}
}

double FTimeAveragedStat::GetRate(FMonotonicTimePoint Time)
{
	TUniqueLock Lock(Mutex);
	if (LastTime < Time || bUpdatePending)
	{
		Update(FMath::Max(LastTime, Time));
	}
	return AverageRate;
}

double FTimeAveragedStat::GetValue(FMonotonicTimePoint Time)
{
	TUniqueLock Lock(Mutex);
	if (LastTime < Time || bUpdatePending)
	{
		Update(FMath::Max(LastTime, Time));
	}
	return AverageValue;
}

void FTimeAveragedStat::Update(FMonotonicTimePoint Time)
{
	bUpdatePending = false;
	LastTime = Time;

	const FMonotonicTimePoint StartTime = Time - Period;
	const FMonotonicTimePoint EndTime = Time;

	// NOTE: Values are not being prorated when entering or exiting their time range.
	//       While this is technically inaccurate, the error will likely be small due
	//       to the use case being requests of one second averaged over one minute.

	// Add values entering the current period.
	int32 StartCount = 0;
	for (const FValue& Value : StartValues)
	{
		if (EndTime < Value.Time)
		{
			break;
		}
		AccumulatedValue += Value.Value;
		++AccumulatedValueCount;
		++StartCount;
	}
	StartValues.RemoveAt(0, StartCount, EAllowShrinking::No);

	// Remove values exiting the current period.
	int32 EndCount = 0;
	for (const FValue& Value : EndValues)
	{
		if (StartTime < Value.Time)
		{
			break;
		}
		AccumulatedValue -= Value.Value;
		--AccumulatedValueCount;
		++EndCount;
	}
	EndValues.RemoveAt(0, EndCount, EAllowShrinking::No);

	// Remove ranges before the current period.
	int32 RangeCount = 0;
	for (const FRange& Range : ActiveRanges)
	{
		if (StartTime < Range.EndTime)
		{
			break;
		}
		++RangeCount;
	}
	ActiveRanges.RemoveAt(0, RangeCount, EAllowShrinking::No);

	// Accumulate active time in the current period.
	FMonotonicTimeSpan ActiveTime;
	for (const FRange& Range : ActiveRanges)
	{
		const FMonotonicTimePoint RangeStart = FMath::Max(Range.StartTime, StartTime);
		const FMonotonicTimePoint RangeEnd = FMath::Min(Range.EndTime, EndTime);
		ActiveTime += RangeEnd - RangeStart;
	}

	if (AccumulatedValueCount)
	{
		AverageRate = !ActiveTime.IsZero() ? AccumulatedValue / ActiveTime.ToSeconds() : 0.0;
		AverageValue = AccumulatedValue / AccumulatedValueCount;
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheStoreStats::FCacheStoreStats(FCacheStats& InCacheStats, ECacheStoreFlags InFlags, const FSharedString& InName)
	: Name(InName)
	, Flags(InFlags)
	, CacheStats(InCacheStats)
{
	const FMonotonicTimeSpan Period = FMonotonicTimeSpan::FromSeconds(60.0);
	AverageLatency.SetPeriod(Period);
	AveragePhysicalReadSize.SetPeriod(Period);
	AveragePhysicalWriteSize.SetPeriod(Period);
	AverageQueueTime.SetPeriod(Period);
}

void FCacheStoreStats::SetFlags(ECacheStoreFlags InFlags)
{
	TUniqueLock Lock(Mutex);
	Flags = InFlags;
}

void FCacheStoreStats::SetType(const FSharedString& InType)
{
	TUniqueLock Lock(Mutex);
	Type = InType;
}

void FCacheStoreStats::SetPath(const FSharedString& InPath)
{
	TUniqueLock Lock(Mutex);
	Path = InPath;
}

void FCacheStoreStats::SetStatus(ECacheStoreStatusCode InStatusCode, const FText& InStatus)
{
	TUniqueLock Lock(Mutex);
	Status = InStatus;
	StatusCode = InStatusCode;
}

void FCacheStoreStats::SetAttribute(FStringView Key, FStringView Value)
{
	TUniqueLock Lock(Mutex);
	Attributes.Emplace(Key, Value);
}

void FCacheStoreStats::AddLatency(FMonotonicTimePoint StartTime, FMonotonicTimePoint EndTime, FMonotonicTimeSpan Latency)
{
	if (!Latency.IsInfinity())
	{
		UE_LOGFMT(LogDerivedDataCache, VeryVerbose, "{Name}: Adding non-request latency of {Latency:.2}ms",
			*Name, Latency.ToMilliseconds());
		AverageLatency.Add(StartTime, EndTime, Latency.ToSeconds());
	}
}

double FCacheStoreStats::GetAverageLatency()
{
	TUniqueLock Lock(Mutex);
	return AverageLatency.GetValue(FMonotonicTimePoint::Now());
}

void FCacheStoreStats::SetTotalPhysicalSize(uint64 InTotalPhysicalSize)
{
	TUniqueLock Lock(Mutex);
	TotalPhysicalSize = InTotalPhysicalSize;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheBucketStats& FCacheStats::GetBucket(FCacheBucket Bucket)
{
	TUniqueLock Lock(Mutex);
	const int32 Index = Algo::LowerBoundBy(BucketStats, Bucket, &FCacheBucketStats::Bucket);
	if (!BucketStats.IsValidIndex(Index) || BucketStats[Index]->Bucket != Bucket)
	{
		FCacheBucketStats* Stats = new FCacheBucketStats;
		Stats->Bucket = Bucket;
		BucketStats.EmplaceAt(Index, Stats);
	}
	return *BucketStats[Index];
}

} // UE::DerivedData
