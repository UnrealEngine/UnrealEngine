// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"

#include "Context.h"
#include "ContextInlines.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

TEST_CASE("Context.ConcurrentAccess")
{
	using AutoRTFM::EContextStatus;
	using AutoRTFM::FContext;

	AUTORTFM_SCOPED_DISABLE_RETRY();

	// The child FContext that the owning thread recycles, handed to the reader
	// threads. This models a non-owning thread that has loaded FContext::Active
	// and is holding that pointer while the owner recycles the context.
	std::atomic<FContext*> RecycledContext{nullptr};
	std::atomic<bool> Stop{false};
	std::atomic<uint64_t> TotalQueries{0};
	std::atomic<uint64_t> NonIdleObservations{0};

	// Reader threads: once the owner has published a recycled child context,
	// spin querying its status.
	constexpr int NumReaders = 4;
	std::vector<std::thread> Readers;
	Readers.reserve(NumReaders);
	for (int Index = 0; Index < NumReaders; ++Index)
	{
		Readers.emplace_back([&] AUTORTFM_OPEN
		{
			FContext* Context = nullptr;
			while (!(Context = RecycledContext.load(std::memory_order_acquire)))
			{
				if (Stop.load(std::memory_order_relaxed))
				{
					return;
				}
				std::this_thread::yield();
			}

			uint64_t Queries = 0;
			uint64_t NonIdle = 0;
			while (!Stop.load(std::memory_order_relaxed))
			{
				// A non-owning thread should always observe Idle.
				if (Context->GetStatus() != EContextStatus::Idle)
				{
					++NonIdle;
				}
				++Queries;
			}

			TotalQueries.fetch_add(Queries, std::memory_order_relaxed);
			NonIdleObservations.fetch_add(NonIdle, std::memory_order_relaxed);
		});
	}

	// Owner thread: churn the context pool. Starting a transaction from within an
	// on-commit handler (the outer context is in the Committing state) runs the
	// inner transaction on a fresh FContext taken from the pool via
	// WithNewContext, then returns it. The pool reuses the same storage each time
	// (LIFO), so the published pointer is repeatedly reconstructed in place.
	constexpr int MaxRecycles = 5'000'000;
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);

	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::OnCommit([&]
		{
			for (int Index = 0; Index < MaxRecycles; ++Index)
			{
				if ((Index & 0x3FF) == 0 && std::chrono::steady_clock::now() >= Deadline)
				{
					break;
				}

				AutoRTFM::Transact([&]
				{
					// Active now points at the fresh child context. Publish it
					// (once) so the readers can target it for recycling.
					if (!RecycledContext.load(std::memory_order_relaxed))
					{
						AutoRTFM::Open([&]
						{
							RecycledContext.store(FContext::Get(), std::memory_order_release);
						});
					}
				});
			}
		});
	});

	Stop.store(true, std::memory_order_relaxed);
	for (std::thread& Reader : Readers)
	{
		Reader.join();
	}

	// The owner must have published a recycled context and the readers must have
	// been able to query it. The race itself is reported by ThreadSanitizer.
	REQUIRE(RecycledContext.load() != nullptr);
	REQUIRE(TotalQueries.load() > 0);
}
