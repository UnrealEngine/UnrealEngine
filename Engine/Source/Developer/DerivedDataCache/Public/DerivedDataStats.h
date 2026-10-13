// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/EnumArray.h"
#include "DerivedDataRequestTypes.h"
#include "Misc/MonotonicTime.h"

namespace UE::DerivedData
{

/** Kind of a request or of a cache store visit. */
enum class ECacheStatsRequestKind : uint8
{
	/** Store from the caller. */
	Put,
	/** Query from the caller. */
	Get,
	/** Store of a request resolved by another cache store. */
	Replicate,
	/** Query of a request without fetching or storing it. */
	Probe,
	/** Query of value data that a request is missing. */
	Recover,
	/** Refresh the access time for the stored request. */
	Touch,
};

/** Sizes of reads from and writes to a cache store. */
struct FCacheStatsSizes
{
	/** Size of the raw data and metadata that was read from the cache store. */
	uint64 LogicalRead = 0;
	/** Size of the raw data and metadata that was written to the cache store. */
	uint64 LogicalWrite = 0;
	/** Size of the compressed data and anything else that was read from the cache store. */
	uint64 PhysicalRead = 0;
	/** Size of the compressed data and anything else that was written to the cache store. */
	uint64 PhysicalWrite = 0;

	inline FCacheStatsSizes& operator+=(const FCacheStatsSizes& Other)
	{
		LogicalRead += Other.LogicalRead;
		LogicalWrite += Other.LogicalWrite;
		PhysicalRead += Other.PhysicalRead;
		PhysicalWrite += Other.PhysicalWrite;
		return *this;
	}
};

/** Counts, sizes, and times of the requests or the store visits of one kind. */
struct FCacheStatsCounters
{
	/** Count of requests or visits by the status that they completed with. */
	TEnumArray<uint64, EStatus> CountByStatus{};
	/** Sizes read and written. */
	FCacheStatsSizes Sizes;
	/** Approximate CPU time on the main thread. */
	FMonotonicTimeSpan MainThreadTime;
	/** Approximate CPU time off the main thread. */
	FMonotonicTimeSpan OtherThreadTime;
	/** Wall time taken by the measured operations. */
	FMonotonicTimeSpan WallTime;
	/** Time spent waiting in the queues of cache stores. */
	FMonotonicTimeSpan QueueTime;
	/** Sum of the latency measurements. */
	UE_INTERNAL FMonotonicTimeSpan LatencyTotal;
	/** Count of the latency measurements. */
	UE_INTERNAL uint64 LatencySamples = 0;
};

} // UE::DerivedData
