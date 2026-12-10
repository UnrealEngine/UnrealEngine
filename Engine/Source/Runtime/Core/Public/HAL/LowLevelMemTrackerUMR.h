// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/LowLevelMemTracker.h"
#include "Logging/LogCategory.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlatformLLM_UMR, Log, All);

/** 
* LowLevelMemTrackerUMR: Enables Untracked Memory Reporting (UMR) in LLM (Low Level Memory Tracker) enabled builds.
* Hooks into operating system level allocation calls to catch missing (untracked) LLM scope tag coverage.
* Useful for finding accidental non-compliant code and missing memory usage coverage.
* Reports untracked memory allocation callstacks to log (unless ignored). Automatically tracks all memory calls (unless bypassed) into LLM/Insights.
* NOTE: UMR does not support AutoRTFM. This is due to not handling / differentiating between open and closed calls.
*/
#ifndef LLM_UMR_ENABLE
	#define LLM_UMR_ENABLE 0
#endif

/**
* Enable checks for memory tracking repetition and recursion, logging when detected (see FlushErrorReports).
* Detects and prevents infinite/excessive recursion (e.g. due to incorrect memory trampolines).
* Ensures LLM Tracker memory tracking occurs only once, even when passing through multiple memory functions.
* NOTE: This has additional overhead and fixed memory sizes per-thread when enabled.
*/
#define LLM_UMR_MEMORY_CHECKS_ENABLED (LLM_UMR_ENABLE && 1)

#if LLM_UMR_ENABLE && (ENABLE_LOW_LEVEL_MEM_TRACKER)
	#define LLM_UMR_ENABLED
#endif

#if defined(LLM_UMR_ENABLED)

// Untracked memory reporting utilities for LLM Tracker
namespace UE::LLM::UMR
{
	CORE_API bool IsUMREnabled();

	CORE_API void BypassTrackingOnThread(const bool bInBypassEnable);
	CORE_API bool IsBypassTrackingEnabledOnThread();

	CORE_API void IncrementKnownAllocation();
	CORE_API void DecrementKnownAllocation();

#if LLM_UMR_MEMORY_CHECKS_ENABLED
	CORE_API void FlushErrorReports();
#endif

	// Reports untagged allocation and tracks memory usage for a specific memory allocation
	struct FLLMScopedUMRAlloc
	{
		CORE_API FLLMScopedUMRAlloc(const uint64 InSize);
		CORE_API ~FLLMScopedUMRAlloc();

		CORE_API static void TrackLLM(const uint64 InSize, void* InPtr);
		CORE_API static void UntrackLLM(const void* InMemPtr);

		const uint64 Size;
		const bool bEnabled = false;
	};

	// Prevents untagged reporting by incrementing the reference counter
	struct FLLMScopedUMRAllocIgnore
	{
		CORE_API FLLMScopedUMRAllocIgnore();
		CORE_API ~FLLMScopedUMRAllocIgnore();
	};

	// Scoped bypass of LLM memory tracking (with last state preservation)
	struct FLLMScopedUMRTrackingBypassPreserve
	{
		FLLMScopedUMRTrackingBypassPreserve()
		{
			bOriginalBypassValue = UE::LLM::UMR::IsBypassTrackingEnabledOnThread();
			UE::LLM::UMR::BypassTrackingOnThread(true);
		}

		~FLLMScopedUMRTrackingBypassPreserve()
		{
			LLM::UMR::BypassTrackingOnThread(bOriginalBypassValue);
		}

		bool bOriginalBypassValue;
	};
}

/**
* Usage:
* Requires LLM (Low Level Memory) Tracker to be enabled.
*
* In trampolined (hooked) memory allocation functions:
*	NOTE: Must be used BEFORE memory allocation takes place.
*	LLM_UMR_SCOPED_REPORT_ALLOC(). To report an allocation about to take place (in this function scope).
*
* In cases where you want to ignore reporting:
*	NOTE: Must be used BEFORE memory allocation takes place.
*	LLM_UMR_SCOPED_SUPPRESS_REPORT(). Prevents reporting for calls below this scope.
*									e.g. To avoid deadlocks due to allocations occuring whilst mid-report. (e.g. OutputDeviceRedirector).
*
* In trampolined (hooked) alloc/free functions:
*	NOTE: Used AFTER actual memory allocation takes place.
*	LLM_UMR_MEMORY_TRACK_ALLOC(). To track a memory allocation via LLM.
*	LLM_UMR_MEMORY_TRACK_FREE(). To track deallocation of memory via LLM.
*
* In case where tracking memory is undesireable (e.g. already tracked via LLM functions):
*	LLM_UMR_SCOPED_SUPPRESS_TRACKING(). Prevents tracking in calls within this function scope.
*										 Needs to occur BEFORE "LLM_UMR_MEMORY_TRACK_ALLOC/FREE" macros to be effective.
*/

#define LLM_UMR(x) x
#define LLM_UMR_SCOPE_NAME() UE_JOIN(UMRScope,__LINE__)

// Reporting :

/**
* Scoped reporting of allocation. Report triggers for LLM untagged memory allocation exceeding filtering limit (see "-LLMUntrackedMemoryReport" cmd line option).
* @param InUniqueName A unique variable name for this function scope.
* @param InSize Size of the allocation about to take place. Size is reused for memory allocation tracking (see LLM_UMR_MEMORY_TRACK_ALLOC).
*/
#define LLM_UMR_SCOPED_REPORT_ALLOC(InUniqueName, InSize) UE::LLM::UMR::FLLMScopedUMRAlloc InUniqueName(InSize);

/** Prevents reporting(see LLM_UMR_SCOPED_REPORT_ALLOC) for allocations in this scope. */
#define LLM_UMR_SCOPED_SUPPRESS_REPORT() UE::LLM::UMR::FLLMScopedUMRAllocIgnore LLM_UMR_SCOPE_NAME();

// Memory tracking :

/**
* Records the use of memory that was allocated for a pointer via LLM tracking.
* @param InUniqueName The same unique variable name used in LLM_UMR_SCOPED_REPORT_ALLOC.
* @param MemPtr Pointer returned from allocation function. Must be of the size passed to the LLM_UMR_SCOPED_REPORT_ALLOC InSize parameter.
*/
#define LLM_UMR_MEMORY_TRACK_ALLOC(InUniqueName, MemPtr) UE::LLM::UMR::FLLMScopedUMRAlloc::TrackLLM(InUniqueName.Size, MemPtr);

/**
* Records the release of memory that was allocated for a pointer via LLM tracking.
* @param MemPtr Pointer passed into the deallocation function.
*/
#define LLM_UMR_MEMORY_TRACK_FREE(MemPtr) UE::LLM::UMR::FLLMScopedUMRAlloc::UntrackLLM(MemPtr);

/**
* Scoped pause/resume of memory tracking (with last state preservation). Prevents recursive tracking whilst in scope.
* Also used to prevent deadlock due to allocation during memory tracking (e.g. OutputDeviceRedirector).
*/
#define LLM_UMR_SCOPED_SUPPRESS_TRACKING() UE::LLM::UMR::FLLMScopedUMRTrackingBypassPreserve LLM_UMR_SCOPE_NAME();

#else //LLM_UMR_ENABLED

#define LLM_UMR(x)
#define LLM_UMR_SCOPE_NAME()

#define LLM_UMR_SCOPED_REPORT_ALLOC(InUniqueName, InSize)
#define LLM_UMR_SCOPED_SUPPRESS_REPORT()

#define LLM_UMR_MEMORY_TRACK_ALLOC(InUniqueName, MemPtr)
#define LLM_UMR_MEMORY_TRACK_FREE(MemPtr)
#define LLM_UMR_SCOPED_SUPPRESS_TRACKING()

#endif //LLM_UMR_ENABLED
