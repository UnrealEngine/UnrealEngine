// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoElasticBlockCache.h"

#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/StringBuilder.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/TypeHash.h"

#if PLATFORM_SUPPORTS_ELASTIC_IO_CACHE

#define ELASTIC_CACHE_CSV_STATS CSV_PROFILER_STATS && !UE_BUILD_SHIPPING

static_assert(PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY > 0,
	"PLATFORM_SUPPORTS_ELASTIC_IO_CACHE requires PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY to be set");

CSV_DEFINE_CATEGORY(ElasticIoCache, true);
CSV_DEFINE_CATEGORY(ElasticIoCacheDetail, (!UE_BUILD_SHIPPING));

static void OnElasticIoCacheConfigChanged(IConsoleVariable*)
{
	// A hotfix that switches the cache off, or to a block size it cannot use, is reported by ApplyConfiguration
	// itself rather than to whoever changed the cvar.
	FIoElasticBlockCache::Get().ApplyConfiguration();
}

/*
* Every cvar is applied live so the cache can be resized, or turned off, by hotfix.Size is
* ElasticIoCache.MaxSizeMB alone : zero tears it down and hands every page back, and any change to its shape
* rebuilds it from cold rather than trying to preserve its contents.
*/
static int32 GElasticIoCacheMaxSizeMB = 0;
static FAutoConsoleVariableRef CVarElasticIoCacheMaxSizeMB(
	TEXT("ElasticIoCache.MaxSizeMB"),
	GElasticIoCacheMaxSizeMB,
	TEXT("Maximum size of the elastic IO block cache in MB, memory allowing. Set to 0 to disable.\n"
		 "Runtime modification is supported - this rebuilds the cache, starting from cold (or frees it entirely)\n"
		 "if disabled.\n"),
	FConsoleVariableDelegate::CreateStatic(&OnElasticIoCacheConfigChanged),
	ECVF_Default);

static int32 GElasticIoCacheMinSizeMB = 0;
static FAutoConsoleVariableRef CVarElasticIoCacheMinSizeMB(
	TEXT("ElasticIoCache.MinSizeMB"),
	GElasticIoCacheMinSizeMB,
	TEXT("Size in MB the block cache will not shrink below, except to avoid running out of memory."),
	FConsoleVariableDelegate::CreateStatic(&OnElasticIoCacheConfigChanged),
	ECVF_Default);

static int32 GElasticIoCacheFreeMemGrowthThresholdMB = 64;
static FAutoConsoleVariableRef CVarElasticIoCacheFreeMemGrowthThresholdMB(
	TEXT("ElasticIoCache.FreeMemGrowthThresholdMB"),
	GElasticIoCacheFreeMemGrowthThresholdMB,
	TEXT("Free memory threshold above which block cache growth is allowed."),
	FConsoleVariableDelegate::CreateStatic(&OnElasticIoCacheConfigChanged),
	ECVF_Default);

// Deliberately lower than the growth threshold, so there is a band of spare memory in which the cache neither
// grows nor shrinks. Without that hysteresis a cache sitting at the threshold would commit and decommit the same
// page indefinitely, which is the cost this threshold exists to avoid.
static int32 GElasticIoCacheFreeMemShrinkThresholdMB = 32;
static FAutoConsoleVariableRef CVarElasticIoCacheFreeMemShrinkThresholdMB(
	TEXT("ElasticIoCache.FreeMemShrinkThresholdMB"),
	GElasticIoCacheFreeMemShrinkThresholdMB,
	TEXT("Free memory threshold below which the block cache releases pages without waiting to be asked. Set to 0 to only release under pressure."),
	FConsoleVariableDelegate::CreateStatic(&OnElasticIoCacheConfigChanged),
	ECVF_Default);

// These cvars allow us to avoid spamming commits if they fail (e.g due to fragmentation preventing us being able to acquire 2MB pages)
static int32 GElasticIoCacheCommitBackoffMinMs = 0;
static FAutoConsoleVariableRef CVarElasticIoCacheCommitBackoffMinMs(
	TEXT("ElasticIoCache.CommitBackoffMinMs"),
	GElasticIoCacheCommitBackoffMinMs,
	TEXT("How long the cache waits before retrying growth after a commit fails. Set to 0 to retry every time."),
	ECVF_Default);

static int32 GElasticIoCacheCommitBackoffMaxMs = 0;
static FAutoConsoleVariableRef CVarElasticIoCacheCommitBackoffMaxMs(
	TEXT("ElasticIoCache.CommitBackoffMaxMs"),
	GElasticIoCacheCommitBackoffMaxMs,
	TEXT("Longest the cache will wait between growth retries, which consecutive commit failures double up to."),
	ECVF_Default);

static int32 GElasticIoCacheRegrowOnAllocatorRefresh = 1;
static FAutoConsoleVariableRef CVarElasticIoCacheRegrowOnAllocatorRefresh(
	TEXT("ElasticIoCache.RegrowOnAllocatorRefresh"),
	GElasticIoCacheRegrowOnAllocatorRefresh,
	TEXT("Grow the cache back towards its budget whenever the low level allocator is refreshed."),
	ECVF_Default);

static int32 GElasticIoCacheForceMiss = 0;
static FAutoConsoleVariableRef CVarElasticIoCacheForceMiss(
	TEXT("ElasticIoCache.ForceMiss"),
	GElasticIoCacheForceMiss,
	TEXT("Report every lookup as a miss, so the cache costs what it costs but delivers no IO benefit."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommand GDumpElasticIoCacheStats(
	TEXT("ElasticIoCache.DumpStats"),
	TEXT("Dumps elastic IO block cache statistics to the log."),
	FConsoleCommandDelegate::CreateLambda([]()
		{
			FIoElasticBlockCache::Get().DumpStats();
		}));

static FAutoConsoleCommand GDumpElasticIoCacheAllSlotsInfo(
	TEXT("ElasticIoCache.DumpAllSlotsInfo"),
	TEXT("Dumps the age of every slot in the elastic IO block cache to the log, one line of CSV per page."),
	FConsoleCommandDelegate::CreateLambda([]()
		{
			FIoElasticBlockCache::Get().DumpAllSlotsInfo();
		}));
#endif // !UE_BUILD_SHIPPING

static uint64 MsToCycles(int32 Ms)
{
	return uint64(double(Ms) / 1000.0 / FPlatformTime::GetSecondsPerCycle64());
}

static float BytesToMB(uint64 SizeBytes)
{
	return float(double(SizeBytes) / (1024.0 * 1024.0));
}

std::atomic<uint64> FIoElasticBlockCache::CommittedBytes = 0;

FIoElasticBlockCache& FIoElasticBlockCache::Get()
{
	static FIoElasticBlockCache Singleton;
	return Singleton;
}

FIoStatus FIoElasticBlockCache::Initialize(uint64 InBlockSize)
{
	{
		UE::TUniqueLock ConfigLock(ConfigMutex);
		ConfiguredBlockSize = InBlockSize;
	}

	return ApplyConfiguration();
}

FIoStatus FIoElasticBlockCache::ApplyConfiguration()
{
	UE::TUniqueLock ConfigLock(ConfigMutex);

	// Registered before any early out, so a cache configured off still starts trimming when it is turned on by
	// hotfix. Safe to capture this raw: the cache is a singleton that outlives the engine loop.
	if (!EndFrameHandle.IsValid())
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddLambda([this]()
			{
				ShrinkToFreeMemThreshold();
			});
	}

	if (!AllocatorRefreshHandle.IsValid())
	{
		AllocatorRefreshHandle = FCoreDelegates::GetRefreshLowLevelAllocatorDelegate().AddLambda([this]()
			{
				OnAllocatorRefresh();
			});
	}

#if ELASTIC_CACHE_CSV_STATS
	if (!CsvEndFrameHandle.IsValid())
	{
		// The end frame delegate only fires while a capture is running, so the counters have to be rebased when one starts
		CsvProfileStartHandle = FCsvProfiler::Get()->OnCSVProfileStart().AddLambda([this]() { OnCsvProfileStart(); });
		CsvEndFrameHandle = FCsvProfiler::Get()->OnCSVProfileEndFrame().AddLambda([this]() { OnCsvEndFrame(); });
	}
#endif

	const uint64 Granularity = PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY;
	const uint64 MaxSizeBytes = uint64(FMath::Clamp(GElasticIoCacheMaxSizeMB, 0, 4096)) * 1024 * 1024;
	const uint32 DesiredPages = Granularity > 0 ? uint32(MaxSizeBytes / Granularity) : 0;

	// A block has to tile a page exactly, since a slot is a block and no read may span two slots.
	const bool bUsableBlockSize = ConfiguredBlockSize > 0
		&& ConfiguredBlockSize <= Granularity
		&& (Granularity % ConfiguredBlockSize) == 0;

	if (!bUsableBlockSize || DesiredPages == 0)
	{
		if (IsValid())
		{
			Shutdown();
			UE_LOGF(LogMemory, Display, "Elastic IO block cache disabled (MaxSizeMB=%d).", GElasticIoCacheMaxSizeMB);
		}

		if (!bUsableBlockSize && ConfiguredBlockSize > 0)
		{
			// Warned rather than left to the caller, so a block size the cache cannot use is never mistaken for
			// a cache that is simply switched off - including when a hotfix is what made it unusable.
			UE_LOGF(LogMemory, Warning, "Elastic IO block cache needs a block size that divides %lluKB, but was given %lluKB. Cache is off.",
				Granularity >> 10, ConfiguredBlockSize >> 10);

			return EIoErrorCode::InvalidParameter;
		}

		return EIoErrorCode::Disabled;
	}

	// Nothing preserves cache contents across a change of shape, so a resize is a teardown and a cold rebuild.
	// That is the right trade for something only changed by hand or by hotfix.
	if (GetBlockSize() != ConfiguredBlockSize || PageSize != Granularity || uint32(Pages.Num()) != DesiredPages)
	{
		Shutdown();
		Build(DesiredPages);
	}

	GrowToBudget();

	// A raised threshold has to take effect now rather than at the next frame, since a hotfix may well be trying
	// to get memory back from a title that is already struggling for it.
	ShrinkToFreeMemThreshold();

	// Logged on every change rather than only on a rebuild, so a log always shows what a live title is actually
	// running with, even when a hotfix only moved a threshold. Safe to read the arrays unlocked: ConfigMutex is
	// held, and nothing outside this function changes their shape.
	UE_LOGF(LogMemory, Display,
		"Elastic IO block cache enabled: %lluMB budget (%d pages of %lluKB), %d slots of %lluKB, %lluMB committed. "
		"Grows above %dMB free, shrinks below %dMB free, but never below %dMB short of an OOM.",
		(uint64(Pages.Num()) * Granularity) >> 20, Pages.Num(), Granularity >> 10,
		Slots.Num(), ConfiguredBlockSize >> 10, GetCommittedBytes() >> 20,
		GElasticIoCacheFreeMemGrowthThresholdMB, GElasticIoCacheFreeMemShrinkThresholdMB, GElasticIoCacheMinSizeMB);

	return FIoStatus::Ok;
}

void FIoElasticBlockCache::Build(uint32 NumPages)
{
	check(!IsValid());

	constexpr uint64 Granularity = PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY;
	const uint32 NewSlotsPerPage = uint32(Granularity / ConfiguredBlockSize);
	const int32 NumSlots = int32(NumPages) * int32(NewSlotsPerPage);

	// Sizing the metadata and reserving the address space both allocate, and an allocation that runs out of
	// physical memory reclaims from this cache. The malloc and the virtual allocator hold locks of their own that
	// a reclaiming thread can be waiting behind, so CacheMutex must not be held across either.
	TArray<FPage> NewPages;
	TArray<FSlot> NewSlots;
	TArray<int32> NewHashBuckets;
	NewPages.SetNum(int32(NumPages));
	NewSlots.SetNum(NumSlots);
	NewHashBuckets.Init(INDEX_NONE, int32(FMath::RoundUpToPowerOfTwo(uint32(NumSlots) * 2)));

	// One reservation for the whole cache, with a page of headroom so the base can be aligned inside it. Only
	// the physical pages behind it are committed and decommitted.
	const uint64 ReserveSize = uint64(NumPages) * Granularity + Granularity;
	FPlatformMemory::FPlatformVirtualMemoryBlock NewReservation = FPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(ReserveSize);

	{
		UE::TUniqueLock Lock(CacheMutex);

		Pages = MoveTemp(NewPages);
		Slots = MoveTemp(NewSlots);
		HashBuckets = MoveTemp(NewHashBuckets);
		Reservation = NewReservation;
		CacheBase = Align(static_cast<uint8*>(NewReservation.GetVirtualPointer()), Granularity);
		PageSize = Granularity;
		SlotsPerPage = NewSlotsPerPage;
		BlockSize.store(ConfiguredBlockSize, std::memory_order_relaxed);
	}

	UE_LOGF(LogMemory, Display, "Elastic IO block cache rebuilt from cold.");
}

void FIoElasticBlockCache::Shutdown()
{
	// Both the metadata and the address space are released after the lock is dropped, for the same reason Build
	// allocates outside it.
	TArray<FPage> DeadPages;
	TArray<FSlot> DeadSlots;
	TArray<int32> DeadHashBuckets;
	FPlatformMemory::FPlatformVirtualMemoryBlock DeadReservation;
	{
		UE::TUniqueLock Lock(CacheMutex);

		BlockSize.store(0, std::memory_order_relaxed);

		for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
		{
			if (Pages[PageIndex].Base != nullptr)
			{
				DecommitPage(PageIndex);
			}
		}
		check(NumCommittedPages == 0);
		check(NumUsedSlots == 0);	// decommitting every page releases every slot it held

		DeadPages = MoveTemp(Pages);
		DeadSlots = MoveTemp(Slots);
		DeadHashBuckets = MoveTemp(HashBuckets);
		DeadReservation = Reservation;

		Reservation = FPlatformMemory::FPlatformVirtualMemoryBlock();
		CacheBase = nullptr;
		PageSize = 0;
		SlotsPerPage = 0;
		MostRecentlyUsedSlot = INDEX_NONE;
		LeastRecentlyUsedSlot = INDEX_NONE;
		ResetCommitBackoff();
	}

	DeadReservation.FreeVirtual();
}

void FIoElasticBlockCache::ResetCommitBackoff()
{
	CommitBackoffCycles = 0;
	NextCommitAttemptCycles = 0;
}

void FIoElasticBlockCache::GrowToBudget()
{
	UE::TUniqueLock Lock(CacheMutex);

	// A config change is a deliberate act, so it gets a clean attempt rather than inheriting an in-flight back-off.
	ResetCommitBackoff();

	while (TryCommitOnePage() != INDEX_NONE)
	{
	}
}

void FIoElasticBlockCache::OnAllocatorRefresh()
{
	// This is registered after the VLPA refresh method, so it will only claim pages VLPA hasn't already taken as backstore
	if (!GElasticIoCacheRegrowOnAllocatorRefresh || !IsValid())
	{
		return;
	}

	GrowToBudget();
}

#if ELASTIC_CACHE_CSV_STATS
void FIoElasticBlockCache::OnCsvProfileStart()
{
	UE::TUniqueLock Lock(CacheMutex);

	CsvBaseline = Counters;
}

void FIoElasticBlockCache::OnCsvEndFrame()
{
	if (!IsValid())
	{
		return;
	}

	uint32 LocalNumCommittedPages = 0;
	uint32 LocalNumUsedSlots = 0;
	uint64 LocalBlockSize = 0;
	FCounters Delta;
	{
		// Snapshotted under the lock and published outside it, because recording a stat can allocate and
		// CacheMutex must not be held across an allocation. See the note in Build().
		UE::TUniqueLock Lock(CacheMutex);

		LocalBlockSize = GetBlockSize();
		LocalNumCommittedPages = NumCommittedPages;
		LocalNumUsedSlots = NumUsedSlots;

		Delta.Hits = Counters.Hits - CsvBaseline.Hits;
		Delta.Misses = Counters.Misses - CsvBaseline.Misses;
		Delta.SlotEvictions = Counters.SlotEvictions - CsvBaseline.SlotEvictions;
		Delta.PageCommits = Counters.PageCommits - CsvBaseline.PageCommits;
		Delta.CommitCycles = Counters.CommitCycles - CsvBaseline.CommitCycles;
		Delta.CommitFailures = Counters.CommitFailures - CsvBaseline.CommitFailures;
		Delta.CommitBackoffSkips = Counters.CommitBackoffSkips - CsvBaseline.CommitBackoffSkips;
		Delta.PageDecommits = Counters.PageDecommits - CsvBaseline.PageDecommits;
		Delta.Shrinks = Counters.Shrinks - CsvBaseline.Shrinks;
		Delta.ShrinkCycles = Counters.ShrinkCycles - CsvBaseline.ShrinkCycles;
		Delta.ForcedShrinks = Counters.ForcedShrinks - CsvBaseline.ForcedShrinks;
		Delta.ThresholdShrinks = Counters.ThresholdShrinks - CsvBaseline.ThresholdShrinks;
		Delta.ThresholdShrinkPages = Counters.ThresholdShrinkPages - CsvBaseline.ThresholdShrinkPages;
		CsvBaseline = Counters;
	}

	CSV_CUSTOM_STAT(ElasticIoCache, CommittedMB, BytesToMB(uint64(LocalNumCommittedPages) * PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(ElasticIoCache, Hits, int32(Delta.Hits), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(ElasticIoCache, Misses, int32(Delta.Misses), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(ElasticIoCache, CommitMs, float(FPlatformTime::ToMilliseconds64(Delta.CommitCycles)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(ElasticIoCache, Shrinks, int32(Delta.Shrinks), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(ElasticIoCache, ShrinkMs, float(FPlatformTime::ToMilliseconds64(Delta.ShrinkCycles)), ECsvCustomStatOp::Set);

	if (FCsvProfiler::Get()->IsCategoryEnabled(CSV_CATEGORY_INDEX(ElasticIoCacheDetail)))
	{
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, SlotsUsed, int32(LocalNumUsedSlots), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, ServedMB, BytesToMB(Delta.Hits * LocalBlockSize), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, SlotEvictions, int32(Delta.SlotEvictions), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, PagesCommitted, int32(Delta.PageCommits), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, CommitFailures, int32(Delta.CommitFailures), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, CommitBackoffSkips, int32(Delta.CommitBackoffSkips), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, PagesDecommitted, int32(Delta.PageDecommits), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, ForcedShrinks, int32(Delta.ForcedShrinks), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, ThresholdShrinks, int32(Delta.ThresholdShrinks), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, ThresholdShrinkMB, BytesToMB(Delta.ThresholdShrinkPages * PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(ElasticIoCacheDetail, HeadroomMB, BytesToMB(FPlatformMemory::GetPhysicalHeadroomFast()), ECsvCustomStatOp::Set);
	}
}
#endif // ELASTIC_CACHE_CSV_STATS

bool FIoElasticBlockCache::Read(uint64 BlockKey, uint8* OutDestination)
{
	if (!IsValid())
	{
		return false;
	}

	UE::TUniqueLock Lock(CacheMutex);

	// Rechecked, because the probe can race with teardown
	if (!IsValid())
	{
		return false;
	}

	const int32 SlotIndex = FindSlot(BlockKey);
	if (SlotIndex == INDEX_NONE)
	{
		++Counters.Misses;
		return false;
	}

	// Hits are serialized against each other by CacheMutex. Even so a copy costs orders of magnitude less
	// than the read it replaces, so pinning slots to copy outside the lock is not worth the complexity yet.
	FMemory::Memcpy(OutDestination, GetSlotMemory(SlotIndex), GetBlockSize());
	TouchSlot(SlotIndex);
	++Counters.Hits;

	// Everything above still ran, so the caller pays the full cost of the cache and then reads from disk anyway.
	// That isolates what the cache costs from what its hits save, which are otherwise impossible to separate
	// because faster IO delivers more content and moves every other cost with it.
	return GElasticIoCacheForceMiss == 0;
}

bool FIoElasticBlockCache::Write(uint64 BlockKey, const uint8* Source)
{
	if (!IsValid())
	{
		return false;
	}

	UE::TUniqueLock Lock(CacheMutex);

	// Rechecked, because the probe can race with teardown
	if (!IsValid())
	{
		return false;
	}

	int32 SlotIndex = FindSlot(BlockKey);
	if (SlotIndex != INDEX_NONE)
	{
		// Already stored, and a block key identifies immutable content, so the slot holds these bytes already.
		TouchSlot(SlotIndex);
		return false;
	}

	SlotIndex = AcquireSlotFor(BlockKey);
	if (SlotIndex == INDEX_NONE)
	{
		return false;
	}

	FMemory::Memcpy(GetSlotMemory(SlotIndex), Source, GetBlockSize());
	return true;
}

uint64 FIoElasticBlockCache::Shrink(uint64 BytesNeeded, bool bForce)
{
	// Keyed off what is actually committed rather than the enabled state, so a cache torn down mid flight can still
	// be reclaimed from.
	if (GetCommittedBytes() <= (bForce ? 0 : GetMinCommittedBytes()))
	{
		return 0;
	}

	// Timed from before the lock, because a thread queued behind another thread's reclaim pays for that wait too.
	const uint64 StartCycles = FPlatformTime::Cycles64();

	UE::TUniqueLock Lock(CacheMutex);

	const uint64 ReleasedBytes = ReclaimPages(BytesNeeded, bForce);
	if (ReleasedBytes > 0)
	{
		++Counters.Shrinks;
		Counters.ShrinkCycles += FPlatformTime::Cycles64() - StartCycles;

		if (GetCommittedBytes() < GetMinCommittedBytes())
		{
			++Counters.ForcedShrinks;
		}
	}

	return ReleasedBytes;
}

uint64 FIoElasticBlockCache::GetRequiredHeadroomBytes() const
{
	// Taking the higher of the two means a shrink threshold raised past the growth threshold makes the cache more
	// reluctant to grow, rather than leaving a band in which it would grow and shrink in turn.
	const int32 ThresholdMB = FMath::Max(GElasticIoCacheFreeMemGrowthThresholdMB, GElasticIoCacheFreeMemShrinkThresholdMB);

	return uint64(FMath::Max(ThresholdMB, 0)) * 1024 * 1024;
}

uint64 FIoElasticBlockCache::GetMinCommittedBytes() const
{
	// Not clamped to the budget: a min above the max simply means reclaim never finds anything to take.
	return uint64(FMath::Max(GElasticIoCacheMinSizeMB, 0)) * 1024 * 1024;
}

void FIoElasticBlockCache::ShrinkToFreeMemThreshold()
{
	const uint64 ThresholdBytes = uint64(FMath::Max(GElasticIoCacheFreeMemShrinkThresholdMB, 0)) * 1024 * 1024;
	if (ThresholdBytes == 0 || GetCommittedBytes() <= GetMinCommittedBytes())
	{
		return;
	}

	// Headroom treats the cache's own pages as used, so releasing a page raises it by exactly that much and the
	// shortfall is the amount to hand back.
	const uint64 HeadroomBytes = FPlatformMemory::GetPhysicalHeadroomFast();
	if (HeadroomBytes >= ThresholdBytes)
	{
		return;
	}

	// This is safe in this instance because it's not called inside malloc
	CSV_SCOPED_TIMING_STAT(ElasticIoCacheDetail, ThresholdShrink);

	UE::TUniqueLock Lock(CacheMutex);

	const uint64 ReleasedBytes = ReclaimPages(ThresholdBytes - HeadroomBytes, /*bForce*/ false);
	if (ReleasedBytes > 0)
	{
		++Counters.ThresholdShrinks;
		Counters.ThresholdShrinkPages += ReleasedBytes / PageSize;
	}
}

uint64 FIoElasticBlockCache::ReclaimPages(uint64 BytesNeeded, bool bForce)
{
	// Also covers PageSize being zero, which a teardown between the caller's unlocked check and this lock leaves behind.
	if (NumCommittedPages == 0)
	{
		return 0;
	}

	// Rounded up, so a minimum that is not a whole number of pages keeps the page it straddles rather than losing it.
	const uint32 MinimumPageCount = bForce ? 0 : uint32(FMath::DivideAndRoundUp(GetMinCommittedBytes(), PageSize));

	uint64 ReleasedBytes = 0;
	while (ReleasedBytes < BytesNeeded && NumCommittedPages > MinimumPageCount)
	{
		DecommitPage(FindEvictionCandidatePage());
		ReleasedBytes += PageSize;
	}

	return ReleasedBytes;
}

#if !UE_BUILD_SHIPPING
void FIoElasticBlockCache::DumpStats()
{
	// Snapshotted rather than logged in place, because logging allocates and CacheMutex must not be held across
	// an allocation. See the note in Build().
	uint32 LocalNumCommittedPages = 0;
	int32 NumPages = 0;
	uint32 LocalNumUsedSlots = 0;
	int32 NumSlots = 0;
	FCounters LocalCounters;
	{
		UE::TUniqueLock Lock(CacheMutex);

		if (!IsValid())
		{
			NumPages = INDEX_NONE;
		}
		else
		{
			LocalNumCommittedPages = NumCommittedPages;
			LocalNumUsedSlots = NumUsedSlots;
			NumPages = Pages.Num();
			NumSlots = Slots.Num();
			LocalCounters = Counters;
		}
	}

	if (NumPages == INDEX_NONE)
	{
		UE_LOGF(LogMemory, Display, "Elastic IO block cache is disabled (ElasticIoCache.MaxSizeMB=%d).", GElasticIoCacheMaxSizeMB);
		return;
	}

	const uint64 NumLookups = LocalCounters.Hits + LocalCounters.Misses;

	UE_LOGF(LogMemory, Display, "Elastic IO block cache: %dMB committed (%d/%d pages), %d/%d slots used.",
		int32((uint64(LocalNumCommittedPages) * PLATFORM_ELASTIC_IO_CACHE_PAGE_GRANULARITY) >> 20), int32(LocalNumCommittedPages), NumPages, int32(LocalNumUsedSlots), NumSlots);
	UE_LOGF(LogMemory, Display, "  %llu hits, %llu misses (%.2f%% hit rate), %llu slots evicted.",
		LocalCounters.Hits, LocalCounters.Misses, NumLookups > 0 ? 100.0 * double(LocalCounters.Hits) / double(NumLookups) : 0.0, LocalCounters.SlotEvictions);
	UE_LOGF(LogMemory, Display, "  %llu pages committed, costing %.2fms in total, %llu pages decommitted.",
		LocalCounters.PageCommits, FPlatformTime::ToMilliseconds64(LocalCounters.CommitCycles), LocalCounters.PageDecommits);
	UE_LOGF(LogMemory, Display, "  %llu commits refused for want of a contiguous page, backing off %llu further attempts.",
		LocalCounters.CommitFailures, LocalCounters.CommitBackoffSkips);
	UE_LOGF(LogMemory, Display, "  %llu reclaims under memory pressure, costing %.2fms in total, %llu of them digging into the %dMB minimum.",
		LocalCounters.Shrinks, FPlatformTime::ToMilliseconds64(LocalCounters.ShrinkCycles), LocalCounters.ForcedShrinks, GElasticIoCacheMinSizeMB);
	UE_LOGF(LogMemory, Display, "  %llu shrinks to the %dMB free memory threshold, releasing %llu pages.",
		LocalCounters.ThresholdShrinks, GElasticIoCacheFreeMemShrinkThresholdMB, LocalCounters.ThresholdShrinkPages);
}
#endif // !UE_BUILD_SHIPPING

#if !UE_BUILD_SHIPPING
void FIoElasticBlockCache::DumpAllSlotsInfo()
{
	// ConfigMutex pins the shape of the arrays, so the snapshot only has to be sized once, and unlike CacheMutex
	// it is safe to allocate and log while holding it.
	UE::TUniqueLock ConfigLock(ConfigMutex);

	if (!IsValid())
	{
		UE_LOGF(LogMemory, Display, "Elastic IO block cache is disabled (ElasticIoCache.MaxSizeMB=%d).", GElasticIoCacheMaxSizeMB);
		return;
	}

	const int32 NumPages = Pages.Num();
	const int32 NumSlots = Slots.Num();
	const int32 LocalSlotsPerPage = int32(SlotsPerPage);

	TArray<FPage> PageSnapshot;
	TArray<uint64> SlotTouchCounters;
	PageSnapshot.SetNum(NumPages);
	SlotTouchCounters.SetNum(NumSlots);

	uint64 LocalTouchCounter = 0;
	{
		// Copied out rather than walked in place, because formatting and logging allocate and CacheMutex must not
		// be held across an allocation. See the note in Build().
		UE::TUniqueLock Lock(CacheMutex);

		LocalTouchCounter = TouchCounter;
		FMemory::Memcpy(PageSnapshot.GetData(), Pages.GetData(), sizeof(FPage) * NumPages);

		for (int32 SlotIndex = 0; SlotIndex < NumSlots; ++SlotIndex)
		{
			const FSlot& Slot = Slots[SlotIndex];
			SlotTouchCounters[SlotIndex] = Slot.bInUse ? Slot.LastTouchCounter : 0;
		}
	}

	UE_LOGF(LogMemory, Display, "Elastic IO block cache slot ages: %d pages of %d slots, TouchCounter=%llu. A slot age of 0 means unused.",
		NumPages, LocalSlotsPerPage, LocalTouchCounter);
	UE_LOGF(LogMemory, Display, "Page,Committed,UsedSlots,TouchSum,SlotAges");

	TStringBuilder<1024> Line;
	for (int32 PageIndex = 0; PageIndex < NumPages; ++PageIndex)
	{
		const FPage& Page = PageSnapshot[PageIndex];

		Line.Reset();
		Line.Appendf(TEXT("%d,%d,%u,%llu"), PageIndex, Page.Base != nullptr ? 1 : 0, Page.NumUsedSlots, Page.TouchSum);

		const int32 FirstSlotIndex = PageIndex * LocalSlotsPerPage;
		for (int32 SlotIndex = FirstSlotIndex; SlotIndex < FirstSlotIndex + LocalSlotsPerPage; ++SlotIndex)
		{
			Line.Appendf(TEXT(",%llu"), SlotTouchCounters[SlotIndex]);
		}
		UE_LOGF(LogMemory, Display, "%ls", Line.ToString());
	}
}
#endif // !UE_BUILD_SHIPPING

int32 FIoElasticBlockCache::TryCommitOnePage()
{
	// Pages is sized to the configured budget by Build(), so full capacity is the budget.
	if (NumCommittedPages >= uint32(Pages.Num()))
	{
		return INDEX_NONE;
	}

	// Don't commit if we're still in a back-off period
	if (FPlatformTime::Cycles64() < NextCommitAttemptCycles)
	{
		++Counters.CommitBackoffSkips;
		return INDEX_NONE;
	}

	// Headroom counts what this cache already holds as used and discounts extra development memory
	if (FPlatformMemory::GetPhysicalHeadroomFast() < GetRequiredHeadroomBytes() + PageSize)
	{
		return INDEX_NONE;
	}

	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		FPage& Page = Pages[PageIndex];
		if (Page.Base != nullptr)
		{
			continue;
		}

		uint8* PageBase = CacheBase + uint64(PageIndex) * PageSize;

		// Timed across the failure path too, since a commit that stalls and then fails still cost the caller the time.
		const uint64 StartCycles = FPlatformTime::Cycles64();
		const bool bCommitted = FPlatformMemory::ElasticIoCacheTryCommit(PageBase, PageSize);
		const uint64 EndCycles = FPlatformTime::Cycles64();
		Counters.CommitCycles += EndCycles - StartCycles;

		if (!bCommitted)
		{
			++Counters.CommitFailures;

			// Note: setting the min to zero effectively disables the backoff
			CommitBackoffCycles = FMath::Clamp(CommitBackoffCycles * 2, MsToCycles(GElasticIoCacheCommitBackoffMinMs), MsToCycles(GElasticIoCacheCommitBackoffMaxMs));
			NextCommitAttemptCycles = EndCycles + CommitBackoffCycles;

			return INDEX_NONE;
		}

		Page.Base = PageBase;
		++NumCommittedPages;
		++Counters.PageCommits;
		CommittedBytes.fetch_add(PageSize, std::memory_order_relaxed);
		ResetCommitBackoff();

		return PageIndex;
	}

	return INDEX_NONE;
}

void FIoElasticBlockCache::DecommitPage(int32 PageIndex)
{
	FPage& Page = Pages[PageIndex];
	check(Page.Base != nullptr);

	const int32 FirstSlotIndex = PageIndex * int32(SlotsPerPage);
	for (int32 SlotIndex = FirstSlotIndex; SlotIndex < FirstSlotIndex + int32(SlotsPerPage); ++SlotIndex)
	{
		if (Slots[SlotIndex].bInUse)
		{
			ReleaseSlot(SlotIndex);
		}
	}
	check(Page.NumUsedSlots == 0);

	// Stop excluding the page from used physical before it stops being ours, so that a concurrent stats read
	// can only ever over-report usage.
	CommittedBytes.fetch_sub(PageSize, std::memory_order_relaxed);
	FPlatformMemory::ElasticIoCacheDecommit(Page.Base, PageSize);

	Page.Base = nullptr;
	Page.TouchSum = 0;
	--NumCommittedPages;
	++Counters.PageDecommits;
}

int32 FIoElasticBlockCache::FindEvictionCandidatePage() const
{
	// Score each page by its TouchSum. This scales with the combined age of its component slots
	int32 CandidatePageIndex = INDEX_NONE;
	uint64 CandidateScore = MAX_uint64;

	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		const FPage& Page = Pages[PageIndex];
		if (Page.Base == nullptr)
		{
			continue;
		}

		if (Page.TouchSum < CandidateScore)
		{
			CandidateScore = Page.TouchSum;
			CandidatePageIndex = PageIndex;
		}
	}

	check(CandidatePageIndex != INDEX_NONE);
	return CandidatePageIndex;
}

uint32 FIoElasticBlockCache::GetBucketIndex(uint64 BlockKey) const
{
	return GetTypeHash(BlockKey) & uint32(HashBuckets.Num() - 1);
}

uint8* FIoElasticBlockCache::GetSlotMemory(int32 SlotIndex) const
{
	const int32 PageIndex = SlotIndex / int32(SlotsPerPage);
	const int32 SlotInPage = SlotIndex % int32(SlotsPerPage);

	return Pages[PageIndex].Base + uint64(SlotInPage) * GetBlockSize();
}

int32 FIoElasticBlockCache::FindSlot(uint64 BlockKey) const
{
	for (int32 SlotIndex = HashBuckets[GetBucketIndex(BlockKey)]; SlotIndex != INDEX_NONE; SlotIndex = Slots[SlotIndex].HashNext)
	{
		if (Slots[SlotIndex].BlockKey == BlockKey)
		{
			return SlotIndex;
		}
	}
	return INDEX_NONE;
}

int32 FIoElasticBlockCache::FindUnusedSlot() const
{
	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		const FPage& Page = Pages[PageIndex];
		if (Page.Base == nullptr || Page.NumUsedSlots == SlotsPerPage)
		{
			continue;
		}

		const int32 FirstSlotIndex = PageIndex * int32(SlotsPerPage);
		for (int32 SlotIndex = FirstSlotIndex; SlotIndex < FirstSlotIndex + int32(SlotsPerPage); ++SlotIndex)
		{
			if (!Slots[SlotIndex].bInUse)
			{
				return SlotIndex;
			}
		}
	}
	return INDEX_NONE;
}

int32 FIoElasticBlockCache::AcquireSlotFor(uint64 BlockKey)
{
	int32 SlotIndex = FindUnusedSlot();

	if (SlotIndex == INDEX_NONE)
	{
		// A page that has just been committed holds no data, so its first slot is free by construction and there is no need to go looking for one.
		const int32 CommittedPageIndex = TryCommitOnePage();
		if (CommittedPageIndex != INDEX_NONE)
		{
			SlotIndex = CommittedPageIndex * int32(SlotsPerPage);
		}
	}

	if (SlotIndex == INDEX_NONE)
	{
		SlotIndex = LeastRecentlyUsedSlot;
		if (SlotIndex == INDEX_NONE)
		{
			// Every page is full and there is nothing to evict, which only happens when the cache is built but holds no committed pages at all
			return INDEX_NONE;
		}

		ReleaseSlot(SlotIndex);
		++Counters.SlotEvictions;
	}

	BindSlot(SlotIndex, BlockKey);
	return SlotIndex;
}

void FIoElasticBlockCache::BindSlot(int32 SlotIndex, uint64 BlockKey)
{
	FSlot& Slot = Slots[SlotIndex];
	check(!Slot.bInUse);

	Slot.BlockKey = BlockKey;
	Slot.bInUse = true;

	int32& BucketHead = HashBuckets[GetBucketIndex(BlockKey)];
	Slot.HashNext = BucketHead;
	BucketHead = SlotIndex;

	FPage& Page = Pages[SlotIndex / int32(SlotsPerPage)];
	++Page.NumUsedSlots;
	++NumUsedSlots;

	Slot.LastTouchCounter = ++TouchCounter;
	Page.TouchSum += Slot.LastTouchCounter;

	PushMostRecentlyUsed(SlotIndex);
}

void FIoElasticBlockCache::ReleaseSlot(int32 SlotIndex)
{
	FSlot& Slot = Slots[SlotIndex];
	check(Slot.bInUse);

	int32* Link = &HashBuckets[GetBucketIndex(Slot.BlockKey)];
	while (*Link != SlotIndex)
	{
		check(*Link != INDEX_NONE);
		Link = &Slots[*Link].HashNext;
	}
	*Link = Slot.HashNext;

	UnlinkFromUseOrder(SlotIndex);

	FPage& Page = Pages[SlotIndex / int32(SlotsPerPage)];
	Page.TouchSum -= Slot.LastTouchCounter;
	--Page.NumUsedSlots;
	--NumUsedSlots;

	Slot.BlockKey = 0;
	Slot.bInUse = false;
	Slot.HashNext = INDEX_NONE;
	Slot.LastTouchCounter = 0;
}

void FIoElasticBlockCache::TouchSlot(int32 SlotIndex)
{
	UnlinkFromUseOrder(SlotIndex);

	FSlot& Slot = Slots[SlotIndex];
	FPage& Page = Pages[SlotIndex / int32(SlotsPerPage)];

	const uint64 PreviousTouchCounter = Slot.LastTouchCounter;
	Slot.LastTouchCounter = ++TouchCounter;
	Page.TouchSum += Slot.LastTouchCounter - PreviousTouchCounter;

	PushMostRecentlyUsed(SlotIndex);
}

void FIoElasticBlockCache::PushMostRecentlyUsed(int32 SlotIndex)
{
	FSlot& Slot = Slots[SlotIndex];

	Slot.MoreRecentlyUsed = INDEX_NONE;
	Slot.LessRecentlyUsed = MostRecentlyUsedSlot;

	if (MostRecentlyUsedSlot != INDEX_NONE)
	{
		Slots[MostRecentlyUsedSlot].MoreRecentlyUsed = SlotIndex;
	}
	else
	{
		LeastRecentlyUsedSlot = SlotIndex;
	}

	MostRecentlyUsedSlot = SlotIndex;
}

void FIoElasticBlockCache::UnlinkFromUseOrder(int32 SlotIndex)
{
	const FSlot& Slot = Slots[SlotIndex];

	if (Slot.MoreRecentlyUsed != INDEX_NONE)
	{
		Slots[Slot.MoreRecentlyUsed].LessRecentlyUsed = Slot.LessRecentlyUsed;
	}
	else
	{
		check(MostRecentlyUsedSlot == SlotIndex);
		MostRecentlyUsedSlot = Slot.LessRecentlyUsed;
	}

	if (Slot.LessRecentlyUsed != INDEX_NONE)
	{
		Slots[Slot.LessRecentlyUsed].MoreRecentlyUsed = Slot.MoreRecentlyUsed;
	}
	else
	{
		check(LeastRecentlyUsedSlot == SlotIndex);
		LeastRecentlyUsedSlot = Slot.MoreRecentlyUsed;
	}

	Slots[SlotIndex].MoreRecentlyUsed = INDEX_NONE;
	Slots[SlotIndex].LessRecentlyUsed = INDEX_NONE;
}

#endif // PLATFORM_SUPPORTS_ELASTIC_IO_CACHE
