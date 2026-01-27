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
};

/** Reset the internal metrics tracking back to zero. */
void ResetAutoRTFMMetrics();

/** Get a snapshot of the current internal metrics. */
FAutoRTFMMetrics GetAutoRTFMMetrics();

}
