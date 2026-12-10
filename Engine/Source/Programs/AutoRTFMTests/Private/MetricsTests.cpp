// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "AutoRTFM/Metrics.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "MetricsPriv.h"
#include "Utils.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <thread>

TEST_CASE("Metrics.TransactionCounts")
{
	// Automatic retries inflate our metrics, because everything is run twice. We can get accurate histograms by disabling retry.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	AutoRTFM::ResetAutoRTFMMetrics();

	SECTION("Top-level")
	{
		AutoRTFM::Transact([] {});
		AutoRTFM::Transact([] { AutoRTFM::AbortTransaction(); });

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 2);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 1);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumRequestedAborts == 1);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Nesting")
	{
		AutoRTFM::Transact([]
		{
			AutoRTFM::Transact([] {});
			AutoRTFM::Transact([] {});
			AutoRTFM::Transact([]
			{
				AutoRTFM::Transact([] {});
			});
		});

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 5);
		REQUIRE(Metrics.NumTransactionsCommitted == 5);
		REQUIRE(Metrics.NumTransactionsAborted == 0);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Scoped rollback")
	{
		AutoRTFM::TransactThenOpen([]
		{
			AutoRTFM::StartTransaction();
			AutoRTFM::AbortTransaction();
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 1);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumRequestedAborts == 1);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Scoped commit")
	{
		AutoRTFM::TransactThenOpen([]
		{
			AutoRTFM::StartTransaction();
			AutoRTFM::CommitTransaction();
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 2);
		REQUIRE(Metrics.NumTransactionsAborted == 0);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Cascading abort")
	{
		AutoRTFM::Transact([]
		{
			AutoRTFM::Transact([]
			{
				AutoRTFM::CascadingAbortTransaction();
			});
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 0);
		REQUIRE(Metrics.NumTransactionsAborted == 2);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 1);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Cascading retry")
	{
		bool bShouldRetry = true;

		AutoRTFM::Transact([&]
		{
			AutoRTFM::OnRetry([&]
			{
				bShouldRetry = false;
			});

			AutoRTFM::Transact([&]
			{
				if (bShouldRetry)
				{
					AutoRTFM::CascadingRetryTransaction();
				}
			});
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 2);
		REQUIRE(Metrics.NumTransactionsStarted == 4);
		REQUIRE(Metrics.NumTransactionsCommitted == 2);
		REQUIRE(Metrics.NumTransactionsAborted == 2);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 1);
		REQUIRE(Metrics.NumTransactionalViolations == 0);
	}

	SECTION("Transactional violation - no closed function")
	{
		AutoRTFMTestUtils::FScopedInternalAbortAction Scoped1(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Abort);
		AutoRTFMTestUtils::FScopedEnsureOnInternalAbort Scoped2(false);

		AutoRTFM::Transact([]
		{
			(void)fopen("fopen() is not supported in a closed transaction", "rb");
		});

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 1);
		REQUIRE(Metrics.NumTransactionsCommitted == 0);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 1);
	}

	SECTION("Transactional violation - unreachable")
	{
		AutoRTFMTestUtils::FScopedInternalAbortAction Scoped1(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Abort);
		AutoRTFMTestUtils::FScopedEnsureOnInternalAbort Scoped2(false);

		AutoRTFM::Transact([]
		{
			AutoRTFM::UnreachableIfClosed();
		});

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 1);
		REQUIRE(Metrics.NumTransactionsCommitted == 0);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumRequestedAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingAborts == 0);
		REQUIRE(Metrics.NumRequestedCascadingRetries == 0);
		REQUIRE(Metrics.NumTransactionalViolations == 1);
	}
}

TEST_CASE("Metrics.Histogram")
{
	TArray<uint8> Scratchpad;
	Scratchpad.SetNum(10'000'000);

	// Verify that our histogram bucket array is large enough for any amount of memory we could potentially allocate.
	using HistogramBucketArray = AutoRTFM::FAutoRTFMMetrics::HistogramBucketArray;
	static_assert(std::size(HistogramBucketArray{}) > AutoRTFM::Log2(UINTPTR_MAX));

	// Automatic retries inflate our metrics, because everything is run twice. We can get accurate histograms by disabling retry.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// Start with a clean slate by resetting the metrics.
	AutoRTFM::ResetAutoRTFMMetrics();
	AutoRTFM::FAutoRTFMMetrics ZeroMetrics = AutoRTFM::GetAutoRTFMMetrics();

	// Make sure that after a reset, the peak memory usage is zero and the histogram has no entries.
	REQUIRE(ZeroMetrics.OverallPeakMemoryUsage == 0);
	HistogramBucketArray ZeroHistogram = {};
	static_assert(sizeof(ZeroMetrics.MemoryUsageHistogram) == sizeof(ZeroHistogram));
	REQUIRE(std::equal(std::begin(ZeroMetrics.MemoryUsageHistogram), std::end(ZeroMetrics.MemoryUsageHistogram), std::begin(ZeroHistogram), std::end(ZeroHistogram)));

	// Run a no-op transaction to get a baseline of "peak" memory usage when nothing is going on.
	AutoRTFM::Testing::Commit([] {});
	AutoRTFM::FAutoRTFMMetrics BaselineMetrics = AutoRTFM::GetAutoRTFMMetrics();

	// Make sure that the histogram has exactly one entry for the current peak.
	HistogramBucketArray BaselineHistogram = {};
	BaselineHistogram[AutoRTFM::Log2(BaselineMetrics.OverallPeakMemoryUsage)] = 1;
	REQUIRE(std::equal(std::begin(BaselineMetrics.MemoryUsageHistogram), std::end(BaselineMetrics.MemoryUsageHistogram), std::begin(BaselineHistogram), std::end(BaselineHistogram)));

	SECTION("Abort")
	{
		// Run a transaction which aborts after modifying a large amount of memory. This should affect our peak
		// by at _least_ that much memory, since the write log needs to store every byte touched.
		AutoRTFM::Testing::Abort([&]
		{
			memset(Scratchpad.GetData(), 0x55, Scratchpad.NumBytes());
			AutoRTFM::AbortTransaction();
		});

		// Make sure that AutoRTFM peak memory increased by the size of the scratchpad.
		AutoRTFM::FAutoRTFMMetrics PostAbortMetrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(PostAbortMetrics.OverallPeakMemoryUsage > BaselineMetrics.OverallPeakMemoryUsage + Scratchpad.NumBytes());

		// Make sure that the histogram has two entries--one for the current transaction, and one for the baseline.
		HistogramBucketArray PostAbortHistogram = {};
		PostAbortHistogram[AutoRTFM::Log2(BaselineMetrics.OverallPeakMemoryUsage)] += 1;
		PostAbortHistogram[AutoRTFM::Log2(PostAbortMetrics.OverallPeakMemoryUsage)] += 1;
		REQUIRE(std::equal(std::begin(PostAbortMetrics.MemoryUsageHistogram), std::end(PostAbortMetrics.MemoryUsageHistogram), std::begin(PostAbortHistogram), std::end(PostAbortHistogram)));
	}

	SECTION("Commit")
	{
		// Run two transactions which commit after modifying a large amount of memory.
		for (int Count=0; Count<2; ++Count)
		{
			AutoRTFM::Testing::Commit([&]
			{
				memset(Scratchpad.GetData(), 0xCC, Scratchpad.NumBytes());
			});
		}

		// Make sure that AutoRTFM peak memory increased by the size of the scratchpad.
		AutoRTFM::FAutoRTFMMetrics PostCommitMetrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(PostCommitMetrics.OverallPeakMemoryUsage > BaselineMetrics.OverallPeakMemoryUsage + Scratchpad.NumBytes());

		// Make sure that the histogram has three entries--two for these transactions, and one for the baseline.
		HistogramBucketArray PostCommitHistogram = {};
		PostCommitHistogram[AutoRTFM::Log2(BaselineMetrics.OverallPeakMemoryUsage)] += 1;
		PostCommitHistogram[AutoRTFM::Log2(PostCommitMetrics.OverallPeakMemoryUsage)] += 2;
		REQUIRE(std::equal(std::begin(PostCommitMetrics.MemoryUsageHistogram), std::end(PostCommitMetrics.MemoryUsageHistogram), std::begin(PostCommitHistogram), std::end(PostCommitHistogram)));
	}

	SECTION("Abort, transacting from the open")
	{
		// Run three transactions which abort after recording an open write on the scratchpad. (Actually modifying the scratchpad is superfluous.)
		for (int Count=0; Count<3; ++Count)
		{
			AutoRTFM::TransactThenOpen([&]
			{
				AutoRTFM::StartTransaction();
				AutoRTFM::RecordOpenWrite(Scratchpad.GetData(), Scratchpad.NumBytes());
				AutoRTFM::AbortTransaction();
			});
		}

		// Make sure that AutoRTFM peak memory increased by the size of the scratchpad.
		AutoRTFM::FAutoRTFMMetrics PostAbortMetrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(PostAbortMetrics.OverallPeakMemoryUsage > BaselineMetrics.OverallPeakMemoryUsage + Scratchpad.NumBytes());

		// Make sure that the histogram has four entries--three for these transactions, and one for the baseline.
		HistogramBucketArray PostAbortHistogram = {};
		PostAbortHistogram[AutoRTFM::Log2(BaselineMetrics.OverallPeakMemoryUsage)] += 1;
		PostAbortHistogram[AutoRTFM::Log2(PostAbortMetrics.OverallPeakMemoryUsage)] += 3;
		REQUIRE(std::equal(std::begin(PostAbortMetrics.MemoryUsageHistogram), std::end(PostAbortMetrics.MemoryUsageHistogram), std::begin(PostAbortHistogram), std::end(PostAbortHistogram)));
	}

	SECTION("Commit, transacting from the open")
	{
		// Run four transactions which commit after recording an open write on the scratchpad. (Actually modifying the scratchpad is superfluous.)
		for (int Count=0; Count<4; ++Count)
		{
			AutoRTFM::TransactThenOpen([&]
			{
				AutoRTFM::StartTransaction();
				AutoRTFM::RecordOpenWrite(Scratchpad.GetData(), Scratchpad.NumBytes());
				AutoRTFM::CommitTransaction();
			});
		}

		// Make sure that AutoRTFM peak memory increased by the size of the scratchpad.
		AutoRTFM::FAutoRTFMMetrics PostCommitMetrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(PostCommitMetrics.OverallPeakMemoryUsage > BaselineMetrics.OverallPeakMemoryUsage + Scratchpad.NumBytes());

		// Make sure that the histogram has five entries--four for these transactions, and one for the baseline.
		HistogramBucketArray PostCommitHistogram = {};
		PostCommitHistogram[AutoRTFM::Log2(BaselineMetrics.OverallPeakMemoryUsage)] += 1;
		PostCommitHistogram[AutoRTFM::Log2(PostCommitMetrics.OverallPeakMemoryUsage)] += 4;
		REQUIRE(std::equal(std::begin(PostCommitMetrics.MemoryUsageHistogram), std::end(PostCommitMetrics.MemoryUsageHistogram), std::begin(PostCommitHistogram), std::end(PostCommitHistogram)));
	}
}

TEST_CASE("Metrics.ConvertToCSV")
{
	AutoRTFM::FAutoRTFMMetrics Metrics;

	Metrics.NumTopLevelTransactionsCompleted  = 1001;
	Metrics.NumTransactionsStarted            = 1002;
	Metrics.NumTransactionsCommitted          = 1003;
	Metrics.NumTransactionsAborted            = 1004;
	Metrics.NumRequestedAborts                = 1005;
	Metrics.NumRequestedCascadingAborts       = 1006;
	Metrics.NumRequestedCascadingRetries      = 1007;
	Metrics.NumTransactionalViolations        = 1008;
	Metrics.OverallPeakMemoryUsage            = 1009;
	Metrics.ActiveTransactionPeakMemoryUsage  = 1010;

	uint32 Filler = 2001;
	for (uint32_t& Entry : Metrics.MemoryUsageHistogram)
	{
		Entry = Filler++;
	}

	char Text[2048];
	REQUIRE(AutoRTFM::ConvertMetricsToCSV(Metrics, Text, std::size(Text)));
	REQUIRE(0 == strcmp(Text,
		"1001,1002,1003,1004,1005,1006,1007,1008,1009,1010,"
		"2001,2002,2003,2004,2005,2006,2007,2008,2009,2010,"
		"2011,2012,2013,2014,2015,2016,2017,2018,2019,2020,"
		"2021,2022,2023,2024,2025,2026,2027,2028,2029,2030,"
		"2031,2032,2033,2034,2035,2036,2037,2038,2039,2040,"
		"2041,2042,2043,2044,2045,2046,2047,2048,2049,2050,"
		"2051,2052,2053,2054,2055,2056,2057,2058,2059,2060,"
		"2061,2062,2063,2064"));
}

TEST_CASE("Metrics.AutoRetryCountsTopLevelCorrectly")
{
	AutoRTFM::ResetAutoRTFMMetrics();
	AutoRTFM::Transact([&] {});
	AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();

	// If retries are enabled, this will evaluate as `2 == 1+1` due to the automatic abort-and-retry mechanism inside Transact.
	REQUIRE(Metrics.NumTopLevelTransactionsCompleted == Metrics.NumTransactionsCommitted + Metrics.NumTransactionsAborted);

	// Confirm that the number of histogram entries matches the number of top-level transactions.
	size_t HistogramEntries = 0;
	for (uint32_t Entry : Metrics.MemoryUsageHistogram)
	{
		HistogramEntries += Entry;
	}

	REQUIRE(Metrics.NumTopLevelTransactionsCompleted == HistogramEntries);
}

namespace
{
	uint64_t SumHistogram(const AutoRTFM::FAutoRTFMMetrics& Metrics)
	{
		uint64_t Sum = 0;
		for (uint32_t Entry : Metrics.MemoryUsageHistogram)
		{
			Sum += Entry;
		}
		return Sum;
	}
}

// These tests call the private metrics helpers, which is sometimes not so fine.
#if !defined(AUTORTFMTESTS_NO_PEEKING_AT_PRIVATES)

namespace
{
	// Reference copy of the legacy implementation, operating on a local struct instead of thread-local storage.
	void ReferenceUpdatePeakMemoryUsageMetrics(AutoRTFM::FAutoRTFMMetrics& Metrics, size_t MemoryUsed)
	{
		Metrics.OverallPeakMemoryUsage = std::max<uint64_t>(Metrics.OverallPeakMemoryUsage, MemoryUsed);
		Metrics.ActiveTransactionPeakMemoryUsage = std::max<uint64_t>(Metrics.ActiveTransactionPeakMemoryUsage, MemoryUsed);
	}

	void ReferenceUpdateMemoryUsageHistogram(AutoRTFM::FAutoRTFMMetrics& Metrics)
	{
		size_t BucketIndex = AutoRTFM::Log2(Metrics.ActiveTransactionPeakMemoryUsage);
		uint32_t& Bucket = Metrics.MemoryUsageHistogram[BucketIndex];
		Bucket += Bucket < UINT32_MAX;

		Metrics.NumTopLevelTransactionsCompleted++;
		Metrics.ActiveTransactionPeakMemoryUsage = 0;
	}

	bool MetricsEqual(const AutoRTFM::FAutoRTFMMetrics& A, const AutoRTFM::FAutoRTFMMetrics& B)
	{
		return memcmp(&A, &B, sizeof(A)) == 0;
	}
}

TEST_CASE("Metrics.CompleteTopLevelMatchesReference")
{
	// A small deterministic PRNG so failures are reproducible.
	uint64_t State = 0x9E3779B97F4A7C15ull;
	auto Next = [&State]() -> uint64_t
	{
		State ^= State << 13;
		State ^= State >> 7;
		State ^= State << 17;
		return State;
	};

	// Produces values across many orders of magnitude, including zero and very large values.
	auto NextUsed = [&Next]() -> size_t
	{
		const uint64_t Raw = Next();
		switch (Raw % 8)
		{
		case 0: return 0;
		case 1: return 1;
		case 2: return Raw >> 56;
		case 3: return Raw >> 44;
		case 4: return Raw >> 32;
		case 5: return Raw >> 16;
		case 6: return static_cast<size_t>(Raw);
		default: return static_cast<size_t>(1) << ((Raw >> 8) % 63);
		}
	};

	AutoRTFM::FAutoRTFMMetrics Reference = {};
	AutoRTFM::FAutoRTFMMetrics Actual = {};

	for (int Iteration = 0; Iteration < 20000; ++Iteration)
	{
		// Zero or more nested commits / aborts sampling the peak.
		const uint64_t NumNested = Next() % 4;
		for (uint64_t Nested = 0; Nested < NumNested; ++Nested)
		{
			const size_t Used = NextUsed();
			ReferenceUpdatePeakMemoryUsageMetrics(Reference, Used);
			AutoRTFM::SamplePeakMemory(Actual, Used);
			REQUIRE(MetricsEqual(Reference, Actual));
		}

		const size_t Used = NextUsed();
		ReferenceUpdatePeakMemoryUsageMetrics(Reference, Used);
		ReferenceUpdateMemoryUsageHistogram(Reference);
		AutoRTFM::CompleteTopLevelTransaction(Actual, Used);
		REQUIRE(MetricsEqual(Reference, Actual));
	}

	REQUIRE(Actual.NumTopLevelTransactionsCompleted == 20000);
	REQUIRE(SumHistogram(Actual) == 20000);
	REQUIRE(Actual.ActiveTransactionPeakMemoryUsage == 0);
}

TEST_CASE("Metrics.HistogramSaturates")
{
	const size_t Used = 12345;
	AutoRTFM::FAutoRTFMMetrics Reference = {};
	AutoRTFM::FAutoRTFMMetrics Actual = {};
	const size_t BucketIndex = AutoRTFM::Log2(static_cast<uint64_t>(Used));
	Reference.MemoryUsageHistogram[BucketIndex] = UINT32_MAX;
	Actual.MemoryUsageHistogram[BucketIndex] = UINT32_MAX;

	ReferenceUpdatePeakMemoryUsageMetrics(Reference, Used);
	ReferenceUpdateMemoryUsageHistogram(Reference);
	AutoRTFM::CompleteTopLevelTransaction(Actual, Used);

	REQUIRE(Actual.MemoryUsageHistogram[BucketIndex] == UINT32_MAX);
	REQUIRE(SumHistogram(Actual) == UINT32_MAX);
	REQUIRE(Actual.NumTopLevelTransactionsCompleted == 1);
	REQUIRE(Actual.ActiveTransactionPeakMemoryUsage == 0);
	REQUIRE(MetricsEqual(Reference, Actual));
}

#endif // !defined(AUTORTFMTESTS_NO_PEEKING_AT_PRIVATES)

TEST_CASE("Metrics.ThousandNoOps")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	AutoRTFM::ResetAutoRTFMMetrics();

	for (int Count = 0; Count < 1000; ++Count)
	{
		AutoRTFM::Transact([] {});
	}

	AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
	REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1000);
	REQUIRE(Metrics.NumTransactionsStarted == 1000);
	REQUIRE(Metrics.NumTransactionsCommitted == 1000);
	REQUIRE(SumHistogram(Metrics) == 1000);
	REQUIRE(Metrics.ActiveTransactionPeakMemoryUsage == 0);
}

TEST_CASE("Metrics.NestedAbortNoHistogram")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	AutoRTFM::ResetAutoRTFMMetrics();

	TArray<uint8> Scratchpad;
	Scratchpad.SetNum(1'000'000);

	AutoRTFM::FAutoRTFMMetrics MidMetrics = {};
	AutoRTFM::Transact([&]
	{
		AutoRTFM::Transact([&]
		{
			memset(Scratchpad.GetData(), 0x55, Scratchpad.NumBytes());
			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Open([&] { MidMetrics = AutoRTFM::GetAutoRTFMMetrics(); });
	});

	// The nested abort sampled the peak, but only a top-level transaction adds a histogram entry.
	REQUIRE(MidMetrics.NumTransactionsAborted == 1);
	REQUIRE(MidMetrics.NumTopLevelTransactionsCompleted == 0);
	REQUIRE(SumHistogram(MidMetrics) == 0);
	REQUIRE(MidMetrics.OverallPeakMemoryUsage > 0);
	REQUIRE(MidMetrics.ActiveTransactionPeakMemoryUsage == MidMetrics.OverallPeakMemoryUsage);

	AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
	REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
	REQUIRE(SumHistogram(Metrics) == 1);
	REQUIRE(Metrics.ActiveTransactionPeakMemoryUsage == 0);
	REQUIRE(Metrics.OverallPeakMemoryUsage >= MidMetrics.OverallPeakMemoryUsage);
}

TEST_CASE("Metrics.ResetMidSequence")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	AutoRTFM::ResetAutoRTFMMetrics();

	SECTION("Between transactions")
	{
		for (int Count = 0; Count < 3; ++Count)
		{
			AutoRTFM::Transact([] {});
		}

		AutoRTFM::ResetAutoRTFMMetrics();
		AutoRTFM::FAutoRTFMMetrics Zeroed = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Zeroed.NumTopLevelTransactionsCompleted == 0);
		REQUIRE(Zeroed.OverallPeakMemoryUsage == 0);
		REQUIRE(SumHistogram(Zeroed) == 0);

		for (int Count = 0; Count < 2; ++Count)
		{
			AutoRTFM::Transact([] {});
		}

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 2);
		REQUIRE(SumHistogram(Metrics) == 2);
		REQUIRE(Metrics.ActiveTransactionPeakMemoryUsage == 0);
	}

	SECTION("During a transaction")
	{
		AutoRTFM::Transact([]
		{
			AutoRTFM::Open([] { AutoRTFM::ResetAutoRTFMMetrics(); });
		});

		// The reset discarded the start of the transaction, but its completion is still recorded once.
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsCompleted == 1);
		REQUIRE(SumHistogram(Metrics) == 1);
		REQUIRE(Metrics.ActiveTransactionPeakMemoryUsage == 0);
	}
}

TEST_CASE("Metrics.SecondThreadIndependent")
{
	AutoRTFM::ResetAutoRTFMMetrics();
	AutoRTFM::Transact([] {});
	const AutoRTFM::FAutoRTFMMetrics Before = AutoRTFM::GetAutoRTFMMetrics();

	AutoRTFM::FAutoRTFMMetrics ThreadInitial = {};
	AutoRTFM::FAutoRTFMMetrics ThreadFinal = {};
	std::thread Thread([&]
	{
		ThreadInitial = AutoRTFM::GetAutoRTFMMetrics();
		for (int Count = 0; Count < 5; ++Count)
		{
			AutoRTFM::Transact([] {});
		}
		AutoRTFM::Transact([] { AutoRTFM::AbortTransaction(); });
		ThreadFinal = AutoRTFM::GetAutoRTFMMetrics();
	});
	Thread.join();

	// The new thread starts from zero, and sees only its own transactions.
	REQUIRE(ThreadInitial.NumTopLevelTransactionsCompleted == 0);
	REQUIRE(ThreadInitial.NumTransactionsStarted == 0);
	REQUIRE(ThreadFinal.NumTopLevelTransactionsCompleted >= 6);
	REQUIRE(ThreadFinal.NumTopLevelTransactionsCompleted == ThreadFinal.NumTransactionsCommitted + ThreadFinal.NumTransactionsAborted);
	REQUIRE(ThreadFinal.NumRequestedAborts >= 1);

	// The main thread's counters are untouched by the other thread.
	const AutoRTFM::FAutoRTFMMetrics After = AutoRTFM::GetAutoRTFMMetrics();
	REQUIRE(After.NumTopLevelTransactionsCompleted == Before.NumTopLevelTransactionsCompleted);
	REQUIRE(After.NumTransactionsStarted == Before.NumTransactionsStarted);
	REQUIRE(After.NumTransactionsCommitted == Before.NumTransactionsCommitted);
	REQUIRE(After.NumTransactionsAborted == Before.NumTransactionsAborted);
	REQUIRE(After.NumRequestedAborts == Before.NumRequestedAborts);
}
