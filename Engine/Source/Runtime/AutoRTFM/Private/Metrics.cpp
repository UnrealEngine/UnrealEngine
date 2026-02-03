// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/Metrics.h"
#include "MetricsPriv.h"
#include "Utils.h"
#include <algorithm>  // for std::max
#include <cinttypes>  // for PRIu64
#include <string>

namespace AutoRTFM
{

#if (defined(__AUTORTFM) && __AUTORTFM)

FAutoRTFMMetrics GAutoRTFMMetrics;

void ResetAutoRTFMMetrics()
{
	GAutoRTFMMetrics = {};
}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return GAutoRTFMMetrics;
}

std::string ConvertMetricsToCSV(const FAutoRTFMMetrics& Metrics)
{
	char Buffer[2048];
	int TotalLength = snprintf(Buffer, std::size(Buffer),
		"%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
		Metrics.NumTopLevelTransactionsCompleted, Metrics.NumTransactionsStarted, Metrics.NumTransactionsCommitted,
		Metrics.NumTransactionsAborted, Metrics.NumRequestedAborts, Metrics.NumRequestedCascadingAborts,
		Metrics.NumRequestedCascadingRetries, Metrics.NumTransactionalViolations, Metrics.OverallPeakMemoryUsage,
		Metrics.ActiveTransactionPeakMemoryUsage);
	AUTORTFM_ASSERT(TotalLength > 0);
	AUTORTFM_ASSERT(TotalLength < static_cast<int>(std::size(Buffer)));

	for (uint32_t Entry : Metrics.MemoryUsageHistogram)
	{
		int Appended = snprintf(Buffer + TotalLength, std::size(Buffer) - TotalLength, ",%" PRIu32, Entry);
		AUTORTFM_ASSERT(Appended > 0);

		TotalLength += Appended;
		AUTORTFM_ASSERT(TotalLength < static_cast<int>(std::size(Buffer)));
	}

	return std::string(Buffer);
}

void UpdatePeakMemoryUsageMetrics(size_t MemoryUsed)
{
	GAutoRTFMMetrics.OverallPeakMemoryUsage = std::max(GAutoRTFMMetrics.OverallPeakMemoryUsage, MemoryUsed);
	GAutoRTFMMetrics.ActiveTransactionPeakMemoryUsage = std::max(GAutoRTFMMetrics.ActiveTransactionPeakMemoryUsage, MemoryUsed);
}

void UpdateMemoryUsageHistogram()
{
	// Histogram buckets should saturate, not overflow.
	size_t BucketIndex = AutoRTFM::Log2(GAutoRTFMMetrics.ActiveTransactionPeakMemoryUsage);
	uint32_t& Bucket = GAutoRTFMMetrics.MemoryUsageHistogram[BucketIndex];
	Bucket += AUTORTFM_LIKELY(Bucket < UINT32_MAX);

	// This top-level transaction has completed, so increment the counter and zero out peak memory usage.
	GAutoRTFMMetrics.NumTopLevelTransactionsCompleted++;
	GAutoRTFMMetrics.ActiveTransactionPeakMemoryUsage = 0;
}

#else  // __AUTORTFM off

void ResetAutoRTFMMetrics() {}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return {};
}

#endif

}  // namespace AutoRTFM
