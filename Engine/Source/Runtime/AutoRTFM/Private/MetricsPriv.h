// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Metrics.h"
#include "MemoryStats.h"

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
inline void IncrementNumTransactionsStartedMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumTransactionsStarted += Amount;
}

/** Increments counter for number of transactions committed. */
inline void IncrementNumTransactionsCommittedMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumTransactionsCommitted += Amount;
}

/** Increments counter for number of transactions aborted. */
inline void IncrementNumTransactionsAbortedMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumTransactionsAborted += Amount;
}

/** Increments counter for number of calls to AbortTransaction. */
inline void IncrementNumRequestedAbortsMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumRequestedAborts += Amount;
}

/** Increments counter for number of CascadingAbortTransaction calls. */
inline void IncrementNumRequestedCascadingAbortsMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumRequestedCascadingAborts += Amount;
}

/** Increments counter for number of CascadingRetryTransaction calls. */
inline void IncrementNumRequestedCascadingRetriesMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumRequestedCascadingRetries += Amount;
}

/** Increments counter for number of transactional aborts caused by violating transactionality (unsupported calls or API misuse). */
inline void IncrementNumTransactionalViolationsMetric(size_t Amount = 1)
{
	GAutoRTFMMetrics.NumTransactionalViolations += Amount;
}

/** Updates the peak memory usage metrics with the passed-in value, if it's higher than the current peak value. */
void UpdatePeakMemoryUsageMetrics(size_t MemoryUsed = FMemoryStats::GetTotalBytesAllocated());

/** Updates the memory histogram metric, and resets the current-transaction peak memory usage metric. */
void UpdateMemoryUsageHistogram();

}  // namespace AutoRTFM

#endif
