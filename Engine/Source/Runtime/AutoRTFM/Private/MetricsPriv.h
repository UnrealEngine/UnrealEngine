// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Metrics.h"

namespace AutoRTFM
{

/** Increments counter for number of top-level transactions started. */
inline void IncrementNumTopLevelTransactionsStartedMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTopLevelTransactionsStarted;
}

/** Increments counter for number of transactions started. */
inline void IncrementNumTransactionsStartedMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTransactionsStarted;
}

/** Increments counter for number of transactions committed. */
inline void IncrementNumTransactionsCommittedMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTransactionsCommitted;
}

/** Increments counter for number of transactions aborted. */
inline void IncrementNumTransactionsAbortedMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTransactionsAborted;
}

/** Increments counter for number of transactions aborted via user request (AbortTransaction). */
inline void IncrementNumTransactionsAbortedByRequestMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTransactionsAbortedByRequest;
}

/** Increments counter for number of transactions aborted due to violating transactionality (e.g. calling a non-closed function). */
inline void IncrementNumTransactionsAbortedByLanguageMetric()
{
	extern AutoRTFM::FAutoRTFMMetrics GAutoRTFMMetrics;
	++GAutoRTFMMetrics.NumTransactionsAbortedByLanguage;
}

}  // namespace AutoRTFM
