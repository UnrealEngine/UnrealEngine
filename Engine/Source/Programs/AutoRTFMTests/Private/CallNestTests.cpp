// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for the call nests (which live on the stack of Transact / CallClosedNest), the thread's cached stack range
// and the thread's cached metrics. These tests only use the public API.

#include "AutoRTFM.h"
#include "AutoRTFM/Metrics.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"

#include <thread>

namespace
{

constexpr int NestDepth = 64;

enum class ELeaf
{
	CascadingAbort,
	CascadingRetry,
};

// State shared by the recursive nested transactions below.
// Everything written from the open (counters, statuses) is not rolled back by aborts.
struct FNestState
{
	int Marks[NestDepth] = {};
	AutoRTFM::ETransactionStatus CloseStatuses[NestDepth] = {};
	int OnAbortRuns = 0;
	int Attempts = 0;
	int LeafRuns = 0;
};

void LeafAction(FNestState& State, ELeaf Leaf)
{
	AutoRTFM::Open([&] { ++State.Attempts; });

	switch (Leaf)
	{
		case ELeaf::CascadingAbort:
			AutoRTFM::CascadingAbortTransaction();
			break;
		case ELeaf::CascadingRetry:
			if (State.Attempts == 1)
			{
				AutoRTFM::CascadingRetryTransaction();
			}
			AutoRTFM::Open([&] { ++State.LeafRuns; });
			break;
	}
}

// Body of the transaction at nesting depth Level. Transacts for the next level, until the deepest level.
void Descend(FNestState& State, int Level, ELeaf Leaf)
{
	State.Marks[Level] = Level + 1;
	AutoRTFM::OnAbort([&State] { ++State.OnAbortRuns; });

	if (Level == NestDepth - 1)
	{
		LeafAction(State, Leaf);
		return;
	}

	AutoRTFM::Transact([&State, Level, Leaf] { Descend(State, Level + 1, Leaf); });
}

// Body of the transaction at nesting depth Level. Reaches the next level through Open -> Close -> Transact.
void DescendThroughClose(FNestState& State, int Level, int MaxLevel, ELeaf Leaf)
{
	State.Marks[Level] = Level + 1;
	AutoRTFM::OnAbort([&State] { ++State.OnAbortRuns; });

	if (Level == MaxLevel)
	{
		LeafAction(State, Leaf);
		return;
	}

	AutoRTFM::Open([&State, Level, MaxLevel, Leaf]
	{
		const AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&State, Level, MaxLevel, Leaf]
		{
			AutoRTFM::Transact([&State, Level, MaxLevel, Leaf] { DescendThroughClose(State, Level + 1, MaxLevel, Leaf); });
		});

		// Only record the first attempt.
		if (State.Attempts <= 1)
		{
			State.CloseStatuses[Level] = Status;
		}
	});
}

constexpr int RetryLevels = 4;

// Body of the transaction at nesting depth Level.
void CountExecutions(int& Executions, int Level)
{
	AutoRTFM::Open([&] { ++Executions; });
	if (Level + 1 < RetryLevels)
	{
		AutoRTFM::Transact([&Executions, Level] { CountExecutions(Executions, Level + 1); });
	}
}

}  // namespace

TEST_CASE("CallNest.DeepNestedCascadingAbort")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	FNestState State;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&] { Descend(State, 0, ELeaf::CascadingAbort); });

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByCascadingAbort);
	REQUIRE(State.OnAbortRuns == NestDepth);
	REQUIRE(State.Attempts == 1);
	for (int Mark : State.Marks)
	{
		REQUIRE(Mark == 0);
	}
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.DeepNestedCascadingRetry")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	FNestState State;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&] { Descend(State, 0, ELeaf::CascadingRetry); });

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(State.Attempts == 2);
	REQUIRE(State.LeafRuns == 1);
	// All the levels were aborted by the first attempt.
	REQUIRE(State.OnAbortRuns == NestDepth);
	// All the levels committed on the second attempt.
	for (int Level = 0; Level < NestDepth; ++Level)
	{
		REQUIRE(State.Marks[Level] == Level + 1);
	}
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.DeepNestedCommit")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	FNestState State;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(
		[&]
		{
			// A leaf that neither aborts nor retries.
			struct FRecurse
			{
				static void Run(FNestState& State, int Level)
				{
					State.Marks[Level] = Level + 1;
					if (Level + 1 < NestDepth)
					{
						AutoRTFM::Transact([&State, Level] { Run(State, Level + 1); });
					}
				}
			};
			FRecurse::Run(State, 0);
		});

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	for (int Level = 0; Level < NestDepth; ++Level)
	{
		REQUIRE(State.Marks[Level] == Level + 1);
	}
}

TEST_CASE("CallNest.ThroughCloseCascadingAbort")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	constexpr int MaxLevel = 8;
	FNestState State;
	const AutoRTFM::ETransactionResult Result =
		AutoRTFM::Transact([&] { DescendThroughClose(State, 0, MaxLevel, ELeaf::CascadingAbort); });

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByCascadingAbort);
	REQUIRE(State.OnAbortRuns == MaxLevel + 1);
	for (int Level = 0; Level < MaxLevel; ++Level)
	{
		REQUIRE(State.CloseStatuses[Level] == AutoRTFM::ETransactionStatus::AbortedByCascadingAbort);
	}
	for (int Mark : State.Marks)
	{
		REQUIRE(Mark == 0);
	}
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.ThroughCloseCascadingRetry")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	constexpr int MaxLevel = 8;
	FNestState State;
	const AutoRTFM::ETransactionResult Result =
		AutoRTFM::Transact([&] { DescendThroughClose(State, 0, MaxLevel, ELeaf::CascadingRetry); });

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(State.Attempts == 2);
	REQUIRE(State.LeafRuns == 1);
	REQUIRE(State.OnAbortRuns == MaxLevel + 1);
	for (int Level = 0; Level < MaxLevel; ++Level)
	{
		REQUIRE(State.CloseStatuses[Level] == AutoRTFM::ETransactionStatus::AbortedByCascadingRetry);
	}
	for (int Level = 0; Level <= MaxLevel; ++Level)
	{
		REQUIRE(State.Marks[Level] == Level + 1);
	}
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.OpenCloseAbort")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	int Value = 0;
	AutoRTFM::ETransactionStatus Status = AutoRTFM::ETransactionStatus::Executing;

	SECTION("Flat")
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(
			[&]
			{
				Value = 1;
				AutoRTFM::Open(
					[&]
					{
						Status = AutoRTFM::Close(
							[&]
							{
								Value = 2;
								AutoRTFM::AbortTransaction();
							});
					});
			});

		REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Status == AutoRTFM::ETransactionStatus::AbortedByRequest);
		REQUIRE(Value == 0);
	}

	SECTION("Nested")
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(
			[&]
			{
				Value = 1;
				const AutoRTFM::ETransactionResult InnerResult = AutoRTFM::Transact(
					[&]
					{
						Value = 2;
						AutoRTFM::Open(
							[&]
							{
								Status = AutoRTFM::Close(
									[&]
									{
										Value = 3;
										AutoRTFM::AbortTransaction();
									});
							});
					});
				// The outer transaction is unaffected by the abort of the inner transaction.
				Value += 10 * (InnerResult == AutoRTFM::ETransactionResult::AbortedByRequest);
			});

		REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
		REQUIRE(Status == AutoRTFM::ETransactionStatus::AbortedByRequest);
		REQUIRE(Value == 11);
	}
}

TEST_CASE("CallNest.NestedRetryNestedToo")
{
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::RetryNestedToo);

	int Executions = 0;
	int Value = 0;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(
		[&]
		{
			Value += 1;
			CountExecutions(Executions, 0);
		});

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	// Every transaction body is run twice (once and then retried), so the body at level K runs 2^(K+1) times.
	REQUIRE(Executions == (2 << RetryLevels) - 2);
	REQUIRE(Value == 1);
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.CascadingRetryNestedRetryNestedToo")
{
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::RetryNestedToo);

	int Value = 0;
	int Attempts = 0;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(
		[&]
		{
			Value += 1;
			AutoRTFM::Transact(
				[&]
				{
					Value += 10;
					AutoRTFM::Transact(
						[&]
						{
							Value += 100;
							AutoRTFM::Open([&] { ++Attempts; });
						});
				});
		});

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Value == 111);
	// The innermost body is run twice for each of the two runs of each of its two parents.
	REQUIRE(Attempts == 8);
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);
}

TEST_CASE("CallNest.OtherThread")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	struct FResults
	{
		int LocalAfterAbort = -1;
		int LocalAfterCommit = -1;
		bool bAborted = false;
		bool bCommitted = false;
		AutoRTFM::ETransactionResult OnCommitResult = AutoRTFM::ETransactionResult::AbortedByLanguage;
		int OnCommitValue = -1;
		AutoRTFM::ETransactionResult OnAbortResult = AutoRTFM::ETransactionResult::AbortedByLanguage;
		int OnAbortValue = -1;
		bool bIdleAtEnd = false;
	};
	FResults Results;

	std::thread Thread(
		[&Results]
		{
			// A local on the thread's stack, above the Transact frames.
			int Local = 0;

			Results.bAborted = AutoRTFM::Transact(
								   [&]
								   {
									   Local = 5;
									   AutoRTFM::AbortTransaction();
								   })
							== AutoRTFM::ETransactionResult::AbortedByRequest;
			Results.LocalAfterAbort = Local;

			Results.bCommitted = AutoRTFM::Transact([&] { Local = 7; }) == AutoRTFM::ETransactionResult::Committed;
			Results.LocalAfterCommit = Local;

			// A transaction started within an OnCommit handler runs in a new context.
			int InCommit = 0;
			AutoRTFM::Transact(
				[&]
				{
					AutoRTFM::OnCommit(
						[&]
						{
							Results.OnCommitResult = AutoRTFM::Transact([&] { InCommit = 3; });
							Results.OnCommitValue = InCommit;
						});
				});

			// And within an OnAbort handler.
			int InAbort = 0;
			AutoRTFM::Transact(
				[&]
				{
					AutoRTFM::OnAbort(
						[&]
						{
							Results.OnAbortResult = AutoRTFM::Transact([&] { InAbort = 4; });
							Results.OnAbortValue = InAbort;
						});
					AutoRTFM::AbortTransaction();
				});

			Results.bIdleAtEnd = AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle;
		});
	Thread.join();

	REQUIRE(Results.bAborted);
	REQUIRE(Results.LocalAfterAbort == 0);
	REQUIRE(Results.bCommitted);
	REQUIRE(Results.LocalAfterCommit == 7);
	REQUIRE(Results.OnCommitResult == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Results.OnCommitValue == 3);
	REQUIRE(Results.OnAbortResult == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Results.OnAbortValue == 4);
	REQUIRE(Results.bIdleAtEnd);
}

TEST_CASE("CallNest.MetricsOnOtherThread")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	constexpr int NumTransactions = 10;

	AutoRTFM::ResetAutoRTFMMetrics();
	{
		AutoRTFM::Transact([] {});
	}
	const AutoRTFM::FAutoRTFMMetrics MainBefore = AutoRTFM::GetAutoRTFMMetrics();
	REQUIRE(MainBefore.NumTransactionsStarted == 1);
	REQUIRE(MainBefore.NumTransactionsCommitted == 1);

	AutoRTFM::FAutoRTFMMetrics WorkerMetrics;
	std::thread Thread(
		[&WorkerMetrics]
		{
			AutoRTFM::ResetAutoRTFMMetrics();
			for (int I = 0; I < NumTransactions; ++I)
			{
				int Value = 0;
				AutoRTFM::Transact([&] { Value = I; });
			}
			WorkerMetrics = AutoRTFM::GetAutoRTFMMetrics();
		});
	Thread.join();

	REQUIRE(WorkerMetrics.NumTransactionsStarted == NumTransactions);
	REQUIRE(WorkerMetrics.NumTransactionsCommitted == NumTransactions);
	REQUIRE(WorkerMetrics.NumTransactionsAborted == 0);
	REQUIRE(WorkerMetrics.NumTopLevelTransactionsCompleted == NumTransactions);

	const AutoRTFM::FAutoRTFMMetrics MainAfter = AutoRTFM::GetAutoRTFMMetrics();
	REQUIRE(MainAfter.NumTransactionsStarted == MainBefore.NumTransactionsStarted);
	REQUIRE(MainAfter.NumTransactionsCommitted == MainBefore.NumTransactionsCommitted);
	REQUIRE(MainAfter.NumTransactionsAborted == MainBefore.NumTransactionsAborted);
}
