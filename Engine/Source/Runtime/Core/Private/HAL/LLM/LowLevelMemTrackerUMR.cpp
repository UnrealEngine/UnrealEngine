// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "HAL/LowLevelMemTrackerUMR.h"

#include "HAL/IConsoleManager.h"
#include "HAL/LLM/LLMPrivate.h"
#include "Misc/Fnv.h"

DEFINE_LOG_CATEGORY(LogPlatformLLM_UMR);

#if defined(LLM_UMR_ENABLED)

#if LLM_UMR_MEMORY_CHECKS_ENABLED
static int32 MaxMemoryTrackingDepth = 20;
static FAutoConsoleVariableRef CVarMemoryTrackingDepthLimit(
	TEXT("LLM.UMR.MaxMemoryTrackingDepth"),
	MaxMemoryTrackingDepth,
	TEXT("Depth to stop memory tracking recursion. Prevents infinite recursion. Logs when depth exceeded. Smaller number = smaller stack depth allowed."),
	ECVF_Default);
#endif //LLM_UMR_MEMORY_CHECKS_ENABLED

namespace UE::LLM::UMR
{
	// Used to prevent report recursion due to allocation function detour chaining
	thread_local int ThreadAllocationReferenceCount = 0;

	// Tracking bypass state
	thread_local bool bThreadTrackingBypassed = false;


	// Check for memory tracking recursion
	thread_local int32 ThreadMemoryTrackingAllocRefCount = 0;
	thread_local int32 ThreadMemoryTrackingFreeRefCount = 0;

#if LLM_UMR_MEMORY_CHECKS_ENABLED
	std::atomic<uint32> MemoryTrackingDepthExceededCount = 0;

	// Checks for memory pointer tracking repetition & alloc/free bookending
	// Uses a fixed array to avoid additional memory allocation. If exceeded this is logged.
	static constexpr int32 ThreadMemTrackingBufferSize = 4096;
	thread_local void* ThreadMemTrackingList[ThreadMemTrackingBufferSize];
	thread_local int32 ThreadMemTrackingListCount = 0;

	template<uint32 ArraySize>
	struct FDeferredErrorMsgPtrPool
	{
		struct FPoolData
		{
			const void* Ptr;
			uint32 ThreadId;
		};

		FPoolData PoolData[ArraySize];
		uint32 Index = 0;
		FCriticalSection CriticalSectionLock;

		FDeferredErrorMsgPtrPool()
		{
			FScopeLock Lock(&CriticalSectionLock);
			UnsafeClear();
		}

		void AddToArray(const void* InPtr, const uint32 InThreadId)
		{
			FScopeLock Lock(&CriticalSectionLock);
			if (Index < ArraySize)
			{
				FPoolData& PoolDataRef = PoolData[Index];
				PoolDataRef.Ptr = InPtr;
				PoolDataRef.ThreadId = InThreadId;
				++Index;
			}
		}

		const void PrintReport()
		{
			FScopeLock Lock(&CriticalSectionLock);
			const bool bHasEntries = Index > 0;
			if (bHasEntries)
			{
				UE_LOGF(LogPlatformLLM_UMR, Log, UTF8TEXT("Memory tracking repetition found (count %u). Potential double LLM tracking of addresses:"), Index);

				const bool bIsFull = Index == ArraySize;
				if (bIsFull)
				{
					UE_LOGF(LogPlatformLLM_UMR, Log, UTF8TEXT("\tRepetition buffer full! Consider increasing via ArraySize or altering tick rate via -CookLLMUMRPeriod."));
				}

				for (uint32 EntryIndex = 0; EntryIndex < Index; ++EntryIndex)
				{
					const FPoolData& PoolDataRef = PoolData[EntryIndex];
					UE_LOGF(LogPlatformLLM_UMR, Log, UTF8TEXT("\t%p (Thread Id %u)"), PoolDataRef.Ptr, PoolDataRef.ThreadId);
				}

				UnsafeClear();
			}
		}

		const void UnsafeClear()
		{
			FMemory::Memset(PoolData, 0, sizeof(FPoolData) * ArraySize);
			Index = 0;
		}
	};

	struct FDeferredErrorMessages
	{
		std::atomic<uint32> TrackingRepetitionBufferExceeded = 0;
		FDeferredErrorMsgPtrPool<1024> MemoryTrackRepetitionPtr;
	};

	static FDeferredErrorMessages DeferredErrorMessages;
#endif // LLM_UMR_MEMORY_CHECKS_ENABLED

	bool IsUMREnabled()
	{
		return FLowLevelMemTracker::IsEnabled() && UE::LLMPrivate::FLLMGlobals::GetUntrackedMemoryFilterSizeInBytes() > 0ull;
	}

	void BypassTrackingOnThread(const bool bInBypassEnable)
	{
		bThreadTrackingBypassed = bInBypassEnable;
	}

	bool IsBypassTrackingEnabledOnThread()
	{
		return bThreadTrackingBypassed;
	}

	void IncrementKnownAllocation()
	{
		++ThreadAllocationReferenceCount;
	}

	void DecrementKnownAllocation()
	{
		--ThreadAllocationReferenceCount;
	}

	static inline const bool IsAtMemoryTrackingAllocDepthLimit()
	{
#if LLM_UMR_MEMORY_CHECKS_ENABLED
		// Single depth level allowed
		if (ThreadMemoryTrackingAllocRefCount == 1)
		{
			return true;
		}

		// Report if over the recursion depth limit
		if (ThreadMemoryTrackingAllocRefCount >= MaxMemoryTrackingDepth)
		{
			MemoryTrackingDepthExceededCount.fetch_add(1);
		}

		return false;
#else  //LLM_UMR_MEMORY_CHECKS_ENABLED
		return ThreadMemoryTrackingAllocRefCount == 1;
#endif //LLM_UMR_MEMORY_CHECKS_ENABLED
	}

#if LLM_UMR_MEMORY_CHECKS_ENABLED
	static inline const void CheckForTrackingRepetition(void* InPtr)
	{
		if (InPtr == nullptr)
		{
			return;
		}

		// Report if already added
		for (int32 index = 0; index < ThreadMemTrackingBufferSize; ++index)
		{
			if (ThreadMemTrackingList[index] == InPtr)
			{
				const uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();
				DeferredErrorMessages.MemoryTrackRepetitionPtr.AddToArray(InPtr, CurrentThreadId);
				return;
			}
		}

		if (ThreadMemTrackingListCount + 1 > ThreadMemTrackingBufferSize)
		{
			DeferredErrorMessages.TrackingRepetitionBufferExceeded.fetch_add(1);
			return;
		}
		
		// Find a slot and add
		for (int32 index = 0; index < ThreadMemTrackingBufferSize; ++index)
		{
			if (ThreadMemTrackingList[index] == nullptr)
			{
				ThreadMemTrackingList[index] = InPtr;
				++ThreadMemTrackingListCount;
				return;
			}
		}
	}

	static inline const void RemoveRepetitionTracking(const void* InPtr)
	{
		if (InPtr == nullptr)
		{
			return;
		}

		for (int32 index = 0; index < ThreadMemTrackingBufferSize; ++index)
		{
			if (ThreadMemTrackingList[index] == InPtr)
			{
				ThreadMemTrackingList[index] = nullptr;
				--ThreadMemTrackingListCount;
				return;
			}
		}
	}

	void FlushErrorReports()
	{
		// Bypass to avoid potential report/tracking deadlock
		LLM_UMR_SCOPED_SUPPRESS_REPORT();
		LLM_UMR_SCOPED_SUPPRESS_TRACKING();

		const uint32 CurrentMemoryTrackingDepthExceededCount = MemoryTrackingDepthExceededCount.exchange(0);
		if (CurrentMemoryTrackingDepthExceededCount > 0)
		{
			UE_LOGF(LogPlatformLLM_UMR, Log, UTF8TEXT("Prevented potential infinite recursion. Exceeded memory tracking depth limit (%d) %u times."),
				MaxMemoryTrackingDepth, CurrentMemoryTrackingDepthExceededCount);
		}

		DeferredErrorMessages.MemoryTrackRepetitionPtr.PrintReport();

		const uint32 CurrentTrackingRepetitionBufferExceeded = DeferredErrorMessages.TrackingRepetitionBufferExceeded.exchange(0);
		if (CurrentTrackingRepetitionBufferExceeded > 0)
		{
			UE_LOGF(LogPlatformLLM_UMR, Log,
				UTF8TEXT("Memory tracking repetition check buffer (%d) exceeded by %d. Some tracking lost! Consider increasing ThreadMemTrackingBufferSize or altering tick rate via -CookLLMUMRPeriod."),
				ThreadMemTrackingBufferSize, CurrentTrackingRepetitionBufferExceeded);
		}
	}
#endif //LLM_UMR_MEMORY_CHECKS_ENABLED


	struct FTraceInstanceTracker
	{
		uint64 TotalMemory = 0ull;
		uint32 Count = 0;
	};

	static FCriticalSection ReportCriticalSectionLock;

	static uint32 UnscopedTotalCount = 0;
	static uint64 UnscopedTotalMemInBytes = 0ull;
	static TMap<uint32, FTraceInstanceTracker> TraceInstances;

	static constexpr uint32 MaxCallStackDepth = 64;
	static uint64 FullCallStack[MaxCallStackDepth];

	// Reports memory allocations that are LLM tag unscoped.
	static void ReportUnscopedAllocation(const uint64 InSizeInBytes)
	{
		if (InSizeInBytes >= UE::LLMPrivate::FLLMGlobals::GetUntrackedMemoryFilterSizeInBytes())
		{
			FLowLevelMemTracker& Tracker = FLowLevelMemTracker::Get();
			if (Tracker.IsInitialized())
			{
				const ::UE::LLMPrivate::FTagData* PlatformTagData = Tracker.GetActiveTagData(ELLMTracker::Platform);
				const ::UE::LLMPrivate::FTagData* DefaultTagData = Tracker.GetActiveTagData(ELLMTracker::Default);

				if (PlatformTagData == nullptr && DefaultTagData == nullptr)
				{
					FScopeLock Lock(&ReportCriticalSectionLock);

					FMemory::Memzero(FullCallStack, sizeof(uint64) * MaxCallStackDepth);

					const uint32 TotalStackDepth = FPlatformStackWalk::CaptureStackBackTrace(&FullCallStack[0], MaxCallStackDepth);

					const uint32 Hash = FFnv::MemFnv32(&FullCallStack, sizeof(uint64) * TotalStackDepth);
					FTraceInstanceTracker& TraceInstanceTracker = TraceInstances.FindOrAdd(Hash);
					TraceInstanceTracker.Count++;
					TraceInstanceTracker.TotalMemory += InSizeInBytes;

					++UnscopedTotalCount;
					UnscopedTotalMemInBytes += InSizeInBytes;

					const uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();
					const bool bAlreadyAdded = TraceInstanceTracker.Count > 1;

					if (!bAlreadyAdded)
					{
						constexpr SIZE_T StackBufferSize = 65536;
						static ANSICHAR StackTraceBuffer[StackBufferSize];
						FMemory::Memzero(StackTraceBuffer, sizeof(ANSICHAR) * StackBufferSize);

						uint32 CurrentDepth = 0;
						while (CurrentDepth < TotalStackDepth)
						{
							FPlatformStackWalk::ProgramCounterToHumanReadableString(CurrentDepth, FullCallStack[CurrentDepth],
								&StackTraceBuffer[0], StackBufferSize, reinterpret_cast<FGenericCrashContext*>(0));
							FCStringAnsi::StrncatTruncateDest(StackTraceBuffer, StackBufferSize, LINE_TERMINATOR_ANSI);
							++CurrentDepth;
						}

						UE_LOGF(LogPlatformLLM_UMR, Log,
							UTF8TEXT("LLM UMR #%u: (Initial) Hash %u, Count 1, Thread ID %u, Size %llu bytes, (Total %llu bytes). \nCallstack: %s"),
							UnscopedTotalCount, Hash, CurrentThreadId, InSizeInBytes, UnscopedTotalMemInBytes, StackTraceBuffer);
					}
					else
					{
						// Dont write the full callstack but list duplicates.
						UE_LOGF(LogPlatformLLM_UMR, Log,
							UTF8TEXT("LLM UMR #%u: (Duplicate) Hash %u, Count %u, Thread ID %u, Size %llu bytes, Instance Total %llu bytes, (Total %llu bytes)"),
							UnscopedTotalCount, Hash, TraceInstanceTracker.Count, CurrentThreadId, InSizeInBytes, TraceInstanceTracker.TotalMemory, UnscopedTotalMemInBytes);
					}
				}
			}
		}
	}

	FLLMScopedUMRAlloc::FLLMScopedUMRAlloc(const uint64 InSize)
		: Size(InSize), bEnabled(IsUMREnabled())
	{
		if (!bEnabled)
		{
			return;
		}

		const bool bIsOutside = ThreadAllocationReferenceCount++ == 0;
		if (bIsOutside)
		{
			UE::LLM::UMR::FLLMScopedUMRTrackingBypassPreserve LLM_UMR_SCOPE_NAME();
			ReportUnscopedAllocation(InSize);
		}
	}

	FLLMScopedUMRAlloc::~FLLMScopedUMRAlloc()
	{
		if (!bEnabled)
		{
			return;
		}

		--ThreadAllocationReferenceCount;
	};

	void FLLMScopedUMRAlloc::TrackLLM(const uint64 InSize, void* InMemPtr)
	{
		if (!IsUMREnabled() || bThreadTrackingBypassed || InMemPtr == nullptr)
		{
			return;
		}

		++ThreadMemoryTrackingAllocRefCount;
		if (IsAtMemoryTrackingAllocDepthLimit())
		{
#if LLM_UMR_MEMORY_CHECKS_ENABLED
			CheckForTrackingRepetition(InMemPtr);
#endif // LLM_UMR_MEMORY_CHECKS_ENABLED

			LLM(
				FLowLevelMemTracker & LLMRef = FLowLevelMemTracker::Get();
				LLMRef.OnLowLevelAlloc(ELLMTracker::Default, InMemPtr, InSize, ELLMTag::Untagged, ELLMAllocType::FMalloc);
				LLMRef.OnLowLevelAlloc(ELLMTracker::Platform, InMemPtr, InSize);
			)
		}

		--ThreadMemoryTrackingAllocRefCount;
	}

	void FLLMScopedUMRAlloc::UntrackLLM(const void* InMemPtr)
	{
		if (!IsUMREnabled() || bThreadTrackingBypassed || InMemPtr == nullptr)
			return;

		++ThreadMemoryTrackingFreeRefCount;
		if (ThreadMemoryTrackingFreeRefCount == 1) // Single depth limit allowed
		{
			LLM(
				FLowLevelMemTracker & LLMRef = FLowLevelMemTracker::Get();
				LLMRef.OnLowLevelFree(ELLMTracker::Default, InMemPtr, ELLMAllocType::FMalloc);
				LLMRef.OnLowLevelFree(ELLMTracker::Platform, InMemPtr);
			)

#if LLM_UMR_MEMORY_CHECKS_ENABLED
			RemoveRepetitionTracking(InMemPtr);
#endif // LLM_UMR_MEMORY_CHECKS_ENABLED
		}

		--ThreadMemoryTrackingFreeRefCount;
	}

	FLLMScopedUMRAllocIgnore::FLLMScopedUMRAllocIgnore()
	{
		++ThreadAllocationReferenceCount;
	}

	FLLMScopedUMRAllocIgnore::~FLLMScopedUMRAllocIgnore()
	{
		--ThreadAllocationReferenceCount;
	}
};

#endif // LLM_UMR_ENABLED

