// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/CAPI.h"

#include <cstdint>

namespace AutoRTFM
{

struct FAutoRTFMMetrics
{
	uint64_t NumTopLevelTransactionsStarted;  // Tracks the number of top-level transactions that have been started
	uint64_t NumTransactionsStarted;          // Tracks the number of transactions (at any depth) that have been started
	uint64_t NumTransactionsCommitted;        // Tracks the number of transactions (at any depth) that have been committed
	uint64_t NumTransactionsAborted;          // Tracks the number of transactions (at any depth) that have been aborted
	uint64_t NumRequestedAborts;              // Tracks the number of calls to AbortTransaction()
	uint64_t NumRequestedCascadingAborts;     // Tracks the number of calls to CascadingAbortTransaction()
	uint64_t NumRequestedCascadingRetries;    // Tracks the number of calls to CascadingRetryTransaction()
	uint64_t NumTransactionalViolations;      // Tracks the number of AutoRTFM aborts caused by violating transactional rules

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
UE_AUTORTFM_API void ResetAutoRTFMMetrics();

/** Get a snapshot of the current internal metrics. */
UE_AUTORTFM_API FAutoRTFMMetrics GetAutoRTFMMetrics();

}
