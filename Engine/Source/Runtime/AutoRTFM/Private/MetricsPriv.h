// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Metrics.h"
#include "MemoryStats.h"
#include "Utils.h"

#include <algorithm>
#include <cstdint>

#if UE_AUTORTFM

namespace AutoRTFM
{

/** Converts an AutoRTFM metrics struct into CSV-formatted text. */
UE_AUTORTFM_API bool ConvertMetricsToCSV(const FAutoRTFMMetrics& Metrics, char* Buffer, int BufferLength);

/**
 * The calling thread's metrics. Only accessible within the AutoRTFM module
 * because thread-local variables cannot be exported from a DLL.
 * constinit lets the compiler skip the on-demand TLS initialization guard on each access.
 */
extern constinit thread_local FAutoRTFMMetrics GAutoRTFMMetrics;

/** Increments counter for number of transactions started. */
inline void IncrementNumTransactionsStartedMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumTransactionsStarted += Amount;
}

/** Increments counter for number of transactions committed. */
inline void IncrementNumTransactionsCommittedMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumTransactionsCommitted += Amount;
}

/** Increments counter for number of transactions aborted. */
inline void IncrementNumTransactionsAbortedMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumTransactionsAborted += Amount;
}

/** Increments counter for number of calls to AbortTransaction. */
inline void IncrementNumRequestedAbortsMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumRequestedAborts += Amount;
}

/** Increments counter for number of CascadingAbortTransaction calls. */
inline void IncrementNumRequestedCascadingAbortsMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumRequestedCascadingAborts += Amount;
}

/** Increments counter for number of CascadingRetryTransaction calls. */
inline void IncrementNumRequestedCascadingRetriesMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumRequestedCascadingRetries += Amount;
}

/** Increments counter for number of transactional aborts caused by violating transactionality (unsupported calls or API misuse). */
inline void IncrementNumTransactionalViolationsMetric(FAutoRTFMMetrics& Metrics, size_t Amount = 1)
{
	Metrics.NumTransactionalViolations += Amount;
}

/** Updates the peak memory usage metrics with the passed-in value, if it's higher than the current peak value. */
inline void SamplePeakMemory(FAutoRTFMMetrics& Metrics, size_t Used = FMemoryStats::GetTotalBytesAllocated())
{
	Metrics.OverallPeakMemoryUsage = std::max<uint64_t>(Metrics.OverallPeakMemoryUsage, Used);
	Metrics.ActiveTransactionPeakMemoryUsage = std::max<uint64_t>(Metrics.ActiveTransactionPeakMemoryUsage, Used);
}

/**
 * Samples peak memory usage, then records the top-level transaction's peak in the memory histogram, counts the
 * transaction as completed and resets the current-transaction peak memory usage metric.
 * Equivalent to SamplePeakMemory() followed by updating the histogram, in a single pass.
 */
inline void CompleteTopLevelTransaction(FAutoRTFMMetrics& Metrics, size_t Used = FMemoryStats::GetTotalBytesAllocated())
{
	const uint64_t Peak = std::max<uint64_t>(Metrics.ActiveTransactionPeakMemoryUsage, Used);
	Metrics.OverallPeakMemoryUsage = std::max<uint64_t>(Metrics.OverallPeakMemoryUsage, Used);

	// Histogram buckets should saturate, not overflow.
	uint32_t& Bucket = Metrics.MemoryUsageHistogram[AutoRTFM::Log2(Peak)];
	Bucket += AUTORTFM_LIKELY(Bucket < UINT32_MAX);

	// This top-level transaction has completed, so increment the counter and zero out peak memory usage.
	Metrics.NumTopLevelTransactionsCompleted++;
	Metrics.ActiveTransactionPeakMemoryUsage = 0;
}

}  // namespace AutoRTFM

#endif
