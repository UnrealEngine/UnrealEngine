// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_TESTS

#include <atomic>
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "UObject/ObjectMacros.h"

#include "SortScratchTestTypes.generated.h"

namespace UE::Editor::DataStorage::Testing
{
	/**
	 * Running tallies for FScratchArrayTestLifetime, which is the only way a batched construction or destruction can be counted
	 * from outside the container. Reset both before a section that reads them, as tests in the same run share them.
	 */
	inline std::atomic<int32> ScratchLifetimeConstructed{ 0 };
	inline std::atomic<int32> ScratchLifetimeDestroyed{ 0 };

	/** Written into every instance by the constructor, so an instance that was only memset reads as zero instead. */
	inline constexpr int32 ScratchLifetimeConstructedValue = 0x5C0FFEE;

	inline void ResetScratchLifetimeCounters()
	{
		ScratchLifetimeConstructed.store(0, std::memory_order_relaxed);
		ScratchLifetimeDestroyed.store(0, std::memory_order_relaxed);
	}

	/**
	 * Scratch teardown is handed to a background task, so the destruction it causes is only observable after the fact. Bounded
	 * rather than unbounded, since a test that never finishes is worse than one that fails.
	 */
	inline bool WaitForScratchDestroyedCount(int32 Expected)
	{
		const uint64 StartTime = FPlatformTime::Cycles64();
		while (ScratchLifetimeDestroyed.load(std::memory_order_relaxed) < Expected)
		{
			const double SecondsWaited =
				FPlatformTime::GetSecondsPerCycle64() * static_cast<double>(FPlatformTime::Cycles64() - StartTime);
			if (SecondsWaited > 10.0)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return true;
	}
} // namespace UE::Editor::DataStorage::Testing

/** Trivial scratch, used to tell zero-initialized storage apart from uninitialized memory. */
USTRUCT()
struct FScratchArrayTestPlain
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/**
 * Alignment far above what the allocator hands out by default. FScratchStructArray has to pass the struct's minimum alignment
 * to Malloc, and dropping that argument produces memory that still works on x64 for most types, so only an over-aligned type
 * turns the mistake into a visible failure.
 */
USTRUCT()
struct alignas(64) FScratchArrayTestOverAligned
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** Owns a heap allocation, so writing through one element and reading back another proves the stride is right. */
USTRUCT()
struct FScratchArrayTestString
{
	GENERATED_BODY()

	UPROPERTY()
	FString Value;
};

/** Counts its own construction and destruction so a batched pass can be checked for exactly N of each. */
USTRUCT()
struct FScratchArrayTestLifetime
{
	GENERATED_BODY()

	FScratchArrayTestLifetime();
	FScratchArrayTestLifetime(const FScratchArrayTestLifetime& Other);
	FScratchArrayTestLifetime& operator=(const FScratchArrayTestLifetime& Other) = default;
	~FScratchArrayTestLifetime();

	UPROPERTY()
	int32 Value = 0;
};

/**
 * Scratch for the sort node test doubles.
 *
 * Sequence is zero on any instance the caching pass never reached, and the doubles hand out sequence numbers starting at one.
 * That sentinel is deliberate rather than incidental: a scratch instance the framework failed to cache is zeroed by
 * InitializeStruct rather than left as garbage, so a default of INDEX_NONE would read back as zero and look like a valid slot.
 */
USTRUCT()
struct FSortNodeTestScratch
{
	GENERATED_BODY()

	/** Row this instance was cached for. Only meaningful once Sequence is non-zero. */
	UE::Editor::DataStorage::RowHandle CachedRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** Distinct per caching call, so two occurrences of one row are told apart by which instance each owns. Zero means uncached. */
	UPROPERTY()
	int32 Sequence = 0;

	/** The key the comparisons read, cached once here rather than rebuilt per comparison. */
	UPROPERTY()
	FString SortKey;
};

#endif // WITH_TESTS
