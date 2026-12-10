// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if PLATFORM_SUPPORTS_ELASTIC_IO_CACHE

#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/PlatformMemory.h"
#include "IO/IoStatus.h"
#include "Misc/CoreMiscDefines.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include <atomic>

/**
 * IoDispatcher file block cache backed by physical memory the title is not currently using.
 *
 * Memory is committed in whole pages at the granularity physical memory can be handed back to the OS at, and
 * each page is sub-allocated into slots the size of one file block, so the dispatcher's blocks map onto slots
 * one for one and no read ever spans a slot.
 *
 * What distinguishes this from a fixed block cache is that it borrows: its memory is excluded from the
 * physical used/free stats, and a commit anywhere in the process that cannot find physical memory reclaims
 * pages from here before it trims allocator caches or stalls. It grows again as blocks are stored, for as
 * long as enough spare memory would remain afterwards (ElasticIoCache.FreeMemGrowthThresholdMB), and gives
 * pages back before anything fails once spare memory drops below ElasticIoCache.FreeMemShrinkThresholdMB
 *
 * Platform implementation notes:
 * A platform enables this by setting PLATFORM_SUPPORTS_ELASTIC_IO_CACHE and
 * PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY, and implementing on FPlatformMemory:
 *
 *   static bool   ElasticIoCacheTryCommit(void* Ptr, uint64 Size);
 *   static void   ElasticIoCacheDecommit(void* Ptr, uint64 Size);
 *   static uint64 GetPhysicalHeadroomFast();
 *
 * Its allocator must also call Shrink() when a commit runs out of physical memory, and exclude
 * GetCommittedBytes() from the used physical it reports. 
 * To support ElasticIoCache.MinSizeMB, platforms should call Shrink with bForce=false initially and then call 
 * it with bForce=true after all other attempts to free memory fail. Default is true (bForce=true)
 */
class FIoElasticBlockCache
{
public:
	static CORE_API FIoElasticBlockCache& Get();

	/**
	 * Adopts the block size of the dispatcher that owns the cache and builds it.
	 *
	 * @return Ok if the cache took over, Disabled if it is switched off, InvalidParameter if the block size
	 *         cannot tile a page
	 */
	CORE_API FIoStatus Initialize(uint64 InBlockSize);

	/** Builds, resizes or tears the cache down to match the cvars. Safe to call repeatedly. */
	CORE_API FIoStatus ApplyConfiguration();

	/** Whether the cache is built and usable. Callers bypass it entirely when it is not. */
	bool IsValid() const
	{
		return BlockSize.load(std::memory_order_relaxed) != 0;
	}

	/** Block size the cache was built around, or zero while it is not valid. */
	uint64 GetBlockSize() const
	{
		return BlockSize.load(std::memory_order_relaxed);
	}

	/**
	 * Copies a previously stored block of GetBlockSize() bytes into OutDestination.
	 * @return true on a cache hit, false on a miss
	 */
	CORE_API bool Read(uint64 BlockKey, uint8* OutDestination);

	/**
	 * Stores a block of GetBlockSize() bytes, growing or evicting to find a slot for it.
	 * @return true if the block was written, false if it was already held or no slot could be found
	 */
	CORE_API bool Write(uint64 BlockKey, const uint8* Source);

	/**
	 * Decommits whole pages until at least BytesNeeded has been handed back. Safe to call from a commit that is
	 * failing for want of physical memory, since it never allocates.
	 *
	 * @param bForce Releases pages ElasticIoCache.MinSizeMB would otherwise hold back. Defaulted on, so a platform
	 *               honours the minimum by passing false everywhere it can still force a shrink before it OOMs.
	 * @return bytes released, which is zero once the cache is down to the size it is allowed to keep
	 */
	CORE_API uint64 Shrink(uint64 BytesNeeded, bool bForce = true);

	/**
	 * Bytes currently borrowed. Platform memory stats must exclude this from used physical, and it is readable
	 * without locking or constructing the cache so an allocator can consult it while holding its own locks.
	 */
	static uint64 GetCommittedBytes()
	{
		return CommittedBytes.load(std::memory_order_relaxed);
	}

#if !UE_BUILD_SHIPPING
	CORE_API void DumpStats();
	CORE_API void DumpAllSlotsInfo();
#endif

private:
	struct FSlot
	{
		uint64 BlockKey = 0;			// zero when the slot holds no data
		uint64 LastTouchCounter = 0;	// TouchCounter as of the last use, which is the LRU key and feeds the owning page's eviction score
		int32 HashNext = INDEX_NONE;
		int32 MoreRecentlyUsed = INDEX_NONE;
		int32 LessRecentlyUsed = INDEX_NONE;
		bool bInUse = false;
	};

	struct FPage
	{
		uint8* Base = nullptr;			// null while the page is not committed
		uint64 TouchSum = 0;			// sum of this page's slots' LastTouchCounter, which is what scores it for eviction
		uint32 NumUsedSlots = 0;
	};

	/** Reserves address space and sizes the metadata. The cache must be shut down first. */
	void Build(uint32 NumPages);

	/** Hands every page back and releases the metadata and address space. */
	void Shutdown();

	/** Commits up to the configured size, so a raised budget takes effect without waiting for a store. */
	void GrowToBudget();

	/**
	 * Optionally grows the cache up to the budget when the low level allocator is refreshed
	 */
	void OnAllocatorRefresh();

	/**
	 * Hands pages back if spare memory has fallen below ElasticIoCache.FreeMemShrinkThresholdMB. Polled once/frame
	 */
	void ShrinkToFreeMemThreshold();

	/** Headroom a commit must leave behind it, which is the higher of the two free memory thresholds. */
	uint64 GetRequiredHeadroomBytes() const;

	/** Bytes ElasticIoCache.MinSizeMB holds back from reclaim. Readable without the lock. */
	uint64 GetMinCommittedBytes() const;

	/**
	 * Decommits the least important pages until at least BytesNeeded has been released, stopping at
	 * GetMinCommittedBytes() unless bForce. CacheMutex must be held, and reentry must already be guarded.
	 * @return bytes released, which falls short of BytesNeeded once there is nothing left to give
	 */
	uint64 ReclaimPages(uint64 BytesNeeded, bool bForce);

	int32 FindSlot(uint64 BlockKey) const;
	int32 FindUnusedSlot() const;
	int32 AcquireSlotFor(uint64 BlockKey);
	void BindSlot(int32 SlotIndex, uint64 BlockKey);
	void ReleaseSlot(int32 SlotIndex);
	void TouchSlot(int32 SlotIndex);
	void PushMostRecentlyUsed(int32 SlotIndex);
	void UnlinkFromUseOrder(int32 SlotIndex);
	uint8* GetSlotMemory(int32 SlotIndex) const;
	uint32 GetBucketIndex(uint64 BlockKey) const;

	/** @return index of the page committed, or INDEX_NONE if the budget is full, headroom too tight, or growth backed off after a failure */
	int32 TryCommitOnePage();
	void DecommitPage(int32 PageIndex);
	int32 FindEvictionCandidatePage() const;

	void ResetCommitBackoff();

	/**
	 * Guards everything below. Two rules keep it deadlock free against the allocator, which calls Shrink() from
	 * a commit that has run out of physical memory:
	 *  - nothing allocates, frees or logs while it is held, since a reclaiming thread can be holding the
	 *    malloc's or the virtual allocator's lock while it waits for this one;
	 *  - the cache grows through FPlatformMemory::ElasticIoCacheTryCommit, which cannot reach Shrink() and
	 *    therefore cannot recurse onto this non-recursive mutex.
	 */
	UE::FMutex CacheMutex;

	/**
	 * Serializes ApplyConfiguration against itself, so two cvars changing at once cannot both decide to rebuild
	 * and leak a reservation. Never taken from the IO or allocation paths, so it is free to be held across the
	 * allocations Build and Shutdown make.
	 */
	UE::FMutex ConfigMutex;

	TArray<FPage> Pages;
	TArray<FSlot> Slots;
	TArray<int32> HashBuckets;

	/** Address space the pages are carved from, held for the lifetime of a build so it can be released on teardown. */
	FPlatformMemory::FPlatformVirtualMemoryBlock Reservation;

	uint8* CacheBase = nullptr;
	uint64 PageSize = 0;
	uint32 SlotsPerPage = 0;
	uint32 NumCommittedPages = 0;

	/** Running total of FPage::NumUsedSlots, so reporting occupancy does not have to walk every page. */
	uint32 NumUsedSlots = 0;

	int32 MostRecentlyUsedSlot = INDEX_NONE;
	int32 LeastRecentlyUsedSlot = INDEX_NONE;
	uint64 TouchCounter = 0;

	/** Growth back-off interval, doubling per consecutive commit failure and back to zero once one succeeds. */
	uint64 CommitBackoffCycles = 0;

	/** Cycle count before which no commit is attempted. */
	uint64 NextCommitAttemptCycles = 0;

	struct FCounters
	{
		uint64 Hits = 0;
		uint64 Misses = 0;
		uint64 SlotEvictions = 0;
		uint64 PageCommits = 0;
		uint64 PageDecommits = 0;
		uint64 CommitCycles = 0;

		/** Commits the OS refused, and the attempts skipped by the back-off those failures caused. */
		uint64 CommitFailures = 0;
		uint64 CommitBackoffSkips = 0;

		/** Reclaim driven by an allocation that could not find physical memory, as opposed to a lowered budget. */
		uint64 Shrinks = 0;
		uint64 ShrinkCycles = 0;

		/** Of those, the ones that took the cache below ElasticIoCache.MinSizeMB to avoid an out of memory. */
		uint64 ForcedShrinks = 0;

		/** Reclaim driven by the free memory shrink threshold, ahead of any allocation failing. */
		uint64 ThresholdShrinks = 0;
		uint64 ThresholdShrinkPages = 0;
	};

	FCounters Counters;

	FDelegateHandle EndFrameHandle;
	FDelegateHandle AllocatorRefreshHandle;

#if CSV_PROFILER_STATS
	/** Counter values as of the last CSV update, so per frame deltas can be published. */
	FCounters CsvBaseline;

	FDelegateHandle CsvProfileStartHandle;
	FDelegateHandle CsvEndFrameHandle;

	void OnCsvProfileStart();
	void OnCsvEndFrame();
#endif

	/** Block size the dispatcher gave us, retained across a teardown so the cache can be rebuilt by cvar. */
	uint64 ConfiguredBlockSize = 0;

	/** Non-zero only while the cache is built and usable. Atomic because callers probe it before taking CacheMutex. */
	std::atomic<uint64> BlockSize = 0;

	static CORE_API std::atomic<uint64> CommittedBytes;
};

#endif // PLATFORM_SUPPORTS_ELASTIC_IO_CACHE
