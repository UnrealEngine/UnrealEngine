// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM/Metrics.h"
#include "MetricsPriv.h"
#include "Utils.h"
#include <algorithm>  // for std::max
#include <cinttypes>  // for PRIu64
#include <string>

namespace AutoRTFM
{

#if UE_AUTORTFM

constinit thread_local FAutoRTFMMetrics GAutoRTFMMetrics{};

void ResetAutoRTFMMetrics()
{
	GAutoRTFMMetrics = {};
}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return GAutoRTFMMetrics;
}

bool ConvertMetricsToCSV(const FAutoRTFMMetrics& Metrics, char* Buffer, int BufferLength)
{
	int Appended = snprintf(Buffer, BufferLength,
		"%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
		Metrics.NumTopLevelTransactionsCompleted, Metrics.NumTransactionsStarted, Metrics.NumTransactionsCommitted,
		Metrics.NumTransactionsAborted, Metrics.NumRequestedAborts, Metrics.NumRequestedCascadingAborts,
		Metrics.NumRequestedCascadingRetries, Metrics.NumTransactionalViolations, Metrics.OverallPeakMemoryUsage,
		Metrics.ActiveTransactionPeakMemoryUsage);
	if (UNLIKELY(Appended < 0 || Appended >= BufferLength))
	{
		return false;
	}

	Buffer += Appended;
	BufferLength -= Appended;

	for (uint32_t Entry : Metrics.MemoryUsageHistogram)
	{
		Appended = snprintf(Buffer, BufferLength, ",%" PRIu32, Entry);
		if (UNLIKELY(Appended < 0 || Appended >= BufferLength))
		{
			return false;
		}

		Buffer += Appended;
		BufferLength -= Appended;
	}

	return true;
}

#else  // UE_AUTORTFM

void ResetAutoRTFMMetrics() {}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return {};
}

#endif

}  // namespace AutoRTFM
