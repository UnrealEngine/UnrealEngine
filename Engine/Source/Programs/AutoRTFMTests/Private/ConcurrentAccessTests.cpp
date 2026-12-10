// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "ThreadSync.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

// Tests concurrent transactions on separate memory.
// Check results on the main thread because Catch2 is not thread-safe.

namespace
{

struct FOverlapResult
{
	AutoRTFM::ETransactionResult MainResult{};
	AutoRTFM::ETransactionResult WorkerResult{};
	int MainData = 0;
	int WorkerData = 0;
	bool bWorkerWasIdleDuringMainTransaction = false;
	bool bRendezvous = false;
};

// Runs overlapping main and worker transactions, committing or aborting each as requested.
AUTORTFM_DISABLE FOverlapResult RunOverlappingTransactions(bool bMainAborts, bool bWorkerAborts)
{
	FOverlapResult Result;

	// Use separate allocations to avoid shared writes.
	std::vector<int> MainData(1, 0);
	std::vector<int> WorkerData(1, 0);

	// 1: main started. 2: worker started. 3: main confirmed overlap.
	AutoRTFMTestUtils::FThreadCounter Step;
	bool bWorkerRendezvous = false;

	std::thread Worker([&] AUTORTFM_OPEN
	{
		if (!Step.WaitAtLeast(1))
		{
			return;
		}

		// IsTransactional() only checks this thread.
		Result.bWorkerWasIdleDuringMainTransaction = !AutoRTFM::IsTransactional();

		Result.WorkerResult = AutoRTFM::Transact([&]
		{
			WorkerData[0] = 42;
			AutoRTFM::Open([&]
			{
				Step.Reach(2);
				bWorkerRendezvous = Step.WaitAtLeast(3);
			});
			if (bWorkerAborts)
			{
				AutoRTFM::AbortTransaction();
			}
		});
	});

	bool bMainRendezvous = false;
	Result.MainResult = AutoRTFM::Transact([&]
	{
		MainData[0] = 7;
		AutoRTFM::Open([&]
		{
			Step.Reach(1);
			bMainRendezvous = Step.WaitAtLeast(2);
			Step.Reach(3);
		});
		if (bMainAborts)
		{
			AutoRTFM::AbortTransaction();
		}
	});

	Worker.join();

	Result.MainData = MainData[0];
	Result.WorkerData = WorkerData[0];
	Result.bRendezvous = bMainRendezvous && bWorkerRendezvous;
	return Result;
}

}  // namespace

TEST_CASE("Context.OverlappingTransactionsCommit")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	const FOverlapResult Result = RunOverlappingTransactions(/*bMainAborts*/ false, /*bWorkerAborts*/ false);
	REQUIRE(Result.bRendezvous);
	REQUIRE(Result.bWorkerWasIdleDuringMainTransaction);
	REQUIRE(Result.MainResult == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Result.WorkerResult == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Result.MainData == 7);
	REQUIRE(Result.WorkerData == 42);
}

TEST_CASE("Context.OverlappingTransactionsAbortIsIsolated")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	{
		const FOverlapResult Result = RunOverlappingTransactions(/*bMainAborts*/ true, /*bWorkerAborts*/ false);
		REQUIRE(Result.bRendezvous);
		REQUIRE(Result.MainResult == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Result.WorkerResult == AutoRTFM::ETransactionResult::Committed);
		REQUIRE(Result.MainData == 0);
		REQUIRE(Result.WorkerData == 42);
	}

	{
		const FOverlapResult Result = RunOverlappingTransactions(/*bMainAborts*/ false, /*bWorkerAborts*/ true);
		REQUIRE(Result.bRendezvous);
		REQUIRE(Result.MainResult == AutoRTFM::ETransactionResult::Committed);
		REQUIRE(Result.WorkerResult == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Result.MainData == 7);
		REQUIRE(Result.WorkerData == 0);
	}

	{
		const FOverlapResult Result = RunOverlappingTransactions(/*bMainAborts*/ true, /*bWorkerAborts*/ true);
		REQUIRE(Result.bRendezvous);
		REQUIRE(Result.MainResult == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Result.WorkerResult == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Result.MainData == 0);
		REQUIRE(Result.WorkerData == 0);
	}
}

TEST_CASE("Context.ConcurrentTransactions")
{
	constexpr int NumThreads = 64;
	constexpr int NumIterations = 2000;
	constexpr int NumValues = 64;

	struct FThreadResult
	{
		bool bStartedTogether = false;
		bool bResultsAsExpected = true;
		bool bDataAsExpected = true;
		bool bIdleBetweenTransactions = true;
		uint64_t NumCommitCallbacks = 0;
		uint64_t NumAbortCallbacks = 0;
	};

	std::vector<FThreadResult> Results(NumThreads);
	AutoRTFMTestUtils::FThreadCounter NumReady;

	std::vector<std::thread> Threads;
	Threads.reserve(NumThreads);
	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		Threads.emplace_back([&, ThreadIndex] AUTORTFM_OPEN
		{
			FThreadResult& Result = Results[ThreadIndex];
			std::vector<int> Data(NumValues, 0);
			std::vector<int> Expected(NumValues, 0);

			// Start together to overlap transactions.
			NumReady.Arrive();
			Result.bStartedTogether = NumReady.WaitAtLeast(NumThreads);

			for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
			{
				const bool bAbort = (Iteration % 3) == 2;

				if (AutoRTFM::IsTransactional())
				{
					Result.bIdleBetweenTransactions = false;
				}

				const AutoRTFM::ETransactionResult TransactionResult = AutoRTFM::Transact([&]
				{
					for (int Index = 0; Index < NumValues; ++Index)
					{
						Data[Index] = Iteration * NumValues + Index;
					}

					// Commit into the outer transaction.
					AutoRTFM::Transact([&]
					{
						Data[0] += 1;
					});

					AutoRTFM::OnCommit([&] { Result.NumCommitCallbacks++; });
					AutoRTFM::OnAbort([&] { Result.NumAbortCallbacks++; });

					if (bAbort)
					{
						AutoRTFM::AbortTransaction();
					}
				});

				if (bAbort)
				{
					if (TransactionResult != AutoRTFM::ETransactionResult::AbortedByRequest)
					{
						Result.bResultsAsExpected = false;
					}
				}
				else
				{
					if (TransactionResult != AutoRTFM::ETransactionResult::Committed)
					{
						Result.bResultsAsExpected = false;
					}
					for (int Index = 0; Index < NumValues; ++Index)
					{
						Expected[Index] = Iteration * NumValues + Index + (Index == 0 ? 1 : 0);
					}
				}

				if (Data != Expected)
				{
					Result.bDataAsExpected = false;
				}
			}
		});
	}

	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}

	// Retries add abort callbacks, so the requested abort count is a lower bound.
	constexpr uint64_t NumAborted = NumIterations / 3;
	constexpr uint64_t NumCommitted = NumIterations - NumAborted;
	for (const FThreadResult& Result : Results)
	{
		// Check timeouts separately from transaction results.
		REQUIRE(Result.bStartedTogether);
		REQUIRE(Result.bResultsAsExpected);
		REQUIRE(Result.bDataAsExpected);
		REQUIRE(Result.bIdleBetweenTransactions);
		REQUIRE(Result.NumCommitCallbacks == NumCommitted);
		REQUIRE(Result.NumAbortCallbacks >= NumAborted);
	}
}

// The tracking allocator detects transaction nests leaked at thread exit.
TEST_CASE("Context.ThreadNestIsReclaimedOnThreadExit")
{
	constexpr int NumThreads = 64;
	std::atomic<int> NumCommitted{0};

	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		std::thread Thread([&] AUTORTFM_OPEN
		{
			int Value = 0;
			const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Value = 1;
			});
			if (Result == AutoRTFM::ETransactionResult::Committed && Value == 1)
			{
				NumCommitted.fetch_add(1, std::memory_order_relaxed);
			}
		});
		Thread.join();
	}

	REQUIRE(NumCommitted.load() == NumThreads);
}

namespace
{

// Construct before the first transaction so this destructor runs after nest cleanup.
// Record the transaction result for the main thread.
struct FTransactOnThreadExit
{
	enum : int
	{
		Committed = 1,
		WorkRan = 2,
		Uninstrumented = 4,
	};

	std::atomic<int>* Outcome = nullptr;

	~FTransactOnThreadExit()
	{
		if (!Outcome)
		{
			return;
		}

		int Value = 0;
		bool bWasTransactional = true;
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Value = 1;
			// Folded to true in the instrumented copy of this lambda; the uninstrumented copy asks the runtime.
			bWasTransactional = AutoRTFM::IsTransactional();
		});

		int Code = 0;
		Code |= (Result == AutoRTFM::ETransactionResult::Committed) ? Committed : 0;
		Code |= (Value == 1) ? WorkRan : 0;
		Code |= bWasTransactional ? 0 : Uninstrumented;
		Outcome->store(Code, std::memory_order_release);
	}
};

// First use constructs the thread-local object before the nest's exit guard.
AUTORTFM_DISABLE void ArmTransactOnThreadExit(std::atomic<int>& Outcome)
{
	thread_local FTransactOnThreadExit TransactOnThreadExit;
	TransactOnThreadExit.Outcome = &Outcome;
}

}  // namespace

// After nest cleanup, transactions run uninstrumented and count as committed.
// Report them at shutdown; stack walks during thread-local destruction abort.
TEST_CASE("Context.TransactAfterThreadNestDestroyedRunsUninstrumented")
{
	const uint32_t NumBefore = AutoRTFM::ForTheRuntime::GetNumTransactionsAfterThreadNestDestroyed();

	std::atomic<int> Outcome{0};
	std::atomic<bool> bFirstCommitted{false};

	std::thread Thread([&] AUTORTFM_OPEN
	{
		// Construct before the nest so destruction runs after it.
		ArmTransactOnThreadExit(Outcome);

		int Value = 0;
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Value = 1;
		});
		bFirstCommitted.store(Result == AutoRTFM::ETransactionResult::Committed && Value == 1);
	});
	Thread.join();

	REQUIRE(bFirstCommitted.load());
	const int Code = Outcome.load(std::memory_order_acquire);
	REQUIRE((Code & FTransactOnThreadExit::Committed) != 0);
	REQUIRE((Code & FTransactOnThreadExit::WorkRan) != 0);
	REQUIRE((Code & FTransactOnThreadExit::Uninstrumented) != 0);
	REQUIRE(AutoRTFM::ForTheRuntime::GetNumTransactionsAfterThreadNestDestroyed() == NumBefore + 1);

	// Suppress the shutdown ensure for this expected case.
	AutoRTFM::ForTheRuntime::ResetNumTransactionsAfterThreadNestDestroyed();
}
