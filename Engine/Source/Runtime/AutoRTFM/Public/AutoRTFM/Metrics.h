// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace AutoRTFM
{

struct FAutoRTFMMetrics
{
	uint64_t NumTopLevelTransactionsStarted;
	uint64_t NumTransactionsStarted;
	uint64_t NumTransactionsCommitted;
	uint64_t NumTransactionsAborted;
	uint64_t NumTransactionsAbortedByRequest;
	uint64_t NumTransactionsAbortedByLanguage;

	uint64_t OverallPeakMemoryUsage;            // Tracks the peak memory usage across all transactions, in bytes
	uint64_t ActiveTransactionPeakMemoryUsage;  // Tracks the peak memory usage within this transaction, in bytes

	// A log2-histogram of transaction memory usage, in bytes.
	// We do not distinguish between committed or aborted transactions in the histogram.
	// [0] indicates the number of finished transactions using no memory.
	// [1] indicates the number of finished transactions using a single byte of memory.
	// [2] indicates the number of finished transactions using between 2 to 3 bytes of memory.
	// [3] indicates the number of finished transactions using between 4 to 7 bytes of memory.
	// and so on.
	using HistogramBucketArray = uint32_t[64];
	HistogramBucketArray MemoryUsageHistogram;
};

/** Reset the internal metrics tracking back to zero. */
void ResetAutoRTFMMetrics();

/** Get a snapshot of the current internal metrics. */
FAutoRTFMMetrics GetAutoRTFMMetrics();

}
