// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "ThreadSync.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

#if AUTORTFM_SANITIZER

// Tests sanitizer conflicts within each thread's transaction nest.
// Check results on the main thread because Catch2 is not thread-safe.

namespace
{

// Each conflict report contains one warning line.
int NumConflictWarnings(const FCaptureWarningContext& WarningContext)
{
	int Num = 0;
	for (const FString& Warning : WarningContext.GetWarnings())
	{
		if (Warning.Contains(AutoRTFMTestUtils::kMemoryModifiedInOpenWarning))
		{
			Num++;
		}
	}
	return Num;
}

// Trigger a conflict at a distinct open-write site per K; warn mode reports each site once.
// The value 100 + K prevents the linker from merging sites.
template <int K>
UE_AUTORTFM_FORCENOINLINE void CollideAtDistinctSite(int* Target)
{
	AutoRTFM::Transact([&]
	{
		*Target = 1;
		AutoRTFM::Open([&]
		{
			*Target = 100 + K;
		});
	});
}

template <int... Ks>
void CollideAtSite(int Site, int* Target, std::integer_sequence<int, Ks...>)
{
	using FCollide = void (*)(int*);
	static constexpr FCollide Sites[] = {&CollideAtDistinctSite<Ks>...};
	Sites[Site](Target);
}

}  // namespace

TEST_CASE("Sanitizer.Concurrent")
{
	AUTORTFM_SCOPED_SANITIZER_MODE_WARN();
	FCaptureWarningContext WarningContext;

	SECTION("Transactions on many threads without conflicts report nothing")
	{
		constexpr int NumThreads = 16;
		constexpr int NumRounds = 200;

		AutoRTFMTestUtils::FThreadCounter Ready;
		// Use int: vector<bool> packs elements together, making concurrent writes unsafe.
		std::vector<int> Results(NumThreads, 0);
		std::vector<int> StartedTogether(NumThreads, 0);
		std::vector<std::thread> Threads;
		for (int T = 0; T < NumThreads; T++)
		{
			Threads.emplace_back([&, T] AUTORTFM_OPEN
			{
				// Each thread only touches its own memory.
				std::vector<int> Closed(4, 0);
				std::vector<int> OpenOnly(4, 0);

				// Start together to overlap transactions.
				Ready.Arrive();
				if (!Ready.WaitAtLeast(NumThreads))
				{
					// Check the timeout after joining.
					return;
				}
				StartedTogether[T] = 1;

				for (int Round = 0; Round < NumRounds; Round++)
				{
					AutoRTFM::Transact([&]
					{
						Closed[0] = Round;
						AutoRTFM::Open([&] { OpenOnly[0] = Round; });

						AutoRTFM::Transact([&]
						{
							Closed[1] = Round;
							AutoRTFM::Open([&] { OpenOnly[1] = Round; });
						});

						AutoRTFM::Transact([&]
						{
							Closed[2] = Round;
							AutoRTFM::Open([&] { OpenOnly[2] = Round; });
							AutoRTFM::AbortTransaction();
						});

						Closed[3] = Round;
					});
				}

				Results[T] = (Closed[0] == NumRounds - 1 && Closed[1] == NumRounds - 1 && Closed[2] == 0
					&& Closed[3] == NumRounds - 1 && OpenOnly[2] == NumRounds - 1) ? 1 : 0;
			});
		}
		for (std::thread& Thread : Threads)
		{
			Thread.join();
		}

		for (int T = 0; T < NumThreads; T++)
		{
			// Check timeouts separately from transaction results.
			REQUIRE(StartedTogether[T] == 1);
			REQUIRE(Results[T] == 1);
		}
		REQUIRE(!AutoRTFM::Sanitizer::AnyTransactionsInFlight());
		REQUIRE(NumConflictWarnings(WarningContext) == 0);
	}

	SECTION("A conflict on each thread is reported for that thread")
	{
		constexpr int NumThreads = 8;

		AutoRTFMTestUtils::FThreadCounter Ready;
		std::vector<int> Targets(NumThreads, 0);
		std::vector<int> StartedTogether(NumThreads, 0);
		std::vector<std::thread> Threads;
		for (int T = 0; T < NumThreads; T++)
		{
			Threads.emplace_back([&, T] AUTORTFM_OPEN
			{
				Ready.Arrive();
				if (!Ready.WaitAtLeast(NumThreads))
				{
					// Check the timeout after joining.
					return;
				}
				StartedTogether[T] = 1;
				CollideAtSite(T, &Targets[T], std::make_integer_sequence<int, NumThreads>{});
			});
		}
		for (std::thread& Thread : Threads)
		{
			Thread.join();
		}

		for (int T = 0; T < NumThreads; T++)
		{
			REQUIRE(StartedTogether[T] == 1);
			REQUIRE(Targets[T] == 100 + T);
		}
		REQUIRE(!AutoRTFM::Sanitizer::AnyTransactionsInFlight());
		REQUIRE(NumConflictWarnings(WarningContext) == NumThreads);
	}

	SECTION("Another thread's closed write is not this thread's conflict")
	{
		// A worker's open writes must not conflict with the main thread's closed write.
		// Disable retries: replaying the main transaction would reset Step and overwrite Shared.
		AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		int Shared = 0;

		// 1: main wrote Shared. 2: worker finished.
		AutoRTFMTestUtils::FThreadCounter Step;
		// Worker progress for timeout diagnostics.
		std::atomic<int> Progress{0};
		bool bRendezvous = false;

		std::thread Worker([&] AUTORTFM_OPEN
		{
			if (!Step.WaitAtLeast(1))
			{
				return;
			}
			Progress.store(1, std::memory_order_release);
			Shared = 2;
			Progress.store(2, std::memory_order_release);
			AutoRTFM::Transact([&]
			{
				AutoRTFM::Open([&]
				{
					Progress.store(3, std::memory_order_release);
					Shared = 3;
					Progress.store(4, std::memory_order_release);
				});
			});
			Progress.store(5, std::memory_order_release);
			Step.Reach(2);
		});

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Shared = 1;
			AutoRTFM::Open([&]
			{
				Step.Reach(1);
				bRendezvous = Step.WaitAtLeast(2);
			});
		});
		Worker.join();

		REQUIRE(Progress.load() == 5);
		REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
		REQUIRE(bRendezvous);
		REQUIRE(Shared == 3);
		REQUIRE(!AutoRTFM::Sanitizer::AnyTransactionsInFlight());
		REQUIRE(NumConflictWarnings(WarningContext) == 0);
	}
}

#endif  // AUTORTFM_SANITIZER
