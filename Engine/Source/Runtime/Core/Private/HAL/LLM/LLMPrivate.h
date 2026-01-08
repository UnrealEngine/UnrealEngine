// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/LowLevelMemTracker.h"

#if ENABLE_LOW_LEVEL_MEM_TRACKER
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SortedMap.h"
#include "HAL/CriticalSection.h"
#include "HAL/LLM/MemoryUtils.h"
#include "HAL/PlatformMutex.h"
#include "Misc/Optional.h"
#include "Misc/ScopeRWLock.h"
#include "ProfilingDebugging/CsvProfiler.h"

// Private defines configuring LLM; see also public defines in LowLevelMemTracker.h
// LLM_ALLOW_NAMES_TAGS: Set to 1 to allow arbitrary FNames to be used as tags, at the cost of more LLM memory usage per allocation. Set to 0 to store only the top-level ELLMTag for each allocation.
// LLM_SCOPES always use FNames for the definition of their tag
// Storing these tags on each allocation however requires 4 bytes per allocation
// To reduce the memory overhead of LLM, this can be reduced to 1 byte per allocation at the cost of showing only the top-level 256 Tags; tags are replaced with their containing toplevel tag during allocation.
// This setting is ignored if features requiring more information per allocation (LLM_ALLOW_STATS, LLM_ALLOW_ASSETS_TAGS) are enabled
#ifndef LLM_ALLOW_NAMES_TAGS
	#define LLM_ALLOW_NAMES_TAGS 1
#endif

// Enable storing the full tag for each alloc if (1) arbitrary names tags are allowed or (2) Stats are allowed (stats use names tags) or (3) Asset tags are allowed (assets use names tags)
#define LLM_ENABLED_FULL_TAGS (LLM_ALLOW_NAMES_TAGS || LLM_ALLOW_STATS || LLM_ALLOW_ASSETS_TAGS)

// Whether to enable running with reduced threads. This is currently enabled because the engine crashes with -norenderthread
#define LLM_ENABLED_REDUCE_THREADS 0

// this controls if the commandline is used to enable tracking, or to disable it. If LLM_COMMANDLINE_ENABLES_FUNCTIONALITY is true, 
// then tracking will only happen through Engine::Init(), at which point it will be disabled unless the commandline tells 
// it to keep going (with -llm). If LLM_COMMANDLINE_ENABLES_FUNCTIONALITY is false, then tracking will be on unless the commandline
// disables it (with -nollm)
#ifndef LLM_COMMANDLINE_ENABLES_FUNCTIONALITY
	#define LLM_COMMANDLINE_ENABLES_FUNCTIONALITY 1
#endif 

// when set to 1, forces LLM to be enabled without having to parse the command line.
#ifndef LLM_AUTO_ENABLE
	#define LLM_AUTO_ENABLE 0
#endif

// There is a little memory and cpu overhead in tracking peak memory but it is generally more useful than current memory.
// Disable if you need a little more memory or speed
#define LLM_ENABLED_TRACK_PEAK_MEMORY 1

// Enable to allow memory tracking to be passed through to external tools without the extra overhead of LLM also tracking allocations.
#define UE_ONLY_USE_PLATFORM_TRACKER 0

#define LLM_CSV_PROFILER_WRITER_ENABLED CSV_PROFILER_STATS

static_assert(static_cast<uint32>(ELLMTagSet::Max) == 4, "You added a new TagSet, please update the #ifs below");
#if LLM_ALLOW_ASSETS_TAGS
#define LLM_TAGSET_MAX 3
#else
#define LLM_TAGSET_MAX 2
#endif

void GlobalRegisterTagDeclaration(FLLMTagDeclaration& TagDeclaration);

namespace UE::LLMPrivate
{

enum class ETagReferenceSource : uint8
{
	Scope,
	Declare,
	EnumTag,
	CustomEnumTag,
	FunctionAPI,
	ImplicitParent
};

struct FTagDataNameKey
{
	FName Name;
	ELLMTagSet TagSet;
		
	FTagDataNameKey(FName InName, ELLMTagSet InTagSet) :
		Name(InName),
		TagSet(InTagSet)
	{
	}

	friend uint32 GetTypeHash(const FTagDataNameKey& Key)
	{
		constexpr uint32 HashPrime = 101;
		return GetTypeHash(Key.Name) + HashPrime * static_cast<uint32>(Key.TagSet);
	}

	friend bool operator==(const FTagDataNameKey& A, const FTagDataNameKey& B)
	{
		return A.Name == B.Name && A.TagSet == B.TagSet;
	}

	friend bool operator!=(const FTagDataNameKey& A, const FTagDataNameKey& B)
	{
		return (A.Name != B.Name || A.TagSet != B.TagSet);
	}

	FTagDataNameKey() = delete;
};

/**
 * FTagData: Description of the properties of a Tag that can be used in LLM_SCOPE
 */
class FTagData
{
public:

	FTagData(FName InName, ELLMTagSet InTagSet, FName InDisplayName, FName InParentName, FName InStatName,
		FName InSummaryStatName, bool bInHasEnumTag, ELLMTag InEnumTag, ETagReferenceSource InReferenceSource);
	FTagData(FName InName, ELLMTagSet InTagSet, FName InDisplayName, const FTagData* InParent, FName InStatName,
		FName InSummaryStatName, bool bInHasEnumTag, ELLMTag InEnumTag, ETagReferenceSource InReferenceSource);
	~FTagData();

	bool IsParentConstructed() const;
	bool IsFinishConstructed() const;
	FName GetName() const;
	FName GetDisplayName() const;
	void GetDisplayPath(FStringBuilderBase& Result, int32 MaxLen=-1) const;
	void AppendDisplayPath(FStringBuilderBase& Result, int32 MaxLen=-1) const;
	const FTagData* GetParent() const;
	FName GetParentName() const;
	FName GetParentNameSafeBeforeFinishConstruct() const;
	FName GetStatName() const;
	FName GetSummaryStatName() const;
	ELLMTag GetEnumTag() const;
	ELLMTagSet GetTagSet() const;
	bool HasEnumTag() const;
	const FTagData* GetContainingEnumTagData() const;
	ELLMTag GetContainingEnum() const;
	ETagReferenceSource GetReferenceSource() const;
	int32 GetIndex() const;
	bool IsReportable() const;
	bool IsStatsReportable() const;
	bool IsTraceReportable() const;

	void SetParent(const FTagData* InParent);
	void SetIndex(int32 InIndex);
	void SetIsReportable(bool bInReportable);
		void SetIsTraceReportable(bool bInTraceReportable);
	void SetFinishConstructed();

	// These functions are normally invalid - these properties should be immutable - but are called for EnumTags during bootstrapping
	FTagData(ELLMTag InEnumTag);
	void SetName(FName InName);
	void SetDisplayName(FName InDisplayName);
	void SetStatName(FName InStatName);
	void SetSummaryStatName(FName InSummaryStatName);
	void SetParentName(FName InParentName);

private:
	bool IsUsedAsDisplayParent() const;

	FName Name;
	FName DisplayName;
	union
	{
		const FTagData* Parent;
		FName ParentName;
	};
	FName StatName;
	FName SummaryStatName;
	int32 Index;
	ELLMTag EnumTag;
	ETagReferenceSource ReferenceSource;
	ELLMTagSet TagSet;
	bool bIsFinishConstructed;
	bool bParentIsName;
	bool bHasEnumTag;
	bool bIsReportable;
	bool bIsTraceReportable;
};

// TagData container types that use FLLMAllocator
class FTagDataNameMap : public TMap<FTagDataNameKey, FTagData*, FDefaultSetLLMAllocator>
{
	using TMap<FTagDataNameKey, FTagData*, FDefaultSetLLMAllocator>::TMap;
};
class FConstTagDataArray : public TArray<const FTagData*, FDefaultLLMAllocator>
{
	using TArray<const FTagData*, FDefaultLLMAllocator>::TArray;
};
class FTagDataArray : public TArray<FTagData*, FDefaultLLMAllocator>
{
	using TArray<FTagData*, FDefaultLLMAllocator>::TArray;
};

class FTagFilter : public TLLMSet<FName>
{
};

} // namespace UE::LLMPrivate

// Interface for Algo::TopologicalSort for FTagDataArray
inline UE::LLMPrivate::FTagData** GetData(UE::LLMPrivate::FTagDataArray& Array)
{
	return Array.GetData();
}
inline UE::LLMPrivate::FTagDataArray::SizeType GetNum(UE::LLMPrivate::FTagDataArray& Array)
{
	return Array.Num();
}

namespace UE::LLMPrivate
{

/** Size information stored on the tracker for a tag; includes amounts aggregated from threadstates and from external api users */
struct FTrackerTagSizeData
{
	int64 Size = 0;
#if LLM_ENABLED_TRACK_PEAK_MEMORY
	int64 PeakSize = 0;
#endif
	int64 SizeInSnapshot = 0;
	int64 ExternalAmount = 0;
	bool bExternalValid = false;
	bool bExternalAddToTotal = false;

	int64 GetSize(UE::LLM::ESizeParams SizeParams) const
	{
		int64 CurrentSize = Size;

#if LLM_ENABLED_TRACK_PEAK_MEMORY
		if (EnumHasAnyFlags(SizeParams, UE::LLM::ESizeParams::ReportPeak))
		{
			CurrentSize = PeakSize;
		}
#endif
		// Note, this will also subtract the snapshotted size from PeakSize if that flag is enabled
		if (EnumHasAnyFlags(SizeParams, UE::LLM::ESizeParams::RelativeToSnapshot))
		{
			CurrentSize = FMath::Clamp<int64>(CurrentSize - SizeInSnapshot, 0, INT64_MAX); //-V569
		}

		return CurrentSize;
	};

	void CaptureSnapshot()
	{
		SizeInSnapshot = Size;
	}

	void ClearSnapshot()
	{
		SizeInSnapshot = 0;
	}
};
typedef TLLMMap<const FTagData*, FTrackerTagSizeData> FTrackerTagSizeMap;

/**
 * Size information stored on each threadstate for a tag
 * TagSizes are sorted by Index instead of by pointer in the ThreadTagSizeMap to enforce the constraint that Parents come before children
 */
struct FThreadTagSizeData
{
	const FTagData* TagData = nullptr;
	int64 Size = 0;
};
typedef TSortedMap<int32, FThreadTagSizeData, FDefaultLLMAllocator> FThreadTagSizeMap;

} // namespace UE::LLMPrivate

FName LLMGetTagUniqueName(ELLMTag Tag);

namespace UE::LLMPrivate
{

#if !PLATFORM_HAS_MULTITHREADED_PREMAIN

struct FEnableStateScopeLock
{
};

#else // !PLATFORM_HAS_MULTITHREADED_PREMAIN

struct FEnableStateScopeLock
{
	// Undefine copy/move constructor since FReadScopeLock does not support it.
	FEnableStateScopeLock() = default;
	FEnableStateScopeLock(const FEnableStateScopeLock&) = delete;
	FEnableStateScopeLock(FEnableStateScopeLock&&) = delete;

	TOptional<FReadScopeLock> Inner;
};

#endif // else !PLATFORM_HAS_MULTITHREADED_PREMAIN

/** FLLMCsvWriter: class for writing out the LLM tag sizes to a csv file every few seconds. */
class FLLMCsvWriter
{
public:
	FLLMCsvWriter();
	~FLLMCsvWriter();

	void SetTracker(ELLMTracker InTracker);
	void Clear();

	void Publish(FLLMGlobals& LLMRef, const FTrackerTagSizeMap& TagSizes,
		const FTagData* OverrideTrackedTotalTagData, const FTagData* OverrideUntaggedTagData, int64 TrackedTotal,
		UE::LLM::ESizeParams SizeParams);

	void OnPreFork();

	void Flush(bool IsOnCrash);

private:
	void Write(FStringView Text);
	static const TCHAR* GetTrackerCsvName(ELLMTracker InTracker);

	bool CreateArchive();
	bool UpdateColumns(const FTrackerTagSizeMap& TagSizes);
	void WriteHeader(const FTagData* OverrideTrackedTotalTagData, const FTagData* OverrideUntaggedTagData);
	void AddRow(FLLMGlobals& LLMRef, const FTrackerTagSizeMap& TagSizes,
		const FTagData* OverrideTrackedTotalName, const FTagData* OverrideUntaggedName, int64 TrackedTotal,
		UE::LLM::ESizeParams SizeParams);

	FConstTagDataArray Columns;
	TLLMSet<const FTagData*> ExistingColumns;
	FArchive* Archive;
	double LastWriteTime;
	int32 WriteCount;
	ELLMTracker Tracker;
	bool bRegisteredFlushDelegate;
};

/** Outputs the LLM tags and sizes to TraceLog events. */
class FLLMTraceWriter
{
public:
	FLLMTraceWriter();
	void SetTracker(ELLMTracker InTracker);
	void Clear();
	void Publish(FLLMGlobals& LLMRef, const FTrackerTagSizeMap& TagSizes,
		const FTagData* OverrideTrackedTotalName, const FTagData* OverrideUntaggedName, int64 TrackedTotal,
		UE::LLM::ESizeParams SizeParams);

private:
	static const void* GetTagId(const FTagData* TagData);
	void SendTagDeclaration(const FTagData* TagData);

	ELLMTracker Tracker;
	TLLMSet<const FTagData*> DeclaredTags;
	bool bTrackerSpecSent = false;
	bool bTagSetSpecSent = false;
};

/** FLLMCsvWriter: class for writing out LLM stats to the Csv Profiler. */
class FLLMCsvProfilerWriter
{
public:
	FLLMCsvProfilerWriter();
	void Clear();
	void SetTracker(ELLMTracker InTracker);
	void Publish(FLLMGlobals& LLMRef, const FTrackerTagSizeMap& TagSizes,
		const FTagData* OverrideTrackedTotalName, const FTagData* OverrideUntaggedName, int64 TrackedTotal,
		UE::LLM::ESizeParams SizeParams);
protected:
	void RecordTagToCsv(int32 CsvCategoryIndex, const FTagData* TagData, int64 TagSize);
#if LLM_CSV_PROFILER_WRITER_ENABLED
	ELLMTracker Tracker;
	TLLMMap<const FTagData*, FName> TagDataToCsvStatName;
#endif
};

/** Per-thread state in an LLMTracker. */
class FLLMThreadState
{
public:
	FLLMThreadState();

	void Clear();

	void PushTag(const FTagData* TagData, ELLMTagSet TagSet);
	void PopTag(ELLMTagSet TagSet);
	const FTagData* GetTopTag(ELLMTagSet TagSet);
	void TrackAllocation(const void* Ptr, int64 Size, ELLMTracker Tracker, ELLMAllocType AllocType,
		const FTagData* TagData, const FTagData* AssetTagData, const FTagData* AssetClassTagData, const FTagData* UObjectClassesTagData, bool bTrackInMemPro);
	void TrackFree(const void* Ptr, int64 Size, ELLMTracker Tracker, ELLMAllocType AllocType,
		const FTagData* TagData, const FTagData* AssetTagData, const FTagData* AssetClassTagData, const FTagData* UObjectClassesTagData, bool bTrackInMemPro);
	void TrackMemory(int64 Amount, ELLMTracker Tracker, ELLMAllocType AllocType,
		const FTagData* TagData);
	void TrackMoved(const void* Dest, const void* Source, int64 Size, ELLMTracker Tracker, const FTagData* TagData);
	void IncrTag(const FTagData* Tag, int64 Amount);

	void PropagateChildSizesToParents();
	void OnTagsResorted(FTagDataArray& OldTagDatas);
	void LockTags(bool bLock);
	void FetchAndClearTagSizes(FTrackerTagSizeMap& TagSizes, int64* InAllocTypeAmounts, bool bTrimAllocations);

	void ClearAllocTypeAmounts();

	// AllocationsLock must be held around read/write of Allocations and AllocTypeAmounts, because these are read/write
	// from the Update thread. All other data on FLLMThreadState are accessed only from the thread that owns the
	// FLLMThreadState and do not require a lock.
	// AllocationsLock is also used to guarantee our contract provided to FLLMTracker::LockAllThreadTags: We must not
	// dereference any FTagData* held by the FLLMThreadState unless we have entered AllocationsLock.
	FConstTagDataArray TagStack[static_cast<int32>(ELLMTagSet::Max)];
	FThreadTagSizeMap Allocations;
	FCriticalSection AllocationsLock;

	int8 PausedCounter[(int32)ELLMAllocType::Count];
	int64 AllocTypeAmounts[(int32)ELLMAllocType::Count];
};

/** The main LLM implementation class. It owns the thread state objects. */
class FLLMTracker
{
public:

	FLLMTracker(FLLMGlobals& InLLM);
	~FLLMTracker();

	void Initialize(ELLMTracker InTracker, FLLMAllocator* InAllocator);

	void PushTag(ELLMTag EnumTag, ELLMTagSet TagSet);
	void PushTag(FName Tag, bool bInIsStatTag, ELLMTagSet TagSet);
	void PushTag(const FTagData* TagData, ELLMTagSet TagSet);
	void PopTag(ELLMTagSet TagSet);
	void TrackAllocation(const void* Ptr, int64 Size, FName DefaultTag, ELLMAllocType AllocType, bool bTrackInMemPro);
	void TrackAllocation(const void* Ptr, int64 Size, ELLMTag DefaultTag, ELLMAllocType AllocType, bool bTrackInMemPro);
	void TrackFree(const void* Ptr, ELLMAllocType AllocType, bool bTrackInMemPro);
	void TrackMemoryOfActiveTag(int64 Amount, FName DefaultTag, ELLMAllocType AllocType);
	void TrackMemoryOfActiveTag(int64 Amount, ELLMTag DefaultTag, ELLMAllocType AllocType);
	void OnAllocMoved(const void* Dest, const void* Source, ELLMAllocType AllocType);

	void TrackMemory(ELLMTag EnumTag, int64 Amount, ELLMAllocType AllocType);
	void TrackMemory(FName TagName, ELLMTagSet TagSet, int64 Amount, ELLMAllocType AllocType);
	void TrackMemory(const FTagData* TagData, int64 Amount, ELLMAllocType AllocType);

	// This will pause/unpause tracking, and also manually increment a given tag
	void PauseAndTrackMemory(FName TagName, ELLMTagSet TagSet, bool bInIsStatTag, int64 Amount, ELLMAllocType AllocType);
	void PauseAndTrackMemory(ELLMTag EnumTag, int64 Amount, ELLMAllocType AllocType);
	void PauseAndTrackMemory(const FTagData* TagData, int64 Amount, ELLMAllocType AllocType);
	void Pause(ELLMAllocType AllocType);
	void Unpause(ELLMAllocType AllocType);
	bool IsPaused(ELLMAllocType AllocType);

	void Clear();

	// Dump the allocation count and size for each tag, along with the proportion that is private/shared/unreferenced
	// on linux machines. This will dump to a CSV in the project Saved/LLM directory with a separate file for each
	// tracker and forked child. Integers will be appended to the filename to prevent overwrites. Returns false
	// if the memory information can't be retrieved (likely because it's not on a supported platform)
	bool DumpForkedAllocationInfo();

	// Dump the list of all registered LLM tags and their properties to a CSV file, in the LLM's profiling directory
	// (Saved/Profiling/LLM/); see UE::LLM::GetLLMProfilingDir().
	bool DumpTags();

	void PublishStats(UE::LLM::ESizeParams SizeParam);
	void PublishCsv(UE::LLM::ESizeParams SizeParam);
	void PublishTrace(UE::LLM::ESizeParams SizeParam);
	void PublishCsvProfiler(UE::LLM::ESizeParams SizeParam);

	void OnPreFork();

	struct FLowLevelAllocInfo
	{
	public:
		FLowLevelAllocInfo();

		static int32 GetIndexFromTagSet(ELLMTagSet InTagSet);

		void SetTag(const FTagData* InTag, FLLMGlobals& InLLMRef
#if LLM_ALLOW_ASSETS_TAGS || LLM_ALLOW_UOBJECTCLASSES_TAGS
			, ELLMTagSet InTagSet = ELLMTagSet::None
#endif
		);

		const FTagData* GetTag(FLLMGlobals& InLLMRef
#if LLM_ALLOW_ASSETS_TAGS || LLM_ALLOW_UOBJECTCLASSES_TAGS
			, ELLMTagSet InTagSet = ELLMTagSet::None
#endif
		) const;

#if LLM_ENABLED_FULL_TAGS
		int32 GetCompressedTag(ELLMTagSet InTagSet = ELLMTagSet::None);
		void SetCompressedTag(int32 InTag, ELLMTagSet InTagSet = ELLMTagSet::None);
#else
		ELLMTag GetCompressedTag();
		void SetCompressedTag(ELLMTag InTag);
#endif

	private:
#if LLM_ENABLED_FULL_TAGS
		// Even with arbitrary tags we are still partially compressed - the allocation records the tag's index
		// (4 bytes) rather than the full tag pointer (8 bytes) or the tag's name (12 bytes).
#if !LLM_ALLOW_ASSETS_TAGS && !LLM_ALLOW_UOBJECTCLASSES_TAGS
		int32 Tag = 0;
#else
		int32 Tag[LLM_TAGSET_MAX];

		static_assert(LLM_TAGSET_MAX <= 3,
			"Incrementing the maximum amount of TagSet enums that can be defined at the same time adds 4 bytes of LLM overhead memory FOR EVERY ACTIVE ALLOCATION (e.g. 10 million * 4 == 40 million bytes). "
			"Do not add them without measuring the cost of the overhead in the cook and runtime of large projects.");
#endif // LLM_ALLOW_ASSETS_TAGS
#else
		ELLMTag Tag = ELLMTag::Untagged;
#endif
		static const int32 InvalidCompressedTagValue = -1;
	};

	typedef LLMMap<PointerKey, uint32, FLowLevelAllocInfo, LLMNumAllocsType> FLLMAllocMap;  // pointer, size, info, Capacity SizeType

	void SetTotalTags(const FTagData* InOverrideUntaggedTagData, const FTagData* InOverrideTrackedTotalTagData);
	void Update();
	void UpdateThreads();
	void OnTagsResorted(FTagDataArray& OldTagDatas);
	void LockAllThreadTags(bool bLock);

	void CaptureTagSnapshot();
	void ClearTagSnapshot();

	int64 GetTagAmount(const FTagData* TagData, UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default) const;
	void SetTagAmountExternal(const FTagData* TagData, int64 Amount, bool bAddToTotal);
	void SetTagAmountInUpdate(const FTagData* TagData, int64 Amount, bool bAddToTotal);
	const FTagData* GetActiveTagData(ELLMTagSet TagSet = ELLMTagSet::None);
	TArray<const FTagData*> GetTagDatas(ELLMTagSet TagSet = ELLMTagSet::None);

	void GetTagsNamesWithAmount(TMap<FName, uint64>& OutTagsNamesWithAmount, ELLMTagSet TagSet = ELLMTagSet::None);
	void GetTagsNamesWithAmountFiltered(TMap<FName, uint64>& OutTagsNamesWithAmount, ELLMTagSet TagSet, TArray<FLLMTagSetAllocationFilter>& Filters);

	bool FindTagsForPtr(void* InPtr, TArray<const FTagData*, TInlineAllocator<static_cast<int32>(ELLMTagSet::Max)>>& OutTags) const;

	int64 GetAllocTypeAmount(ELLMAllocType AllocType);

	int64 GetTrackedTotal(UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default) const
	{
		if (EnumHasAnyFlags(SizeParams, UE::LLM::ESizeParams::RelativeToSnapshot))
		{
			return FMath::Clamp<int64>(TrackedTotal - TrackedTotalInSnapshot, 0, INT64_MAX); //-V569
		}
		return TrackedTotal;
	}

protected:
	FLLMThreadState* GetOrCreateState();
	FLLMThreadState* GetState();
	void TrackAllocation(const void* Ptr, int64 Size, const FTagData* ActiveTagData, ELLMAllocType AllocType, FLLMThreadState* State, bool bTrackInMemPro);
	void TrackMemoryOfActiveTag(int64 Amount, const FTagData* TagData, ELLMAllocType AllocType, FLLMThreadState* State);

	FLLMGlobals& LLMRef;

	ELLMTracker Tracker;

	uint32 TlsSlot;

	TArray<FLLMThreadState*, FDefaultLLMAllocator> ThreadStates;

	FCriticalSection PendingThreadStatesGuard;
	TArray<FLLMThreadState*, FDefaultLLMAllocator> PendingThreadStates;
	/**
	 * Backup map from thread to threadstate. The primary lookup method is FPlatformTLS, but that is unavailable
	 * during thread termination on some platforms. When unavailable, we use this TMap (under PendingThreadStatesGuard
	 * critical section) to find the state.
	 */
	TMap<uint32, FLLMThreadState*, FDefaultSetLLMAllocator> ThreadIdToThreadState;

	/** Sum of memory from all tracked tags. Duplicated in separate storage to make it instantly available at any time of frame without waiting for accumulation from threads during update.
		GCC_ALIGN is required because it is modified in FPlatformAtomics::InterlockedAdd, which requires aligned values. */
	int64 TrackedTotal GCC_ALIGN(8);

	// The total tracked memory when the snapshot was taken
	int64 TrackedTotalInSnapshot;

#if !UE_ONLY_USE_PLATFORM_TRACKER
	FLLMAllocMap AllocationMap;
#endif

	FTrackerTagSizeMap TagSizes;

	const FTagData* OverrideUntaggedTagData;
	const FTagData* OverrideTrackedTotalTagData;

	FLLMCsvWriter CsvWriter;
	FLLMTraceWriter TraceWriter;
	FLLMCsvProfilerWriter CsvProfilerWriter;

	double LastTrimTime;

	int64 AllocTypeAmounts[(int32)ELLMAllocType::Count];
};

/**
 * The singleton implementation LLM class. It contains multiple FLLMTrackers, and contains storage for data shared
 * between trackers, such as FTagDatas.
 */
class FLLMGlobals : public FLowLevelMemTracker
{
public:
	// Functions Forwarded to from FLowLevelMemTracker
	void ProcessCommandLineInner(const TCHAR* CmdLine);
	uint64 GetTotalTrackedMemoryInner(ELLMTracker Tracker);
	void OnLowLevelAllocInner(ELLMTracker Tracker, const void* Ptr, uint64 Size, ELLMTag DefaultTag = ELLMTag::Untagged,
		ELLMAllocType AllocType = ELLMAllocType::None, bool bTrackInMemPro = true);
	void OnLowLevelAllocInner(ELLMTracker Tracker, const void* Ptr, uint64 Size, FName DefaultTag,
		ELLMAllocType AllocType = ELLMAllocType::None, bool bTrackInMemPro = true);
	void OnLowLevelFreeInner(ELLMTracker Tracker, const void* Ptr,
		ELLMAllocType AllocType = ELLMAllocType::None, bool bTrackInMemPro = true);
	void OnLowLevelChangeInMemoryUseInner(ELLMTracker Tracker, int64 DeltaMemory, ELLMTag DefaultTag = ELLMTag::Untagged, ELLMAllocType AllocType = ELLMAllocType::None);
	void OnLowLevelChangeInMemoryUseInner(ELLMTracker Tracker, int64 DeltaMemory, FName DefaultTag, ELLMAllocType AllocType = ELLMAllocType::None);
	void OnLowLevelAllocMovedInner(ELLMTracker Tracker, const void* Dest, const void* Source,
		ELLMAllocType AllocType = ELLMAllocType::None);
	void UpdateStatsPerFrameInner(const TCHAR* LogName = nullptr);
	void TickInner();
	void SetProgramSizeInner(uint64 InProgramSize);
	bool ExecInner(const TCHAR* Cmd, FOutputDevice& Ar);
	bool IsTagSetActiveInner(ELLMTagSet Set);
	bool ShouldReduceThreadsInner();
	const FTagData* GetActiveTagDataInner(ELLMTracker Tracker, ELLMTagSet TagSet = ELLMTagSet::None);
	void RegisterPlatformTagInner(int32 Tag, const TCHAR* Name, FName StatName, FName SummaryStatName, int32 ParentTag = -1);
	void RegisterProjectTagInner(int32 Tag, const TCHAR* Name, FName StatName, FName SummaryStatName, int32 ParentTag = -1);
	TArray<const FTagData*> GetTrackedTagsInner(ELLMTagSet TagSet = ELLMTagSet::None);
	TArray<const FTagData*> GetTrackedTagsInner(ELLMTracker Tracker, ELLMTagSet TagSet = ELLMTagSet::None);
	void GetTrackedTagsNamesWithAmountInner(TMap<FName, uint64>& TagsNamesWithAmount, ELLMTracker Tracker, ELLMTagSet TagSet);
	void GetTrackedTagsNamesWithAmountFilteredInner(TMap<FName, uint64>& TagsNamesWithAmount, ELLMTracker Tracker, ELLMTagSet TagSet, TArray<FLLMTagSetAllocationFilter>& Filters);
	bool FindTagByNameInner(const TCHAR* Name, uint64& OutTag, ELLMTagSet InTagSet = ELLMTagSet::None) const;
	FName FindTagDisplayNameInner(uint64 Tag) const;
	FName FindPtrDisplayNameInner(void* Ptr) const;
	FName GetTagDisplayNameInner(const FTagData* TagData) const;
	FString GetTagDisplayPathNameInner(const FTagData* TagData) const;
	void GetTagDisplayPathNameInner(const FTagData* TagData,
		FStringBuilderBase& OutPathName, int32 MaxLen = -1) const;
	FName GetTagUniqueNameInner(const FTagData* TagData) const;
	const FTagData* GetTagParentInner(const FTagData* TagData) const;
	bool GetTagIsEnumTagInner(const FTagData* TagData) const;
	ELLMTag GetTagClosestEnumTagInner(const FTagData* TagData) const;
	int64 GetTagAmountForTrackerInner(ELLMTracker Tracker, ELLMTag Tag, UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default);
	int64 GetTagAmountForTrackerInner(ELLMTracker Tracker, const FTagData* TagData, UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default);
	int64 GetTagAmountForTrackerInner(ELLMTracker Tracker, FName Tag, ELLMTagSet TagSet, UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default);
	void SetTagAmountForTrackerInner(ELLMTracker Tracker, ELLMTag Tag, int64 Amount, bool bAddToTotal);
	void SetTagAmountForTrackerInner(ELLMTracker Tracker, FName Tag, ELLMTagSet TagSet, int64 Amount, bool bAddToTotal);
	uint64 DumpTagInner(ELLMTracker Tracker, const char* FileName, int LineNumber);
	void PublishDataSingleFrameInner();
	void DumpToLogInner(EDumpFormat DumpFormat = EDumpFormat::PlainText, FOutputDevice* OutputDevice = nullptr, UE::LLM::ESizeParams SizeParams = UE::LLM::ESizeParams::Default, ELLMTagSet TagSet = ELLMTagSet::None);
	void OnPreForkInner();
	bool IsInitializedInner() const;
	bool IsConfiguredInner() const;
	void BootstrapInitializeInner();
	void FinishInitializeInner();

	// Functions for use by types within LLMPrivate
	static FLLMGlobals& GetInner();

private:
	FLLMGlobals();
	~FLLMGlobals();

	bool IsBootstrapping() const;

	/** Free all memory. This will put the tracker into a permanently disabled state. */
	void Clear();
	void InitializeProgramSize();

	class FLLMTracker* GetTracker(ELLMTracker Tracker);
	const class FLLMTracker* GetTracker(ELLMTracker Tracker) const;

	void TickInnerNoLock();
	void UpdateTags();
	void SortTags(FTagDataArray*& OutOldTagDatas);
	void PublishDataPerFrame(const TCHAR* LogName);

	void RegisterCustomTag(int32 Tag, ELLMTagSet TagSet, const TCHAR* Name, FName StatName, FName SummaryStatName, int32 ParentTag = -1);
	/**
	* Called during C++ global static initialization when GMalloc is available (and hence FNames are unavailable)
	* Creates the subset of tags necessary to record allocations during GMalloc and FName construction
	*/
	void BootstrapTagDatas();
	void InitializeTagDatas_SetLLMTagNames();
	void InitializeTagDatas_FinishRegister();
	void InitializeTagDatas();
	void ClearTagDatas();
	void RegisterTagDeclaration(FLLMTagDeclaration& TagDeclaration);
	FTagData& RegisterTagData(FName Name, FName DisplayName, FName ParentName, FName StatName, FName SummaryStatName, bool bHasEnumTag, ELLMTag EnumTag, bool bIsStatTag, ETagReferenceSource ReferenceSource, ELLMTagSet TagSet = ELLMTagSet::None);
	/** Construct if not yet done the data on the given FTagData that relies on the presence of other TagDatas */
	void FinishConstruct(FTagData* TagData, ETagReferenceSource ReferenceSource);
	void ReportDuplicateTagName(FTagData* TagData, ETagReferenceSource ReferenceSource);

	const FTagData* FindOrAddTagData(ELLMTag EnumTag, ETagReferenceSource ReferenceSource = ETagReferenceSource::FunctionAPI);
	const FTagData* FindOrAddTagData(FName Name, ELLMTagSet TagSet, bool bIsStatData = false, ETagReferenceSource ReferenceSource = ETagReferenceSource::FunctionAPI);
	const FTagData* FindOrAddTagData(FName Name, ELLMTagSet TagSet, FName StatName, ETagReferenceSource ReferenceSource = ETagReferenceSource::FunctionAPI);
	const FTagData* FindTagData(ELLMTag EnumTag, ETagReferenceSource ReferenceSource = ETagReferenceSource::FunctionAPI);
	const FTagData* FindTagData(FName Name, ELLMTagSet TagSet, ETagReferenceSource ReferenceSource = ETagReferenceSource::FunctionAPI);

	friend class ::FLLMPauseScope;
	friend class ::FLLMScope;
	friend class ::FLLMScopeDynamic;
	friend class ::FLLMScopeFromPtr;
	friend class ::FLowLevelMemTracker;
	friend class UE::LLMPrivate::FLLMCsvWriter;
	friend class UE::LLMPrivate::FLLMTracker;
	friend class UE::LLMPrivate::FLLMThreadState;
	friend class UE::LLMPrivate::FLLMTraceWriter;
	friend class UE::LLMPrivate::FLLMCsvProfilerWriter;
	friend void ::GlobalRegisterTagDeclaration(FLLMTagDeclaration& TagDeclaration);

private:
	FLLMAllocator Allocator;
	/** All TagDatas that have been constructed, in an array sorted by TagData->GetIndex() */
	FTagDataArray* TagDatas;
	/** Map from TagData->GetName() to TagData for all names, used to handle LLM_SCOPE with FName */
	FTagDataNameMap* TagDataNameMap;
	/** Array to Map from ELLMTag to the TagData for that tag, used to handle LLM_SCOPE with ELLMTag */
	FTagData** TagDataEnumMap;

	UE::LLMPrivate::FTagFilter* TraceTagFilter;

	FLLMTracker* Trackers[static_cast<int32>(ELLMTracker::Max)];

	mutable UE::FPlatformSharedMutex TagDataMutex;
	UE::FPlatformRecursiveMutex UpdateMutex;
	UE::FPlatformRecursiveMutex BootstrapMutex;

	uint64 ProgramSize;
	int64 MemoryUsageCurrentOverhead;
	int64 MemoryUsagePlatformTotalUntracked;

	bool ActiveSets[(int32)ELLMTagSet::Max];

	bool bFirstTimeUpdating;
	bool bCanEnable;
	bool bCsvWriterEnabled;
	bool bTraceWriterEnabled;
	bool bInitializedTracking;
	bool bIsBootstrapping;
	bool bBeganInitializedTracking = false;
	bool bFullyInitialized;
	std::atomic<bool> bConfigurationComplete;
	bool bTagAdded;
	bool bAutoPublish;
	bool bPublishSingleFrame;
	bool bCapturedSizeSnapshot;
};

} // namespace UE::LLMPrivate


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////


inline UE::LLMPrivate::FLLMGlobals* FLowLevelMemTracker::GetGlobals()
{
	return static_cast<UE::LLMPrivate::FLLMGlobals*>(this);
}

inline const UE::LLMPrivate::FLLMGlobals* FLowLevelMemTracker::GetGlobals() const
{
	return static_cast<const UE::LLMPrivate::FLLMGlobals*>(this);
}

namespace UE::LLMPrivate
{

inline bool FLLMGlobals::IsInitializedInner() const
{
	return bFullyInitialized;
}

inline bool FLLMGlobals::IsConfiguredInner() const
{
	return bConfigurationComplete;
}

inline bool FLLMGlobals::IsBootstrapping() const
{
	return bIsBootstrapping;
}

inline FLLMGlobals& FLLMGlobals::GetInner()
{
	return *FLowLevelMemTracker::Get().GetGlobals();
}

} // namespace UE::LLMPrivate

#endif		// #if ENABLE_LOW_LEVEL_MEM_TRACKER
