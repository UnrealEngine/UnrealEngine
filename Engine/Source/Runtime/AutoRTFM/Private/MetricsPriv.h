// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Metrics.h"
#include "MemoryStats.h"

#if (defined(__AUTORTFM) && __AUTORTFM)

namespace AutoRTFM
{

/** Increments counter for number of top-level transactions started. */
inline void IncrementNumTopLevelTransactionsStartedMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTopLevelTransactionsStarted += Amount;
}

/** Increments counter for number of transactions started. */
inline void IncrementNumTransactionsStartedMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTransactionsStarted += Amount;
}

/** Increments counter for number of transactions committed. */
inline void IncrementNumTransactionsCommittedMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTransactionsCommitted += Amount;
}

/** Increments counter for number of transactions aborted. */
inline void IncrementNumTransactionsAbortedMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTransactionsAborted += Amount;
}

/** Increments counter for number of transactions aborted via user request (AbortTransaction). */
inline void IncrementNumTransactionsAbortedByRequestMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTransactionsAbortedByRequest += Amount;
}

/** Increments counter for number of transactions aborted due to violating transactionality (e.g. calling a non-closed function). */
inline void IncrementNumTransactionsAbortedByLanguageMetric(size_t Amount = 1)
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	GAutoRTFMMetrics.NumTransactionsAbortedByLanguage += Amount;
}

/** Updates the peak memory usage metrics with the passed-in value, if it's higher than the current peak value. */
void UpdatePeakMemoryUsageMetrics(size_t MemoryUsed = FMemoryStats::GetTotalBytesAllocated());

/** Updates the memory histogram metric, and resets the current-transaction peak memory usage metric. */
void UpdateMemoryUsageHistogram();

}  // namespace AutoRTFM

#endif