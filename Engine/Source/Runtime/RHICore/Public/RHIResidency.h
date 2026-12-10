// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include <atomic>

namespace UE::RHICore::Residency
{
	// An allocation the backend can make resident or evict.
	using FPageableId = uint32;
	inline constexpr FPageableId InvalidPageableId = 0;

	// Paging fence value meaning nothing is being paged in, so no wait is needed.
	inline constexpr uint64 NoPagingWait = 0;

	struct FPageableDesc
	{
		void* Object = nullptr; // Backend object passed back to IResidencyBackend, e.g. an ID3D12Pageable.
		uint64 Size = 0;
		bool bCreatedResident = true;
	};

	class IResidencyBackend
	{
	public:
		virtual ~IResidencyBackend() = default;

		// Makes the objects (TotalBytes combined) resident and returns the paging fence value queues must wait on (NoPagingWait if already resident).
		// Returns nothing, without paging anything, if the request would exceed the budget and bAllowOverBudget is false.
		// IMPORTANT: the caller has no fallback when bAllowOverBudget is true, so a backend that can't page in then must fail fatally.
		virtual TOptional<uint64> MakeResident(TConstArrayView<void*> Objects, uint64 TotalBytes, bool bAllowOverBudget) = 0;

		// NOTE: only called for objects the GPU no longer uses.
		virtual void Evict(TConstArrayView<void*> Objects) = 0;

		virtual uint64 GetCompletedPagingValue() const = 0;

		// The clock for idle times. Tests override it to step time deterministically.
		virtual double GetSeconds() const { return FPlatformTime::Seconds(); }
	};

	// Pageables a command list needs resident when it executes, deduplicated at record time. Not thread safe.
	class FResidencySet
	{
	public:
		FORCEINLINE void Add(FPageableId Id)
		{
			if (Id == InvalidPageableId)
			{
				return;
			}
			const uint32 Word = Id >> 6;
			const uint64 Mask = 1ull << (Id & 63);
			if (Word >= (uint32)Bits.Num())
			{
				Bits.SetNumZeroed(FMath::Max<int32>(Word + 1, Bits.Num() * 2));
			}
			if (!(Bits[Word] & Mask))
			{
				Bits[Word] |= Mask;
				Pageables.Add(Id);
			}
		}

		void Reset()
		{
			for (FPageableId Id : Pageables)
			{
				Bits[Id >> 6] = 0;
			}
			Pageables.Reset();
		}

		TConstArrayView<FPageableId> GetPageables() const { return Pageables; }

	private:
		TArray<FPageableId> Pageables;
		TArray<uint64> Bits;
	};

	struct FResidencyStats
	{
		uint64 ResidentBytes = 0;
		uint64 EvictedBytes = 0;
		uint64 PagedInBytes = 0;
		uint64 TrimmedBytes = 0;
		uint32 NumPageables = 0;
		uint32 NumOverBudget = 0;
	};

	// Makes pageables resident before the GPU uses them and evicts idle ones when over budget.
	// Thread safe, except Prepare and Tick: they are free-threaded but caller-synchronized.
	class FResidencyTracker
	{
	public:
		static constexpr uint32 MaxQueues = 8;

		RHICORE_API FResidencyTracker(IResidencyBackend& InBackend, uint32 InNumQueues);
		RHICORE_API ~FResidencyTracker();

		// Starts tracking a backend object and returns its ID.
		RHICORE_API FPageableId Register(const FPageableDesc& Desc);

		// Stops tracking a pageable; its ID may be reused.
		// IMPORTANT: the GPU must be done with the object and no unsubmitted FResidencySet may reference it.
		RHICORE_API void Unregister(FPageableId Id);

		// Pages in any evicted pageables in Sets and records that work on Queue uses them until it signals QueueFenceValue.
		// Returns the paging fence value the queue must wait on before executing, or NoPagingWait.
		RHICORE_API uint64 Prepare(uint32 Queue, TConstArrayView<const FResidencySet*> Sets, uint64 QueueFenceValue);

		// Evicts idle pageables while over budget. Call regularly, e.g. once per frame.
		RHICORE_API void Tick();

		// Pageables last used on Queue at or below Value are idle on that queue.
		RHICORE_API void SetCompletedFenceValue(uint32 Queue, uint64 Value);

		// Read right before and after querying the OS for ProcessUsage. Only if both reads match, pass the value to SetMemoryInfo:
		// otherwise paging raced the query and the OS may or may not have counted it.
		RHICORE_API int64 GetUsageDelta() const;

		// OS budget and current process usage. A Budget of 0 means unknown and disables over-budget trimming.
		// UsageDeltaAtQuery (from GetUsageDelta) keeps paging done after the query from being dropped.
		RHICORE_API void SetMemoryInfo(uint64 Budget, uint64 ProcessUsage, int64 UsageDeltaAtQuery);

		// Evicts every idle tracked pageable, e.g. while the application is in the background.
		RHICORE_API void SetEvictIdle(bool bEnable);

		// Doesn't take a lock, so the result can be out of date while Prepare or Tick runs on another thread.
		RHICORE_API bool IsResident(FPageableId Id) const;
		RHICORE_API FResidencyStats GetStats() const;

	private:
		static constexpr double BudgetHeadroom = 0.05; // Fraction of the budget kept free.
		static constexpr double MinIdleSeconds = 1.0;
		static constexpr double PageInMinIdleSeconds = 0.25;
		static constexpr double TrimRetrySeconds = 0.1;

		struct FPageableState
		{
			uint64 LastPrepareEpoch = 0; // Lets one Prepare handle a pageable once, however many sets use it.
			uint64 PagingValue = NoPagingWait;
			uint64 LastUse[MaxQueues] = {};
			double LastUseTime = 0.0;
			void* Object = nullptr;
			uint64 Size = 0;
			uint32 LiveIndex = MAX_uint32; // Position in LivePageables, MAX_uint32 until registration is drained.
			std::atomic<bool> bResident = false;
			uint8 QueueMask = 0;
		};

		// States live in chunks that are allocated on demand and never moved or freed, so IsResident can read them without a lock.
		static_assert(MaxQueues <= sizeof(FPageableState::QueueMask) * 8, "QueueMask needs a bit per queue.");

		static constexpr uint32 ChunkSizeLog2 = 12;
		static constexpr uint32 ChunkSize = 1u << ChunkSizeLog2;
		static constexpr uint32 MaxChunks = 1024;

		FPageableState& GetPageableState(FPageableId Id) const;
		void DrainPending();
		uint64 PageIn();
		void TickInternal();
		uint64 TrimIdle(uint64 BytesToFree, double MinIdle);
		uint64 GetBytesOverBudget() const;

		IResidencyBackend& Backend;
		const uint32 NumQueues;

		std::atomic<FPageableState*> Chunks[MaxChunks] = {};

		FCriticalSection EvictCS;
		mutable FCriticalSection PendingCS;
		TArray<FPageableId> FreeIds;
		uint32 NextId = 1;
		TArray<FPageableId> PendingRegister;
		TArray<FPageableId> PendingUnregister;

		TArray<FPageableId> DrainRegistered;
		TArray<FPageableId> DrainUnregistered;
		TArray<FPageableId> LivePageables;
		TArray<FPageableId> PageInIds;
		TArray<void*> ObjectScratch;
		TArray<FPageableId> TrimScratch;
		uint64 PrepareEpoch = 0; // Number of Prepare calls so far.
		uint64 LastWaitedPaging[MaxQueues] = {};
		double Now = 0.0;
		double NextTrimTime = 0.0;
		double NextPageInTrimTime = 0.0;

		std::atomic<uint64> CompletedFence[MaxQueues] = {};
		std::atomic<uint64> Budget = 0;
		std::atomic<uint64> ProcessUsage = 0;
		std::atomic<int64> UsageDelta = 0; // Our paging since the last ProcessUsage query, which ProcessUsage doesn't include.
		std::atomic<bool> bEvictIdle = false;
#if DO_CHECK
		std::atomic<bool> bCallInProgress = false;
#endif // DO_CHECK

		mutable FCriticalSection StatsCS;
		FResidencyStats Stats;
	};
}
