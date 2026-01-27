// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "AutoRTFM/Metrics.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"

TEST_CASE("Metrics.TransactionCounts")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	AutoRTFM::ResetAutoRTFMMetrics();

	SECTION("Top-level")
	{
		AutoRTFM::Transact([] {});
		AutoRTFM::Transact([] { AutoRTFM::AbortTransaction(); });

		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 1);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumTransactionsAbortedByRequest == 1);
		REQUIRE(Metrics.NumTransactionsAbortedByLanguage == 0);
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
		REQUIRE(Metrics.NumTopLevelTransactionsStarted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 5);
		REQUIRE(Metrics.NumTransactionsCommitted == 5);
		REQUIRE(Metrics.NumTransactionsAborted == 0);
		REQUIRE(Metrics.NumTransactionsAbortedByRequest == 0);
		REQUIRE(Metrics.NumTransactionsAbortedByLanguage == 0);
	}

	SECTION("Scoped rollback")
	{
		AutoRTFM::TransactThenOpen([]
		{
			AutoRTFM::ForTheRuntime::StartTransaction();
			AutoRTFM::ForTheRuntime::RollbackTransaction();
			AutoRTFM::ForTheRuntime::ClearTransactionStatus();
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsStarted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 1);
		REQUIRE(Metrics.NumTransactionsAborted == 1);
		REQUIRE(Metrics.NumTransactionsAbortedByRequest == 0);
		REQUIRE(Metrics.NumTransactionsAbortedByLanguage == 0);
	}

	SECTION("Scoped commit")
	{
		AutoRTFM::TransactThenOpen([]
		{
			AutoRTFM::ForTheRuntime::StartTransaction();
			AutoRTFM::ForTheRuntime::CommitTransaction();
			AutoRTFM::ForTheRuntime::ClearTransactionStatus();
		});
		AutoRTFM::FAutoRTFMMetrics Metrics = AutoRTFM::GetAutoRTFMMetrics();
		REQUIRE(Metrics.NumTopLevelTransactionsStarted == 1);
		REQUIRE(Metrics.NumTransactionsStarted == 2);
		REQUIRE(Metrics.NumTransactionsCommitted == 2);
		REQUIRE(Metrics.NumTransactionsAborted == 0);
		REQUIRE(Metrics.NumTransactionsAbortedByRequest == 0);
		REQUIRE(Metrics.NumTransactionsAbortedByLanguage == 0);
	}
}
