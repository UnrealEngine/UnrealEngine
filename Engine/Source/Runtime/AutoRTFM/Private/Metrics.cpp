// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/Metrics.h"
#include "MetricsPriv.h"
#include "Utils.h"
#include <algorithm>  // for std::max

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
