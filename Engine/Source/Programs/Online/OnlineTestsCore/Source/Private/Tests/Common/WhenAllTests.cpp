// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// WhenAll (OnlineServicesCommon, OnlineFutureUtils.h) must set its result exactly once, with every input, when the
// awaited futures complete on different threads at the same time. Regression case for CMN-01: the continuations
// appended to one shared array and compared its size with no lock. On that code this case fails with a fatal assert
// (result set twice, or the state destroyed with the result never set), which ends the test run.

#include "OnlineCatchHelper.h"
#include "Online/OnlineFutureUtils.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"

#include <atomic>

#define WHENALL_TAG "[suite_common][whenall]"
#define WHENALL_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, WHENALL_TAG __VA_ARGS__)

namespace WhenAllTests
{
	struct FResult
	{
		int32 Value = INDEX_NONE;
	};

	struct FMoveOnlyResult
	{
		explicit FMoveOnlyResult(int32 InValue) : Value(MakeUnique<int32>(InValue)) {}
		TUniquePtr<int32> Value;
	};
}

WHENALL_TEST_CASE("WhenAll returns every result once when the futures complete concurrently on different threads")
{
	using WhenAllTests::FResult;
	if (!FPlatformProcess::SupportsMultithreading())
	{
		SKIP("Needs threads");
	}

	constexpr int32 NumThreads = 16;
	constexpr int32 NumIterations = 200;

	// 16 long-lived setter threads. Each round, the main thread publishes new promises and bumps Generation; every
	// setter sets its own promise as soon as it sees the new generation, so the WhenAll continuations (which run on the
	// setting thread) overlap.
	TArray<TPromise<FResult>> Promises;
	std::atomic<int32> Generation{ 0 };
	std::atomic<int32> NumDone{ 0 };
	std::atomic<bool> bStop{ false };

	TArray<TFuture<void>> Setters;
	for (int32 Index = 0; Index < NumThreads; ++Index)
	{
		Setters.Emplace(Async(EAsyncExecution::Thread, [&Promises, &Generation, &NumDone, &bStop, Index]()
		{
			int32 Seen = 0;
			while (true)
			{
				int32 Current = Generation.load(std::memory_order_acquire);
				while (Current == Seen && !bStop.load(std::memory_order_acquire))
				{
					FPlatformProcess::YieldThread();
					Current = Generation.load(std::memory_order_acquire);
				}
				if (Current == Seen)
				{
					return; // stopped
				}
				Seen = Current;
				Promises[Index].SetValue(FResult{ Index });
				NumDone.fetch_add(1, std::memory_order_acq_rel);
			}
		}));
	}

	int32 NumNotReady = 0;
	int32 NumWrong = 0;
	for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
	{
		Promises.Reset();
		Promises.SetNum(NumThreads);
		TArray<TFuture<FResult>> Futures;
		for (TPromise<FResult>& Promise : Promises)
		{
			Futures.Emplace(Promise.GetFuture());
		}
		TFuture<TArray<FResult>> AllDone = UE::Online::WhenAll(MoveTemp(Futures));

		NumDone.store(0, std::memory_order_relaxed);
		Generation.fetch_add(1, std::memory_order_acq_rel); // release this round
		while (NumDone.load(std::memory_order_acquire) < NumThreads)
		{
			FPlatformProcess::YieldThread();
		}

		if (!AllDone.IsReady())
		{
			++NumNotReady;
			continue;
		}
		const TArray<FResult> Results = AllDone.Consume();
		// Every input exactly once (order is checked by its own case below).
		TArray<bool> Seen;
		Seen.Init(false, NumThreads);
		bool bOk = Results.Num() == NumThreads;
		for (const FResult& Result : Results)
		{
			bOk = bOk && Result.Value >= 0 && Result.Value < NumThreads && !Seen[Result.Value];
			if (bOk)
			{
				Seen[Result.Value] = true;
			}
		}
		NumWrong += bOk ? 0 : 1;
	}

	bStop.store(true, std::memory_order_release);
	for (TFuture<void>& Setter : Setters)
	{
		Setter.Wait();
	}

	CAPTURE(NumIterations, NumThreads);
	CHECK(NumNotReady == 0);
	CHECK(NumWrong == 0);
}

// Results come back in input order whatever the completion order (the same contract as TForEachStep in
// OnlineAsyncOp.h). Kept separate from the concurrency case so it can be dropped if that contract changes.
WHENALL_TEST_CASE("WhenAll returns the results in the order of the input futures")
{
	using WhenAllTests::FResult;
	TArray<TPromise<FResult>> Promises;
	Promises.SetNum(3);
	TArray<TFuture<FResult>> Futures;
	for (TPromise<FResult>& Promise : Promises)
	{
		Futures.Emplace(Promise.GetFuture());
	}
	TFuture<TArray<FResult>> AllDone = UE::Online::WhenAll(MoveTemp(Futures));

	Promises[2].SetValue(FResult{ 2 });
	Promises[0].SetValue(FResult{ 0 });
	REQUIRE(!AllDone.IsReady());
	Promises[1].SetValue(FResult{ 1 });
	REQUIRE(AllDone.IsReady());

	const TArray<FResult> Results = AllDone.Consume();
	REQUIRE(Results.Num() == 3);
	CHECK(Results[0].Value == 0);
	CHECK(Results[1].Value == 1);
	CHECK(Results[2].Value == 2);
}

WHENALL_TEST_CASE("WhenAll moves move-only results through")
{
	using WhenAllTests::FMoveOnlyResult;
	TArray<TPromise<FMoveOnlyResult>> Promises;
	Promises.SetNum(2);
	TArray<TFuture<FMoveOnlyResult>> Futures;
	for (TPromise<FMoveOnlyResult>& Promise : Promises)
	{
		Futures.Emplace(Promise.GetFuture());
	}
	TFuture<TArray<FMoveOnlyResult>> AllDone = UE::Online::WhenAll(MoveTemp(Futures));
	Promises[1].EmplaceValue(1);
	Promises[0].EmplaceValue(0);
	REQUIRE(AllDone.IsReady());

	TArray<FMoveOnlyResult> Results = AllDone.Consume();
	REQUIRE(Results.Num() == 2);
	REQUIRE(Results[0].Value.IsValid());
	REQUIRE(Results[1].Value.IsValid());
	CHECK(*Results[0].Value == 0);
	CHECK(*Results[1].Value == 1);
}

WHENALL_TEST_CASE("WhenAll of no futures is ready at once with an empty result")
{
	using WhenAllTests::FResult;
	TFuture<TArray<FResult>> AllDone = UE::Online::WhenAll(TArray<TFuture<FResult>>());
	REQUIRE(AllDone.IsReady());
	CHECK(AllDone.Consume().IsEmpty());
}
